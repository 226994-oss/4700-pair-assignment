# CCS4700 Pairing Assignment - Secure Edge Node (Smart Parking Bay Monitor)

- **Course:** CCS4700 Embedded System Development (Universiti Putra Malaysia)
- **Group:** Group 8
- **Members:**
  - Sheng Jiawei (226994)
  - Pan Ziheng (226922)
- **Sensor:** HC-SR04 Ultrasonic Distance Sensor
- **Board / Simulator:** ESP32 DevKit (Arduino framework with FreeRTOS) / Wokwi
- **GitHub Repository:** https://github.com/226994-oss/4700-pair-assignment
- **Wokwi Simulation Link:** https://wokwi.com/projects/482822313457971201

## Project Structure

- `firmware/secure_edge_node.ino` - ESP32 FreeRTOS firmware (two tasks + two queues, median filtering, hysteresis, MQTT over TLS).
- `firmware/secrets_template.h` - Template for Wi-Fi and broker credentials (copy to `secrets.h` locally; never upload real passwords).
- `firmware/ca_cert.h` - Public DigiCert Global Root G2 CA certificate for verifying EMQX Cloud Serverless TLS.
- `wokwi/diagram.json` and `wokwi/libraries.txt` - Wokwi circuit schematic and library dependency list.
- `wot/parking_bay_td.json` - W3C Web of Things (WoT) Thing Description 1.1 for the parking bay node.
- `client/client_monitor.py` - Python second client that parses `parking_bay_td.json` and subscribes over MQTT/TLS.

## Quick Setup (Wokwi + EMQX Cloud Serverless)

1. **Create a free MQTT TLS broker deployment (EMQX Cloud Serverless):**
   - Sign up at EMQX Cloud and deploy a free Serverless broker in Asia-Pacific (TLS port `8883` only, spend limit `$0`).
   - Under **Access Control -> Authentication**, create two accounts with separate passwords:
     - `bay01_node` (used by the ESP32)
     - `client_viewer` (used by the Python second client or MQTT Explorer)
   - Copy your broker address (e.g., `o23b2d2b.ala.asia-southeast1.emqxsl.com`, port `8883`).

2. **Run the ESP32 node in Wokwi (or Arduino IDE):**
   - Open a new ESP32 Arduino project in Wokwi.
   - Paste `firmware/secure_edge_node.ino` into `sketch.ino`, `firmware/ca_cert.h` into a new tab `ca_cert.h`, and `wokwi/diagram.json` into `diagram.json`.
   - Add `PubSubClient` in `libraries.txt`.
   - Create a local `secrets.h` tab based on `firmware/secrets_template.h` with `WIFI_SSID "Wokwi-GUEST"`, `WIFI_PASSWORD ""`, and your EMQX broker host and `bay01_node` credentials.
   - Start simulation and drag the HC-SR04 distance slider below `100 cm` to see the bay switch from `FREE` (Green LED) to `OCCUPIED` (Red LED), or below `25 cm` to trigger the close-wall alert.

3. **Run the second client:**
   - Install dependency and run (broker host and topics are read automatically from `wot/parking_bay_td.json`):
     ```bash
     pip install -r client/requirements.txt
     set MQTT_USER=client_viewer
     set MQTT_PASS=your-viewer-password
     python client/client_monitor.py
     ```
   - Alternatively, connect with **MQTT Explorer** or **MQTTX** on port `8883` (TLS enabled) using `client_viewer` and subscribe to `upm/parking/bay01/#`.

## Notes on Real Hardware

If wiring on a physical ESP32 board, note that the HC-SR04 runs on 5 V and its `ECHO` pin outputs a 5 V signal. Add a simple voltage divider (`1 kOhm` and `2 kOhm` resistors) between `ECHO` and `GPIO 18` so the pin stays within the ESP32's 3.3 V limit.

## Libraries and References Used

- `PubSubClient` by Nick O'Leary (MIT License) for MQTT client functionality.
- `WiFiClientSecure` from the Espressif ESP32 Arduino Core for TLS 1.2/1.3 transport.
- `paho-mqtt` (Eclipse Foundation) for the Python second client.
- W3C Web of Things (WoT) Thing Description 1.1 specification (December 2023).
