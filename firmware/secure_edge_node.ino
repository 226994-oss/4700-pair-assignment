/*
 * CCS4700 Pairing Assignment - Secure Edge Node (Pair 08 / Group 8)
 * Authors: Sheng Jiawei (226994), Pan Ziheng (226922)
 * Application: Smart Parking Bay Monitor (ESP32 + HC-SR04)
 *
 * Uses two FreeRTOS tasks connected by queues (no shared global variables):
 *   1. sensorTask (priority 2, every 500 ms) - reads HC-SR04, filters noise,
 *      updates bay status and local LEDs, and sends summary/event structs.
 *   2. commsTask  (priority 1, event-driven) - keeps Wi-Fi and MQTT-over-TLS
 *      alive, publishes JSON messages, and forwards remote commands.
 */

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <math.h>
#include <string.h>

#include "secrets.h"
#include "ca_cert.h"

// Pin assignment (ESP32 DevKit v1)
// Note: On real hardware, HC-SR04 ECHO is 5 V, so use a 1k + 2k voltage divider
// before connecting it to GPIO 18 (ESP32 pins are 3.3 V only).
static const int PIN_TRIG      = 5;
static const int PIN_ECHO      = 18;
static const int PIN_LED_GREEN = 19;  // ON when bay is free
static const int PIN_LED_RED   = 21;  // ON when bay is occupied (blinks if < 25 cm)

// Timing and FreeRTOS settings
static const uint32_t SENSOR_PERIOD_MS     = 500;    // Safe gap (>60 ms) for HC-SR04
static const uint32_t SUMMARY_INTERVAL_MS  = 10000;  // Send summary every 10 s
static const uint32_t ECHO_TIMEOUT_US      = 30000;  // ~5 m max wait so task never hangs
static const UBaseType_t TELEMETRY_Q_DEPTH = 10;
static const UBaseType_t CMD_Q_DEPTH       = 4;

// Sensor calibration (Topic 6: speed of sound depends on air temperature)
// v = 331.3 + 0.606 * T  -> at 30 C (Malaysia), v ~= 349.5 m/s = 0.03495 cm/us
static const float AMBIENT_TEMP_C         = 30.0f;
static const float SOUND_CM_PER_US        = (331.3f + 0.606f * AMBIENT_TEMP_C) / 10000.0f;
static const float MIN_VALID_CM           = 2.0f;
static const float MAX_VALID_CM           = 400.0f;

// Edge thresholds with hysteresis (dead-band between 100 cm and 120 cm)
static const float DEFAULT_OCCUPIED_CM    = 100.0f;
static const float DEFAULT_FREE_CM        = 120.0f;
static const float TOO_CLOSE_CM           = 25.0f;
static const int   DEBOUNCE_COUNT         = 3;       // 3 cycles = 1.5 s confirmation
static const int   MEDIAN_WINDOW          = 5;

// MQTT topics (must match wot/parking_bay_td.json)
static const char* TOPIC_TELEMETRY = "upm/parking/bay01/telemetry";
static const char* TOPIC_STATUS    = "upm/parking/bay01/status";
static const char* TOPIC_ALERT     = "upm/parking/bay01/alert";
static const char* TOPIC_CMD       = "upm/parking/bay01/cmd";
static const char* TOPIC_LWT       = "upm/parking/bay01/lwt";

enum BayState : uint8_t {
  BAY_FREE = 0,
  BAY_OCCUPIED = 1
};

enum MsgReason : uint8_t {
  REASON_SUMMARY = 0,
  REASON_STATE_CHANGE = 1,
  REASON_ALERT_CHANGE = 2
};

// Packet passed from sensorTask to commsTask through telemetryQueue
struct TelemetryMsg {
  float    filteredCm;
  float    minCm;
  float    maxCm;
  BayState state;
  bool     tooClose;
  uint32_t droppedCount;
  uint32_t uptimeSec;
  MsgReason reason;
};

// Command passed from commsTask to sensorTask through cmdQueue
struct CommandMsg {
  bool recalibrate;
};

// Passed to tasks via pvParameters so no shared globals are needed
struct QueueBundle {
  QueueHandle_t telemetryQueue;
  QueueHandle_t cmdQueue;
};

