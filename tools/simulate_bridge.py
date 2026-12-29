"""Plays a bridge with five devices on an MQTT broker, to work on the Home Assistant page.

    python3 tools/simulate_bridge.py [--host localhost] [--port 1883] [--empty]

It answers "Pair new devices", "Forget" and updates as the firmware does. Type "refuse", "offline",
"online", "pair", "report" or "press" and Enter to make that happen. "refuse BadVersion" gives
another reason. After "quiet", the bedroom climate stops reporting, and after "talk" it goes on.
"more" adds four lamps, with a blind, a fan and a color light among them, and "fewer" removes
them. "renew" gives the button a new key, as if it had paired again. It answers a try of direct
control with "ran", or with what you type after "answer", such as "answer waits".
"crash" lets the desk panel say that it started after a crash.
"warn" lets the bedroom climate say a warning of its log.
The signal of a device gets better while somebody looks for a good place. "back" ends that.
"press hold" holds the button, and "change lid ON" lets a sensor say something else.
"live" gives the desk panel the switch "Live log", which writes some lines when it turns on.
Needs paho-mqtt.
"""

import argparse
import json
from pathlib import Path
import random
import struct
import sys
import threading
import time

import paho.mqtt.client as mqtt

LIBRARY = Path(__file__).parents[1] / "lib/espnow2mqtt/library.json"
VERSION = json.loads(LIBRARY.read_text())["version"]
BRIDGE = "espnow2mqtt/bridge"
BRIDGE_MAC = "b10203040506"
UPDATED_MAC = "a10203040504"  # the device that takes updates
PRODUCT = "desk_panel"  # which firmware it takes
FIRMWARE = "espnow2mqtt/firmware"
RELAY_MAC = UPDATED_MAC
FAR_MAC = "a10203040501"  # the device that needs the relay
PLACE_SPEEDS = {"SLOW": 1, "ON": 2, "FAST": 4}  # questions per second
QUIET_MAC = "a10203040505"  # the device that can stop reporting
PERMIT_JOIN_SECONDS = 120


def entity(platform, key, name, value=None, **more):
    return {"platform": platform, "key": key, "name": name, "value": value, **more}


def temperature(value):
    return entity(
        "sensor", "temperature", "Temperature", value,
        unit_of_measurement="°C", device_class="temperature", state_class="measurement",
    )  # fmt: skip


def battery(value):
    return entity(
        "sensor", "battery", "Battery", value,
        unit_of_measurement="%", device_class="battery", state_class="measurement",
        entity_category="diagnostic",
    )  # fmt: skip


def device(mac, name, model, rssi, loss, entities, expire_after=0):
    return {
        "mac": mac, "name": name, "model": model, "rssi": rssi, "loss": loss,
        "entities": entities, "expire_after": expire_after,
    }  # fmt: skip


