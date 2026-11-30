# CCS4700 Pairing Assignment - Secure Edge Node (Smart Parking Bay Monitor)

- **Course:** CCS4700 Embedded System Development (Universiti Putra Malaysia)
- **Pair Number:** Pair 08 (Group 8)
- **Members:**
  - Sheng Jiawei (226994)
  - Pan Ziheng (226922)
- **Sensor:** HC-SR04 Ultrasonic Distance Sensor
- **Board / Simulator:** ESP32 DevKit (Arduino framework with FreeRTOS) / Wokwi
- **GitHub Repository:** https://github.com/226994-oss/4700-pair-assignment
- **Wokwi Link:** (add your Wokwi project URL here after saving in Wokwi)

## Project Structure

- `firmware/secure_edge_node.ino` - ESP32 FreeRTOS firmware (two tasks + two queues, median filtering, hysteresis, MQTT over TLS).
- `firmware/secrets_template.h` - Template for Wi-Fi and broker credentials (copy to `secrets.h` locally; never upload real passwords).
- `firmware/ca_cert.h` - Public ISRG Root X1 CA certificate for verifying HiveMQ Cloud TLS.
- `wokwi/diagram.json` and `wokwi/libraries.txt` - Wokwi circuit schematic and library dependency list.
- `wot/parking_bay_td.json` - W3C Web of Things (WoT) Thing Description 1.1 for the parking bay node.
- `client/client_monitor.py` - Python second client that parses `parking_bay_td.json` and subscribes over MQTT/TLS.

## Quick Setup (Wokwi + HiveMQ Cloud)

1. **Create a free MQTT TLS broker account (HiveMQ Cloud Serverless):**
   - Sign up at HiveMQ Cloud and create a free Serverless cluster.
   - Under **Access Management**, create two accounts with separate passwords:
     - `bay01_node` (used by the ESP32)
     - `client_viewer` (used by the Python second client or MQTT Explorer)
   - Copy your cluster URL (e.g., `xxxx.s1.eu.hivemq.cloud`, port `8883`).

2. **Run the ESP32 node in Wokwi (or Arduino IDE):**
   - Open a new ESP32 Arduino project in Wokwi.
   - Paste `firmware/secure_edge_node.ino` into `sketch.ino`, `firmware/ca_cert.h` into a new tab `ca_cert.h`, and `wokwi/diagram.json` into `diagram.json`.
   - Add `PubSubClient` in `libraries.txt`.
   - Create a local `secrets.h` tab based on `firmware/secrets_template.h` with `WIFI_SSID "Wokwi-GUEST"`, `WIFI_PASSWORD ""`, and your HiveMQ host/credentials.
   - Start simulation and drag the HC-SR04 distance slider below `100 cm` to see the bay switch from `FREE` (Green LED) to `OCCUPIED` (Red LED), or below `25 cm` to trigger the close-wall alert.

3. **Run the second client:**
   - Update the broker host inside `wot/parking_bay_td.json` (or override it with `MQTT_HOST`).
   - Install dependency and run:
     ```bash
     pip install -r client/requirements.txt
     set MQTT_USER=client_viewer
     set MQTT_PASS=your-viewer-password
     python client/client_monitor.py
     ```
   - Alternatively, connect with **MQTT Explorer** on port `8883` (TLS enabled) using `client_viewer` and subscribe to `upm/parking/bay01/#`.

## Notes on Real Hardware

If wiring on a physical ESP32 board, note that the HC-SR04 runs on 5 V and its `ECHO` pin outputs a 5 V signal. Add a simple voltage divider (`1 kOhm` and `2 kOhm` resistors) between `ECHO` and `GPIO 18` so the pin stays within the ESP32's 3.3 V limit.

## Libraries and References Used

- `PubSubClient` by Nick O'Leary (MIT License) for MQTT client functionality.
- `WiFiClientSecure` from the Espressif ESP32 Arduino Core for TLS 1.2/1.3 transport.
- `paho-mqtt` (Eclipse Foundation) for the Python second client.
- W3C Web of Things (WoT) Thing Description 1.1 specification (December 2023).