// Trigger HC-SR04 and return distance in cm, or -1.0 if out of range / timeout
static float readUltrasonicCm(float offsetCm) {
  digitalWrite(PIN_TRIG, LOW);
  delayMicroseconds(2);
  digitalWrite(PIN_TRIG, HIGH);
  delayMicroseconds(10);
  digitalWrite(PIN_TRIG, LOW);

  unsigned long durationUs = pulseIn(PIN_ECHO, HIGH, ECHO_TIMEOUT_US);
  if (durationUs == 0) {
    return -1.0f;
  }

  float distCm = (durationUs * SOUND_CM_PER_US) / 2.0f + offsetCm;
  if (distCm < MIN_VALID_CM || distCm > MAX_VALID_CM) {
    return -1.0f;
  }
  return distCm;
}

// Compute median of up to MEDIAN_WINDOW samples to reject single-ping spikes
static float computeMedian(const float* buf, int count) {
  float tmp[MEDIAN_WINDOW];
  for (int i = 0; i < count; i++) {
    tmp[i] = buf[i];
  }
  // Simple insertion sort (fast for 5 elements)
  for (int i = 1; i < count; i++) {
    float key = tmp[i];
    int j = i - 1;
    while (j >= 0 && tmp[j] > key) {
      tmp[j + 1] = tmp[j];
      j--;
    }
    tmp[j + 1] = key;
  }
  return tmp[count / 2];
}

// ============================================================================
// Task 1: Sensor + Edge Processing (Priority 2, Period 500 ms)
// ============================================================================
void sensorTask(void* pvParameters) {
  QueueBundle* queues = static_cast<QueueBundle*>(pvParameters);
  TickType_t lastWakeTime = xTaskGetTickCount();
  const TickType_t periodTicks = pdMS_TO_TICKS(SENSOR_PERIOD_MS);

  // Local state (not shared globally)
  float sampleBuf[MEDIAN_WINDOW] = {0};
  int   sampleCount = 0;
  int   sampleIdx   = 0;

  BayState currentState = BAY_FREE;
  int      debounceHits = 0;
  bool     tooClose     = false;
  bool     blinkToggle  = false;

  float occupiedThreshCm = DEFAULT_OCCUPIED_CM;
  float freeThreshCm     = DEFAULT_FREE_CM;
  float offsetCm         = 0.0f;

  // Window aggregation counters (reset every 10 s)
  float    winMinCm   = 999.0f;
  float    winMaxCm   = 0.0f;
  uint32_t lastSentMs = millis();
  uint32_t droppedCnt = 0;

  for (;;) {
    // Check if commsTask forwarded a "recalibrate" action from MQTT
    CommandMsg cmd;
    if (xQueueReceive(queues->cmdQueue, &cmd, 0) == pdTRUE && cmd.recalibrate) {
      // Take one fresh reading assuming bay is empty and adjust thresholds
      float baseCm = readUltrasonicCm(0.0f);
      if (baseCm > 60.0f) {
        occupiedThreshCm = baseCm * 0.55f;
        freeThreshCm     = baseCm * 0.70f;
        Serial.printf("[EDGE] Recalibrated empty baseline=%.1f cm (occ<%.1f, free>%.1f)\n",
                      baseCm, occupiedThreshCm, freeThreshCm);
      } else {
        Serial.println("[EDGE] Recalibration skipped: bay not clear.");
      }
    }

    float rawCm = readUltrasonicCm(offsetCm);
    if (rawCm > 0.0f) {
      // Store valid sample in ring buffer
      sampleBuf[sampleIdx] = rawCm;
      sampleIdx = (sampleIdx + 1) % MEDIAN_WINDOW;
      if (sampleCount < MEDIAN_WINDOW) {
        sampleCount++;
      }

      float filteredCm = computeMedian(sampleBuf, sampleCount);

      if (filteredCm < winMinCm) winMinCm = filteredCm;
      if (filteredCm > winMaxCm) winMaxCm = filteredCm;

      // Hysteresis + debounce occupancy check
      BayState prevState = currentState;
      if (currentState == BAY_FREE) {
        if (filteredCm < occupiedThreshCm) {
          debounceHits++;
          if (debounceHits >= DEBOUNCE_COUNT) {
            currentState = BAY_OCCUPIED;
            debounceHits = 0;
          }
        } else {
          debounceHits = 0;
        }
      } else {
        if (filteredCm > freeThreshCm) {
          debounceHits++;
          if (debounceHits >= DEBOUNCE_COUNT) {
            currentState = BAY_FREE;
            debounceHits = 0;
          }
        } else {
          debounceHits = 0;
        }
      }

      // Close-wall proximity warning (< 25 cm)
      bool prevAlert = tooClose;
      tooClose = (filteredCm < TOO_CLOSE_CM);

      // Immediate local actuator response (< 1 ms edge latency)
      if (tooClose) {
        blinkToggle = !blinkToggle;
        digitalWrite(PIN_LED_GREEN, LOW);
        digitalWrite(PIN_LED_RED, blinkToggle ? HIGH : LOW);
      } else if (currentState == BAY_OCCUPIED) {
        digitalWrite(PIN_LED_GREEN, LOW);
        digitalWrite(PIN_LED_RED, HIGH);
      } else {
        digitalWrite(PIN_LED_GREEN, HIGH);
        digitalWrite(PIN_LED_RED, LOW);
      }

      // Decide whether to enqueue a message for commsTask
      bool stateChanged = (currentState != prevState);
      bool alertChanged = (tooClose != prevAlert);
      bool summaryDue   = (millis() - lastSentMs >= SUMMARY_INTERVAL_MS);

      if (stateChanged || alertChanged || summaryDue) {
        TelemetryMsg msg;
        msg.filteredCm   = filteredCm;
        msg.minCm        = (winMinCm < 999.0f) ? winMinCm : filteredCm;
        msg.maxCm        = (winMaxCm > 0.0f) ? winMaxCm : filteredCm;
        msg.state        = currentState;
        msg.tooClose     = tooClose;
        msg.droppedCount = droppedCnt;
        msg.uptimeSec    = millis() / 1000;
        msg.reason       = stateChanged ? REASON_STATE_CHANGE
                         : (alertChanged ? REASON_ALERT_CHANGE : REASON_SUMMARY);

        // Non-blocking send: if queue is full (e.g., Wi-Fi outage), drop oldest
        // slot and push the newest reading so local sensing never stalls.
        if (xQueueSend(queues->telemetryQueue, &msg, 0) != pdTRUE) {
          TelemetryMsg stale;
          xQueueReceive(queues->telemetryQueue, &stale, 0);
          xQueueSend(queues->telemetryQueue, &msg, 0);
          droppedCnt++;
          Serial.printf("[RTOS] Queue full! Dropped oldest packet (total dropped=%lu)\n",
                        static_cast<unsigned long>(droppedCnt));
        }

        if (summaryDue) {
          winMinCm   = filteredCm;
          winMaxCm   = filteredCm;
          lastSentMs = millis();
        }
      }
    } else {
      Serial.println("[SENSOR] Out of range or no echo.");
    }

    // Block until next 500 ms tick (uses 0% CPU while waiting)
    vTaskDelayUntil(&lastWakeTime, periodTicks);
  }
}