DEVICES = [
    device("a10203040501", "Garden sensor", "ESP32-C3", -74, 12, [
        temperature("4.5"),
        entity("sensor", "moisture", "Soil moisture", "38", unit_of_measurement="%",
               device_class="moisture"),
        entity("sensor", "light_level", "Light level", "12", unit_of_measurement="lx",
               device_class="illuminance"),
        battery("9"),
    ], 1800),
    device("a10203040502", "Hall button", "ESP32-C6", -58, 0, [
        entity("event", "button", "Button", event_types=["press", "hold"]),
        battery("92"),
    ]),
    device("a10203040503", "Mailbox", "ESP32-C3", -73, 3, [
        entity("binary_sensor", "lid", "Lid", "OFF", device_class="opening"),
        battery("64"),
    ]),
    device("a10203040504", "Desk panel", "ESP32-S3", -49, 0, [
        entity("switch", "led", "LED", "ON"),
        entity("number", "brightness", "Brightness", "60", min=0, max=100, step=1),
        entity("select", "mode", "Mode", "comfort", options=["eco", "comfort"]),
        entity("button", "restart", "Restart"),
        entity("button", "identify", "Identify", device_class="identify", entity_category="config"),
    ]),
    device("a10203040505", "Bedroom climate", "ESP32-C3", -66, 1,
           [temperature("20.8"), battery("78")], 900),
]  # fmt: skip
# What the desk panel writes when its live log turns on
LIVE_LINES = [
    ("info", "app: Running through setup()"),
    ("debug", "sensor: 'Brightness': Sending state 60.00000 % with 0 decimals of accuracy"),
    ("warning", "sht4x: Communication with the sensor failed"),
    ("error", "component: display was marked as failed"),
]
LAMPS = [
    device(f"a1020304051{n}", f"Lamp {n}", "ESP32-C3", -60 - 8 * n, 0, [
        entity("switch", "power", "Power", "OFF"),
    ])
    for n in range(4)
]  # fmt: skip
LAMPS[0]["entities"].append(
    entity("binary_sensor", "battery", "Battery", "ON", device_class="battery")
)
# The topics of what a command can set are those of the entity, as the bridge writes them
LAMPS[3]["entities"].append(
    entity("cover", "blind", "Blind", "open",
           position_topic="espnow2mqtt/a10203040513/state/blind",
           position_template="{{ 100 if value == 'open' else 0 }}",
           set_position_topic="espnow2mqtt/a10203040513/set/blind",
           set_position_template="position={{ position }}")
)  # fmt: skip
LAMPS[2]["entities"].append(
    entity("fan", "fan", "Fan", "OFF",
           percentage_command_topic="espnow2mqtt/a10203040512/set/fan",
           percentage_command_template="speed={{ value }}", speed_range_max=3)
)  # fmt: skip
LAMPS[0]["entities"].append(
    entity("light", "spot", "Spot", "OFF", schema="template", command_on_template="ON",
           command_off_template="OFF", state_template="{{ value.lower() }}",
           brightness_template="{{ (value_json | default({})).get('brightness', '') }}",
           color_temp_template="{{ (value_json | default({})).get('color_temp', '') }}",
           min_mireds=153, max_mireds=500,
           red_template="{{ ((value_json | default({})).get('color') or [None] * 3)[0] }}",
           green_template="{{ ((value_json | default({})).get('color') or [None] * 3)[1] }}",
           blue_template="{{ ((value_json | default({})).get('color') or [None] * 3)[2] }}")
)  # fmt: skip
LAMPS[1]["entities"].append(
    entity("light", "dimmer", "Dimmer", "OFF", schema="template", command_on_template="ON",
           command_off_template="OFF", state_template="{{ value.lower() }}",
           brightness_template="{{ (value_json | default({})).get('brightness', '') }}")
)  # fmt: skip
NEW_DEVICE = device("a10203040506", "Window contact", "ESP32-C3", -55, 0, [
    entity("binary_sensor", "contact", "Contact", "OFF", device_class="window"),
    battery("100"),
])  # fmt: skip


