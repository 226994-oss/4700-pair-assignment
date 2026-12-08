"""
Second client for the CCS4700 Secure Edge Node (Topic 5B).

Reads the W3C WoT Thing Description (wot/parking_bay_td.json) to discover
the broker address, port, and MQTT topics automatically, then connects over
MQTT with TLS (port 8883) using credentials supplied via environment variables.

Usage:
    set MQTT_HOST=o23b2d2b.ala.asia-southeast1.emqxsl.com   (optional override)
    set MQTT_USER=client_viewer
    set MQTT_PASS=your-subscriber-password
    python client_monitor.py
"""

import json
import os
import ssl
import sys
from pathlib import Path
from urllib.parse import urlparse

import paho.mqtt.client as mqtt


TD_PATH = Path(__file__).resolve().parent.parent / "wot" / "parking_bay_td.json"


def parse_mqtt_href(href: str):
    """Extract host, port, and MQTT topic from an mqtts:// form href."""
    parsed = urlparse(href)
    host = parsed.hostname
    port = parsed.port or 8883
    topic = parsed.path.lstrip("/")
    return host, port, topic


def load_thing_description(path: Path):
    with path.open("r", encoding="utf-8") as f:
        td = json.load(f)

    dist_href = td["properties"]["distance"]["forms"][0]["href"]
    status_href = td["properties"]["occupancyStatus"]["forms"][0]["href"]
    alert_href = td["events"]["proximityWarning"]["forms"][0]["href"]
    cmd_href = td["actions"]["recalibrate"]["forms"][0]["href"]

    host, port, topic_telemetry = parse_mqtt_href(dist_href)
    _, _, topic_status = parse_mqtt_href(status_href)
    _, _, topic_alert = parse_mqtt_href(alert_href)
    _, _, topic_cmd = parse_mqtt_href(cmd_href)

    return {
        "title": td["title"],
        "id": td.get("id", ""),
        "unit": td["properties"]["distance"].get("unit", "cm"),
        "host": os.getenv("MQTT_HOST", host),
        "port": int(os.getenv("MQTT_PORT", port)),
        "topics": {
            "telemetry": topic_telemetry,
            "status": topic_status,
            "alert": topic_alert,
            "cmd": topic_cmd,
        },
    }


def main():
    info = load_thing_description(TD_PATH)
    username = os.getenv("MQTT_USER")
    password = os.getenv("MQTT_PASS")

    if not username or not password:
        print("Error: set MQTT_USER and MQTT_PASS environment variables first.")
        sys.exit(1)

    print(f"Loaded Thing Description: {info['title']} ({info['id']})")
    print(f"Broker: {info['host']}:{info['port']} (MQTT over TLS)")
    print("Discovered topics:")
    for key, t in info["topics"].items():
        print(f"  - {key:10s}: {t}")
    print("-" * 60)

    def on_connect(client, userdata, flags, reason_code, properties=None):
        if reason_code == 0:
            print("[CONNECTED] TLS handshake OK. Subscribing to topics...")
            client.subscribe(info["topics"]["telemetry"], qos=1)
            client.subscribe(info["topics"]["status"], qos=1)
            client.subscribe(info["topics"]["alert"], qos=1)
            print("[READY] Waiting for messages (press Ctrl+C to quit).\n")
        else:
            print(f"[ERROR] Broker refused connection (code={reason_code})")

    def on_message(client, userdata, msg):
        payload = msg.payload.decode("utf-8", errors="replace")
        if msg.topic == info["topics"]["telemetry"]:
            try:
                data = json.loads(payload)
                print(
                    f"[TELEMETRY] Bay={data['status']:8s} | "
                    f"Dist={data['distance_cm']:.1f} {info['unit']} "
                    f"(min={data['min_cm']:.1f}, max={data['max_cm']:.1f}) | "
                    f"TooClose={data['too_close']} | Dropped={data['dropped']}"
                )
            except json.JSONDecodeError:
                print(f"[TELEMETRY] Raw: {payload}")
        elif msg.topic == info["topics"]["status"]:
            print(f"[STATUS]    Retained state -> {payload}")
        elif msg.topic == info["topics"]["alert"]:
            print(f"[ALERT!!]   {payload}")

    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id="upm-client-monitor")
    client.username_pw_set(username, password)
    client.tls_set(cert_reqs=ssl.CERT_REQUIRED, tls_version=ssl.PROTOCOL_TLS_CLIENT)
    client.on_connect = on_connect
    client.on_message = on_message

    client.connect(info["host"], info["port"], keepalive=60)
    try:
        client.loop_forever()
    except KeyboardInterrupt:
        print("\nDisconnected cleanly.")
        client.disconnect()


if __name__ == "__main__":
    main()