// ============================================================================
// Task 2: Secure MQTT Communication (Priority 1, Event-Driven)
// ============================================================================
void commsTask(void* pvParameters) {
  QueueBundle* queues = static_cast<QueueBundle*>(pvParameters);
  QueueHandle_t cmdQueue = queues->cmdQueue;

  WiFiClientSecure tlsClient;
  tlsClient.setCACert(ROOT_CA_CERT);  // Verify broker TLS certificate

  PubSubClient mqtt(tlsClient);
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setBufferSize(512);

  // Incoming command handler (captures cmdQueue without any global variable)
  mqtt.setCallback([cmdQueue](char* topic, uint8_t* payload, unsigned int length) {
    char body[64];
    unsigned int n = (length < sizeof(body) - 1) ? length : (sizeof(body) - 1);
    memcpy(body, payload, n);
    body[n] = '\0';

    Serial.printf("[MQTT] Command on %s: %s\n", topic, body);
    if (strstr(body, "recalibrate") != nullptr) {
      CommandMsg cmd{true};
      xQueueSend(cmdQueue, &cmd, 0);
    }
  });

  // Connect Wi-Fi initially
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  TelemetryMsg msg;
  char jsonBuf[256];

  for (;;) {
    // Keep Wi-Fi connected
    if (WiFi.status() != WL_CONNECTED) {
      Serial.println("[WIFI] Connecting...");
      uint32_t startMs = millis();
      while (WiFi.status() != WL_CONNECTED && (millis() - startMs) < 10000) {
        vTaskDelay(pdMS_TO_TICKS(500));
      }
      if (WiFi.status() == WL_CONNECTED) {
        Serial.printf("[WIFI] Connected, IP: %s\n", WiFi.localIP().toString().c_str());
      } else {
        Serial.println("[WIFI] Retry in 3 s (edge node continues locally).");
        vTaskDelay(pdMS_TO_TICKS(3000));
        continue;
      }
    }

    // Keep MQTT-over-TLS connected
    if (!mqtt.connected()) {
      Serial.printf("[MQTT] Connecting via TLS to %s:%d...\n", MQTT_HOST, MQTT_PORT);
      // Set Last Will so subscribers know if the node unexpectedly disconnects
      bool ok = mqtt.connect(
        MQTT_CLIENT_ID,
        MQTT_USERNAME,
        MQTT_PASSWORD,
        TOPIC_LWT,
        1,
        true,
        "offline"
      );

      if (ok) {
        Serial.println("[MQTT] TLS session established.");
        mqtt.publish(TOPIC_LWT, "online", true);
        mqtt.subscribe(TOPIC_CMD, 1);
      } else {
        Serial.printf("[MQTT] Connect failed (rc=%d). Retrying in 3 s...\n", mqtt.state());
        vTaskDelay(pdMS_TO_TICKS(3000));
        continue;
      }
    }

    mqtt.loop();

    // Block on queue up to 200 ms so mqtt.loop() still processes keep-alive & commands
    if (xQueueReceive(queues->telemetryQueue, &msg, pdMS_TO_TICKS(200)) == pdTRUE) {
      const char* statusStr = (msg.state == BAY_OCCUPIED) ? "OCCUPIED" : "FREE";

      // 1. Publish filtered telemetry JSON
      snprintf(
        jsonBuf, sizeof(jsonBuf),
        "{\"device\":\"%s\",\"distance_cm\":%.1f,\"min_cm\":%.1f,\"max_cm\":%.1f,"
        "\"status\":\"%s\",\"too_close\":%s,\"dropped\":%lu,\"uptime_s\":%lu}",
        MQTT_CLIENT_ID,
        msg.filteredCm,
        msg.minCm,
        msg.maxCm,
        statusStr,
        msg.tooClose ? "true" : "false",
        static_cast<unsigned long>(msg.droppedCount),
        static_cast<unsigned long>(msg.uptimeSec)
      );
      mqtt.publish(TOPIC_TELEMETRY, jsonBuf, true);

      // 2. Publish retained bay status for new dashboards/clients
      if (msg.reason == REASON_STATE_CHANGE || msg.reason == REASON_SUMMARY) {
        mqtt.publish(TOPIC_STATUS, statusStr, true);
      }

      // 3. Publish WoT proximityWarning event when vehicle is < 25 cm
      if (msg.reason == REASON_ALERT_CHANGE && msg.tooClose) {
        snprintf(
          jsonBuf, sizeof(jsonBuf),
          "{\"event\":\"proximityWarning\",\"distance_cm\":%.1f,\"threshold_cm\":%.1f}",
          msg.filteredCm, TOO_CLOSE_CM
        );
        mqtt.publish(TOPIC_ALERT, jsonBuf, false);
      }

      Serial.printf("[MQTT] Published (%s): %s\n", statusStr, jsonBuf);
    }
  }
}