class Simulation:
    def __init__(self, client, devices):
        self.client = client
        self.devices = {d["mac"]: d for d in devices}
        self.quiet = False
        self.pairing = None
        self.code = ""
        self.result = ("none", "", "")
        self.answer = "ran"  # to a try of direct control
        self.installed = self.latest = "1.2.0 (build 4)"
        self.started = time.time()

    def publish(self, topic, payload, retain=False):
        text = payload if isinstance(payload, str) else json.dumps(payload)
        self.client.publish(topic, text, qos=1, retain=retain)

    def connect(self):
        ident = f"espnow2mqtt_bridge_{BRIDGE_MAC}"
        availability = f"{BRIDGE}/availability"
        self.publish(availability, "online", True)
        self.publish(f"homeassistant/device/{ident}/config", {
            "device": {"identifiers": [ident], "name": "ESP-NOW Bridge"},
            "origin": {"name": "espnow2mqtt"},
            "components": {
                "permit_join": {
                    "platform": "switch", "name": "Pair new devices",
                    "unique_id": f"{ident}_permit_join",
                    "state_topic": f"{BRIDGE}/state",
                    "value_template": "{{ value_json['permit_join'] }}",
                    "command_topic": f"{BRIDGE}/set/permit_join",
                    "availability_topic": availability,
                },
            },
        }, True)  # fmt: skip
        self.publish_state()
        self.publish_health()
        for known in self.devices.values():
            self.describe(known)
        self.publish_update()
        self.publish("espnow2mqtt/a10203040504/watch", ["light.desk", "sun.sun"], True)
        self.report()

    def publish_state(self):
        result, mac, error = self.result
        count = f"{len(self.devices)} device{'' if len(self.devices) == 1 else 's'}"
        self.publish(f"{BRIDGE}/state", {
            "permit_join": "ON" if self.pairing else "OFF", "pairing_code": "set" if self.code else "",
            "last_pairing": result, "pairing_result": result, "pairing_device": mac,
            "pairing_error": error, "backup": count, "backup_state": "on",
        }, True)  # fmt: skip

    def publish_health(self):
        self.publish(f"{BRIDGE}/health", {
            "version": VERSION, "uptime": int(time.time() - self.started) + 273840, "boots": 4,
            "wifi_rssi": -57, "channel": 6, "free_heap": 148480, "devices": len(self.devices),
            "max_devices": 64, "max_links": 64, "links_version": 5, "temperature": 42,
        }, True)  # fmt: skip

    def publish_update(self, percent=None, running=False, problem=""):
        if UPDATED_MAC in self.devices:
            self.publish(f"espnow2mqtt/{UPDATED_MAC}/update", {
                "title": PRODUCT, "installed_version": self.installed, "latest_version": self.latest,
                "in_progress": running, "update_percentage": percent, "release_summary": problem,
            }, True)  # fmt: skip

    def install(self):
        for percent in (None, *range(0, 101, 5)):
            self.publish_update(percent, running=True)
            time.sleep(1)
        self.installed = self.latest
        self.publish_update()

    def offer(self, manifest):
        """Take a new firmware on the broker, as firmware.h describes it."""
        if not manifest:
            return
        at = 15 + manifest[14]  # after the label and the product
        version = manifest[at + 1 : at + 1 + manifest[at]].decode()
        build = f"build {struct.unpack_from('<I', manifest, at + 1 + manifest[at])[0]}"
        self.latest = f"{version} ({build})" if version else build
        self.publish_update()

    def describe(self, known):
        ident, base = f"espnow2mqtt_{known['mac']}", f"espnow2mqtt/{known['mac']}"
        components = {}
        for e in known["entities"]:
            fields = {k: v for k, v in e.items() if k not in ("key", "value")}
            fields["unique_id"] = f"{ident}_{e['key']}"
            if e["platform"] == "event":
                fields["state_topic"] = f"{base}/event/{e['key']}"
            elif e["platform"] == "tag":
                fields["topic"] = f"{base}/event/{e['key']}"
                fields["value_template"] = "{{ value_json['tag'] }}"
            elif e["platform"] != "button":
                fields["state_topic"] = f"{base}/state/{e['key']}"
            if e["platform"] in ("switch", "number", "select", "button", "light", "cover", "fan"):
                fields["command_topic"] = f"{base}/set/{e['key']}"
            if known["expire_after"] and "sensor" in e["platform"]:
                fields["expire_after"] = known["expire_after"]
            components[e["key"]] = fields
        components["e2m_forget"] = {
            "platform": "button", "name": "Forget", "unique_id": f"{ident}_e2m_forget",
            "command_topic": f"{base}/set/e2m_forget", "entity_category": "config",
            "availability": [{"topic": f"{BRIDGE}/availability"}],
        }  # fmt: skip
        if known["mac"] == UPDATED_MAC:
            components["e2m_update"] = {
                "platform": "update", "name": "Firmware", "unique_id": f"{ident}_e2m_update",
                "state_topic": f"{base}/update", "command_topic": f"{base}/set/e2m_update",
                "payload_install": "INSTALL", "device_class": "firmware",
            }  # fmt: skip
        self.publish(f"{base}/reachable", "online", True)
        self.publish(f"{base}/owner", f"{BRIDGE_MAC} 5 {known['mac']}0000", True)
        self.publish(f"homeassistant/device/{ident}/config", {
            "device": {
                "identifiers": [ident], "name": known["name"], "model": known["model"],
                "sw_version": f"1.2.0 (espnow2mqtt {VERSION})",
                "via_device": f"espnow2mqtt_bridge_{BRIDGE_MAC}",
            },
            "origin": {"name": "espnow2mqtt"},
            "availability": [
                {"topic": f"{BRIDGE}/availability"},
                {
                    "topic": f"{base}/reachable",
                    "value_template": "{{ 'offline' if value == 'offline' else 'online' }}",
                },
            ],
            "availability_mode": "all",
            "components": components,
        }, True)  # fmt: skip

    def report(self, only=None):
        for mac, known in list(self.devices.items()):
            if (only and mac != only) or (self.quiet and mac == QUIET_MAC):
                continue
            base = f"espnow2mqtt/{mac}"
            for e in known["entities"]:
                if e["value"] is not None:
                    retain = not known["expire_after"]
                    self.publish(f"{base}/state/{e['key']}", e["value"], retain)
            rssi = known["rssi"] + random.randint(-1, 1)
            route = {"route": "Bridge"}
            if mac == FAR_MAC:  # the bridge hears the relay, and the relay hears the device
                route = {"route": "Desk panel", "relay": RELAY_MAC, "relay_rssi": rssi}
                rssi = self.devices[RELAY_MAC]["rssi"]
            awake = {} if any(e["key"] == "battery" for e in known["entities"]) else {"awake": True}
            self.publish(
                f"{base}/diagnostics", {"rssi": rssi, "loss": known["loss"], **route, **awake}
            )

    def message(self, topic, payload):
        if topic == f"{BRIDGE}/set/permit_join":
            if payload == "ON":
                self.pairing = time.time()
            else:
                self.pairing, self.result = None, ("cancelled", "", "")
            self.publish_state()
            return
        if topic == f"{BRIDGE}/set/pairing_code":
            self.code = payload
            self.publish_state()
            return
        if topic == f"{BRIDGE}/set/try_link":
            target = payload.split(" ")[3:4]
            known = bool(target) and target[0] in self.devices
            result = self.answer if known else "UnknownDevice"
            self.publish(f"{BRIDGE}/link_result", f"{result} {payload}")
            return
        _, mac, _, key = topic.split("/")
        known = self.devices.get(mac)
        if not known:
            return
        if key == "e2m_update":
            threading.Thread(target=self.install, daemon=True).start()
        if key == "e2m_place":
            speed, _, way = payload.partition(" ")
            self.find_place(mac, PLACE_SPEEDS[speed], way or None)
            return
        if key == "e2m_forget":
            self.forget(mac)
            return
        for e in known["entities"]:
            if e["key"] == key and e["value"] is not None:
                e["value"] = payload
        self.report(mac)
        if key == "live_log" and payload == "ON":
            for level, text in LIVE_LINES:
                self.publish(f"espnow2mqtt/{mac}/log", {"level": level, "text": text})

    def find_place(self, mac, per_second, way):
        """Answers once instead of again and again, a little better each time.

        The device that needs the relay is silent if somebody tries it without that.
        """
        known = self.devices[mac]
        looks = known["looks"] = known.get("looks", 0) + 1
        heard = {"rssi": min(known["rssi"] + 4 * looks, -40), "loss": 0, "route": "Bridge"}
        relay = self.devices.get(way) or (mac == FAR_MAC and self.devices[RELAY_MAC])
        if relay:
            heard |= {"rssi": relay["rssi"], "route": relay["name"]}
            heard |= {"relay": relay["mac"], "relay_rssi": min(known["rssi"] + 4 * looks, -40)}
        asleep = any(e["key"] == "battery" for e in known["entities"])
        asked = 0 if asleep else min(looks, 10)
        silent = mac == FAR_MAC and way == "direct"
        for diagnostics in (None,) if silent else (None, heard):
            place = {
                "diagnostics": diagnostics,
                "asked": asked,
                "answers": 0 if silent else asked,
                "per_second": per_second,
                "fastest": max(PLACE_SPEEDS.values()),
                "way": way,
            }
            self.publish(f"espnow2mqtt/{mac}/place", place)

    def forget(self, mac):
        known = self.devices.pop(mac)
        self.publish(f"homeassistant/device/espnow2mqtt_{mac}/config", "", True)
        self.publish(f"espnow2mqtt/{mac}/watch", "", True)
        self.publish(f"espnow2mqtt/{mac}/owner", "", True)
        for e in known["entities"]:
            self.publish(f"espnow2mqtt/{mac}/state/{e['key']}", "", True)

    def pair(self):
        new = NEW_DEVICE
        self.devices[new["mac"]] = new
        self.pairing, self.result = None, ("paired", new["mac"], "")
        self.publish_state()
        time.sleep(1)
        self.describe(new)
        self.publish_state()
        time.sleep(0.5)
        self.report(new["mac"])

    def command(self, line):
        if line.startswith("refuse"):
            reason = line.removeprefix("refuse").strip() or "TooFarAway"
            self.result = ("refused", NEW_DEVICE["mac"], reason)
            self.publish_state()
        elif line == "pair" and self.pairing:
            self.pair()
        elif line in ("offline", "online"):
            self.publish(f"{BRIDGE}/availability", line, True)
        elif line in ("quiet", "talk"):
            # So short that nobody has to wait
            self.quiet = line == "quiet"
            known = self.devices[QUIET_MAC]
            self.describe({**known, "expire_after": 1} if self.quiet else known)
            self.report(QUIET_MAC)
        elif line == "more":
            for lamp in LAMPS:
                self.devices[lamp["mac"]] = lamp
                self.describe(lamp)
                self.report(lamp["mac"])
        elif line == "fewer":
            for lamp in LAMPS:
                if lamp["mac"] in self.devices:
                    self.forget(lamp["mac"])
        elif line.startswith("answer "):
            self.answer = line.removeprefix("answer ")
        elif line == "renew":
            self.publish("espnow2mqtt/a10203040502/owner", f"{BRIDGE_MAC} 5 a1020304050200ff", True)
        elif line == "report":
            self.report()
        elif line == "back":
            for known in self.devices.values():
                known.pop("looks", None)
        elif line == "live":
            known = self.devices[UPDATED_MAC]
            if not any(e["key"] == "live_log" for e in known["entities"]):
                known["entities"].append(
                    entity("switch", "live_log", "Live log", "OFF", entity_category="config")
                )
            self.describe(known)
            self.report(UPDATED_MAC)
        elif line == "warn":
            self.publish(f"espnow2mqtt/{QUIET_MAC}/log", {
                "level": "warning", "text": "sht4x: Communication with the sensor failed",
            })  # fmt: skip
        elif line == "crash":
            known = self.devices[UPDATED_MAC]
            self.publish(f"espnow2mqtt/{UPDATED_MAC}/diagnostics", {
                "rssi": known["rssi"], "loss": known["loss"], "route": "Bridge", "awake": True,
                "start": "crash",
            })  # fmt: skip
        elif line.startswith("change "):
            _, key, value = line.split(" ", 2)
            for mac, known in self.devices.items():
                for e in known["entities"]:
                    if e["key"] == key:
                        e["value"] = value
                        self.report(mac)
        elif line == "press hold":
            self.publish("espnow2mqtt/a10203040502/event/button", {"event_type": "hold"})
        elif line == "press":
            self.publish("espnow2mqtt/a10203040502/event/button", {"event_type": "press"})
            self.publish("espnow2mqtt/a10203040502/call", {
                "action": "light.toggle", "entity_id": "light.desk", "data": "",
            })  # fmt: skip


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--host", default="localhost")
    parser.add_argument("--port", type=int, default=1883)
    parser.add_argument("--empty", action="store_true", help="start without devices")
    parser.add_argument(
        "--pair-after", type=float, default=8, help="seconds until a new device pairs"
    )
    args = parser.parse_args()

    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
    client.will_set(f"{BRIDGE}/availability", "offline", 1, True)
    simulation = Simulation(client, [] if args.empty else DEVICES)

    def on_connect(*_):
        client.subscribe([(f"{BRIDGE}/set/#", 1), ("espnow2mqtt/+/set/+", 1)])
        client.subscribe(f"{FIRMWARE}/{PRODUCT}", 1)
        simulation.connect()

    client.on_connect = on_connect

    def on_message(_client, _data, message):
        if message.topic.startswith(FIRMWARE):
            simulation.offer(message.payload)
        else:
            simulation.message(message.topic, message.payload.decode())

    client.on_message = on_message
    client.connect(args.host, args.port)
    client.loop_start()
    threading.Thread(
        target=lambda: [simulation.command(line.strip()) for line in sys.stdin], daemon=True
    ).start()

    ticks = 0
    while True:
        time.sleep(1)
        ticks += 1
        if simulation.pairing:
            open_for = time.time() - simulation.pairing
            if open_for > PERMIT_JOIN_SECONDS:
                simulation.pairing, simulation.result = None, ("timeout", "", "")
                simulation.publish_state()
            elif open_for > args.pair_after and NEW_DEVICE["mac"] not in simulation.devices:
                simulation.pair()
        # Home Assistant drops values that arrive while it still adds the entities
        if ticks == 5 or ticks % 60 == 0:
            simulation.publish_health()
            simulation.report()


if __name__ == "__main__":
    main()
