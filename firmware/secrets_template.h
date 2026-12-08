// Copy this file to "secrets.h" in the same folder and fill in your own passwords.
// Do NOT upload or zip "secrets.h" with your submission.

#ifndef SECRETS_H
#define SECRETS_H

// Wi-Fi settings (for Wokwi, use "Wokwi-GUEST" and an empty password "")
#define WIFI_SSID      "Wokwi-GUEST"
#define WIFI_PASSWORD  ""

// MQTT broker settings (EMQX Cloud Serverless - TLS port 8883 only)
#define MQTT_HOST      "o23b2d2b.ala.asia-southeast1.emqxsl.com"
#define MQTT_PORT      8883

// Unique credentials created for this specific node in EMQX Access Control
#define MQTT_CLIENT_ID "upm-parking-bay01"
#define MQTT_USERNAME  "bay01_node"
#define MQTT_PASSWORD  "replace-with-strong-device-password"

#endif