void setup() {
  Serial.begin(115200);
  delay(200);

  pinMode(PIN_TRIG, OUTPUT);
  pinMode(PIN_ECHO, INPUT);
  pinMode(PIN_LED_GREEN, OUTPUT);
  pinMode(PIN_LED_RED, OUTPUT);
  digitalWrite(PIN_LED_GREEN, HIGH);
  digitalWrite(PIN_LED_RED, LOW);

  // Static inside setup() so storage outlives setup() without exposing globals
  static QueueBundle queues;
  queues.telemetryQueue = xQueueCreate(TELEMETRY_Q_DEPTH, sizeof(TelemetryMsg));
  queues.cmdQueue       = xQueueCreate(CMD_Q_DEPTH, sizeof(CommandMsg));

  if (queues.telemetryQueue == nullptr || queues.cmdQueue == nullptr) {
    Serial.println("[ERR] Failed to create FreeRTOS queues.");
    return;
  }

  // Create tasks: sensorTask has higher priority (2) than commsTask (1)
  xTaskCreate(sensorTask, "SensorEdge", 4096, &queues, 2, nullptr);
  xTaskCreate(commsTask,  "SecureComms", 8192, &queues, 1, nullptr);

  Serial.println("[INIT] Smart Parking Bay Edge Node started.");
}

void loop() {
  // Hand control over to FreeRTOS scheduler
  vTaskDelay(portMAX_DELAY);
}
