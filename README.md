# CCS4700 Pairing Assignment – Secure Edge Node (Smart Parking Bay Monitor)

- **Course:** CCS4700 Embedded System Development (Universiti Putra Malaysia)
- **Group:** Group 8
- **Members:** Sheng Jiawei (226994), Pan Ziheng (226922)
- **Sensor:** HC-SR04 Ultrasonic Distance Sensor
- **Platform:** ESP32 (Arduino framework with FreeRTOS) simulated on Wokwi
- **GitHub:** https://github.com/226994-oss/4700-pair-assignment
- **Wokwi Simulation:** https://wokwi.com/projects/482822313457971201

## Overview

This project implements a smart parking bay occupancy node on an ESP32 using an HC-SR04 ultrasonic sensor. The firmware runs two FreeRTOS tasks connected by queues (with no shared global variables), filters sensor noise and makes occupancy decisions locally on the ESP32, and sends compact JSON updates over MQTT with TLS (port 8883) to an EMQX Cloud Serverless broker. A W3C Web of Things (WoT) Thing Description (`wot/parking_bay_td.json`) describes the node so a Python client (`client/client_monitor.py`) can discover the broker and topics automatically.

## Repository Contents

- `firmware/secure_edge_node.ino` – ESP32 FreeRTOS firmware (`sensorTask`, `commsTask`, median filter, hysteresis, MQTTS publishing).
- `firmware/secrets_template.h` – Credential template (`secrets.h` is excluded via `.gitignore` so no passwords are stored in the repository).
- `firmware/ca_cert.h` – Public DigiCert Global Root G2 CA certificate used by `WiFiClientSecure` to verify the EMQX broker.
- `wokwi/diagram.json` and `wokwi/libraries.txt` – Wokwi circuit wiring and `PubSubClient` library entry.
- `wot/parking_bay_td.json` – W3C WoT Thing Description 1.1 for `SmartParkingBay01`.
- `client/client_monitor.py` and `client/requirements.txt` – Python second client that parses the Thing Description and subscribes over port 8883.

## Running the Project

1. **ESP32 Firmware (Wokwi or Arduino IDE):**
   - Create a local `secrets.h` from `firmware/secrets_template.h` and fill in your Wi-Fi settings (`Wokwi-GUEST` / `""` on Wokwi) and EMQX broker credentials (`bay01_node`).
   - Install the `PubSubClient` library, compile, and run.
   - Note for real hardware: the HC-SR04 operates at 5 V and its `ECHO` pin outputs 5 V, so a 1 kOhm / 2 kOhm voltage divider is needed before connecting `ECHO` to ESP32 `GPIO 18` (3.3 V logic).

2. **Python Second Client:**
   ```bash
   pip install -r client/requirements.txt
   set MQTT_USER=client_viewer
   set MQTT_PASS=<your-viewer-password>
   python client/client_monitor.py
   ```
   The client reads the broker address, port 8883, unit, and topic names directly from `wot/parking_bay_td.json`.

## Libraries and References

- `PubSubClient` by Nick O'Leary (MIT License) – https://github.com/knolleary/pubsubclient
- `WiFiClientSecure` from Espressif Arduino-ESP32 – https://docs.espressif.com/projects/arduino-esp32/en/latest/
- `paho-mqtt` by Eclipse Foundation – https://github.com/eclipse-paho/paho.mqtt.python
- W3C Web of Things (WoT) Thing Description 1.1 – https://www.w3.org/TR/wot-thing-description11/
