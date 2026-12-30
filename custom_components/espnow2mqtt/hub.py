"""What the bridges and their devices say on MQTT.

A bridge talks on espnow2mqtt/<name>/..., a device on espnow2mqtt/<mac>/.... Both also have a
retained discovery message for Home Assistant's MQTT integration, which says what they are.
"""

import asyncio
from collections import deque
from collections.abc import Callable, Mapping
from dataclasses import fields
from datetime import datetime, timedelta
import logging
import math
import re
from typing import Any

from homeassistant.components import mqtt
from homeassistant.config_entries import SIGNAL_CONFIG_ENTRY_CHANGED, ConfigEntry, ConfigEntryChange
from homeassistant.const import CONF_DISCOVERY
from homeassistant.core import CALLBACK_TYPE, Event, HomeAssistant, callback
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers import device_registry as dr, entity_registry as er
from homeassistant.helpers.dispatcher import async_dispatcher_connect, async_dispatcher_send
from homeassistant.helpers.event import async_track_time_interval
from homeassistant.helpers.storage import Store
from homeassistant.loader import async_get_loaded_integration
from homeassistant.util import dt as dt_util

from .approvals import Approvals, Request
from .automations import Automations
from .backup import BackupKey
from .bridge_actions import (
    ANTENNA_ACTION,
    CHANNEL_ACTION,
    COLOR_LED_ACTION,
    LED_ACTION,
    NAME_ACTION,
    BridgeActions,
)
from .connections import AUTOMATIC, DIRECT, connections_text, parse_connections
from .const import (
    CONF_REPORT_PROBLEMS,
    DEVICE_VERSION,
    DISCOVERY_TOPIC,
    DOMAIN,
    LIBRARY_KEY_PREFIX,
    PERMIT_JOIN_SECONDS,
    SIGNAL_CHANGED,
)
from .direct_control import DirectControl
from .errors import error, need_mqtt
from .esphome_bridge import ESPHOME_ENTRIES, is_in_esphome, name_with_action
from .firmware import numbers
from .installs import Installs
from .leftovers import TOPIC as LEFTOVERS_TOPIC, Leftovers
from .links import (
    ONLY_IF_VERSION,
    check_kind,
    commands_for,
    event_types,
    local_time,
    parse_links,
    parse_result,
    trigger_kind,
    values_for,
)
from .model import (
    Bridge,
    Contact,
    Device,
    Download,
    Pairing,
    Restore,
    Update,
    integer,
    json_object,
)
from .moved_device import Before, async_find_before, async_find_replaced, async_keep_entities
from .mqtt_login import stored_login
from .pictures import Pictures
from .problems import Problem, Problems
from .radios import RADIO_FREQUENCY, Radios
from .run_actions import RunActions
from .updates import FirmwareUpdates
from .usb_bridges import GONE_AFTER, UsbBridges
from .usb_switch import ACTION as CABLE_ACTION

MAC = re.compile(r"[0-9a-f]{12}")
DEVICE_ID = re.compile(rf"{DOMAIN}_({MAC.pattern})")
BRIDGE_ID = re.compile(rf"{DOMAIN}_bridge_({MAC.pattern})")

# How a device says its own version and that of the library in it
VERSIONS = re.compile(r"(?:(?P<own>.*) \()?espnow2mqtt (?P<library>[^ ()]+)\)?")

_LOGGER = logging.getLogger(__name__)

FORGET_TIMEOUT = 10  # seconds
MOVE_TIMEOUT = 20  # seconds. The bridges give up before that
# Why a bridge can't move a device, by the name of the error in the firmware
MOVE_ERRORS = {
    "NoAnswer": "move_no_answer",
    "NoBackupKey": "move_other_key",
    "AuthFailed": "move_other_key",
    "TooManyDevices": "move_full",
    "NoMemory": "move_full",
    "Updating": "update_running",
    "Busy": "move_running",
    "UnreadableBackup": "move_unreadable_backup",
    "UnknownDevice": "move_elsewhere",
}
RELAY_SAYS_SINCE = (0, 48, 1)  # the first version of a relay that says that it is one
PLACE_SPEEDS = {1: "SLOW", 2: "ON", 4: "FAST"}  # questions per second
PLACE_AGAIN = timedelta(seconds=5)  # the bridge stops after 20 seconds without it
NOTIFY_DELAY = 0.1  # seconds, because one report is several messages
SAVE_DELAY = 5 * 60  # seconds
MAX_ACTIVITY = 100

# Why a device started, as the bridge names it
STARTS = ("power", "reset", "restart", "crash", "watchdog", "brownout", "other")

# What a device has in its log, as the bridge names it. The page lists these two
LEVELS = ("error", "warning")
# With the switch "Live log" on, a device sends every line. The page of the device shows the last ones
LIVE_LEVELS = (*LEVELS, "info", "debug")
LIVE_KEY = "live_log"
LIVE_LINES = 100
LINE_WHILE = timedelta(days=1)
# A broker that stops says that all bridges are offline, and then its connection ends
BROKER_STOPS = timedelta(seconds=5)
# ESPHome warns that a warning is over, too. The other line is about the bridge that was away
NOISE = re.compile(
    r"component: .* cleared (Warning|Error) flag"
    r"|component: espnow2mqtt_device set Warning flag: no bridge answers"
)

# A button would soon push everything else out, so what devices do has its own list
DOINGS = ("event", "tag", "call")

# So has what changes on them. One entity gets this many lines in a while, and then its last
# line counts on, because a motion sensor would push out the rest
CHANGES = ("control", "sensor")
CHANGE_LINES = 3
CHANGE_WHILE = timedelta(hours=1)

# Entities with a state that people care about, unlike a reading
CONTROLS = (
    *("switch", "light", "fan", "cover", "valve", "lock", "climate"),
    *("siren", "humidifier", "water_heater", "number", "select", "text"),
    *("date", "time", "datetime", "alarm_control_panel", "vacuum", "lawn_mower"),
)
# Not opening, closing and the like, because the end of it follows soon
SETTLED = ("on", "off", "open", "closed", "locked", "unlocked", "jammed")
# Not arming, pending and disarming
ALARM_SETTLED = ("disarmed", "triggered")
# Not returning
ROBOT_SETTLED = ("cleaning", "mowing", "docked", "paused", "idle", "error")
# When one of these ends, it says nothing new
MOMENTS = ("motion", "moving", "sound", "vibration")

# How long a device may be silent, in seconds, if it doesn't say so itself
QUIET_AFTER = 7 * 24 * 3600  # it can be a button that nobody presses
QUIET_AWAKE_AFTER = 5 * 60  # one that never sleeps talks every minute. The bridge has the same
QUIET_CHECK = timedelta(seconds=10)
ESPHOME_CHECK = timedelta(seconds=30)  # while somebody looks at the page
# After Home Assistant or a bridge was away, a device gets this time to report again
MAX_GRACE = 24 * 3600

# A device that wakes by a timer reports at the same distance again and again. After some of
# those, it counts as silent when it misses a few reports, which is a lot sooner than a week

# How a bridge sent a firmware, in its message about a download
DELIVERY = (
    *("size", "long_fast", "long", "fast", "normal", "again", "relayed"),
    *("mbit_11", "mbit_5", "mbit_1", "unconfirmed", "packet_us"),
)
MIN_GAP = 60  # seconds. What comes sooner belongs to the same report, or somebody pressed a button
MISSED_REPORTS = 3
MIN_QUIET = 3600

# The page shows a silent device at once. Outside of it, it has to be silent for this much longer
REPORT_AFTER = 3600

# Each packet is sent up to four times, so a device works well with less than this
HIGH_LOSS = 30  # percent, also in the page


LOW_BATTERY = 15  # percent, also in the page
GOOD_BATTERY = 20  # it has to rise to this before it counts as low again

# Not all of espnow2mqtt/#, because new firmware for devices is there, too, and it is not text
TOPICS = (
    *("availability", "state", "health", "links", "link_result", "connections", "move_result"),
    *("state/+", "event/+", "diagnostics", "call", "watch", "update", "download", "owner"),
    "log",
)

HEALTH_FIELDS = (
    "version",
    "uptime",
    "boots",
    "wifi_rssi",
    "channel",
    "free_heap",
    "devices",
    "max_devices",
    "max_links",
    "links_version",
    "connections",
    "moves",
    "max_channel",
    "temperature",
    "low_power",
    "long_range",
)


def stored_contacts(hass: HomeAssistant) -> Store[dict[str, dict[str, Any]]]:
    """Return the file that keeps the contacts."""
    return Store(hass, 1, DOMAIN)


def stored_activity(hass: HomeAssistant) -> Store[list[dict[str, Any]]]:
    """Return the file that keeps the recent activity."""
    return Store(hass, 1, f"{DOMAIN}.activity")


def _text(value: Any) -> str:
    return value if isinstance(value, str) else ""


def _versions(text: str) -> tuple[str, str]:
    """Split what a device says into the version of its firmware and that of the library."""
    if found := VERSIONS.fullmatch(text):
        return found["own"] or "", found["library"]
    return text, ""


def _setting(component: dict[str, Any], payload: str) -> str | None:
    """Return what the state of a control or an on/off sensor means, in Home Assistant's words."""
    match component.get("platform"):
        case "binary_sensor" | "switch":
            state = payload.lower()
        case "light" | "fan" | "cover" | "valve" | "lock" | "siren" | "humidifier":
            state = _text(json_object(payload).get("state")).lower()
        case "alarm_control_panel":
            return payload if payload in ALARM_SETTLED or payload.startswith("armed_") else None
        case "vacuum" | "lawn_mower":
            state = _text(json_object(payload).get("state"))
            return state if state in ROBOT_SETTLED else None
        case "device_tracker":
            return payload if payload in ("home", "not_home") else None
        case "climate" | "water_heater":
            return _text(json_object(payload).get("mode")) or None
        case "datetime":
            moment = dt_util.parse_datetime(payload)
            return f"{dt_util.as_local(moment):%Y-%m-%d %H:%M:%S}" if moment else None
        case "number" | "select" | "text" | "date" | "time":
            return payload if payload != "None" else None
        case _:
            return None
    return state if state in SETTLED else None


def _signal(diagnostics: Mapping[str, Any]) -> dict[str, Any]:
    """Return how well a bridge heard a device, and on which way."""
    relays = integer(diagnostics.get("relays"))
    # With two relays, older bridges say it of the last one, which the packet didn't go to first
    heard_first = "first_relay_rssi" if (relays or 1) > 1 else "relay_rssi"
    return {
        "rssi": integer(diagnostics.get("rssi")),
        "route": _text(diagnostics.get("route")) or None,
        "relay": _text(diagnostics.get("relay")) or None,
        "relays": relays,
        "first_relay": _text(diagnostics.get("first_relay")) or None,
        "relay_rssi": integer(diagnostics.get(heard_first)),
    }


def _integers(value: Any) -> list[int]:
    return [v for v in value if integer(v) is not None] if isinstance(value, list) else []


class Hub:
    """Follows every bridge on the broker."""

    def __init__(self, hass: HomeAssistant, entry: ConfigEntry) -> None:
        """Start with nothing known. The retained messages fill it."""
        self._hass = hass
        self._entry = entry
        self._bridges: dict[str, Bridge] = {}
        self._devices: dict[str, Device] = {}
        self._contacts: dict[str, Contact] = {}
        self._updates: dict[str, Update] = {}
        self._downloads: dict[str, Download] = {}
        self._bridge_ids: dict[str, tuple[str, str]] = {}  # bridge name to its MAC and title
        self._activity: deque[dict[str, Any]] = deque(maxlen=MAX_ACTIVITY)
        self._broker_gone = False
        self._cut_off: set[str] = set()  # the bridges that only lost the broker
        self._doings: deque[dict[str, Any]] = deque(maxlen=MAX_ACTIVITY)
        self._changes: deque[dict[str, Any]] = deque(maxlen=MAX_ACTIVITY)
        self._lines: deque[dict[str, Any]] = deque(maxlen=MAX_ACTIVITY)  # of the logs of devices
        self._live: dict[str, deque[dict[str, str]]] = {}  # gone after a restart of Home Assistant
        self._settings: dict[str, dict[str, str]] = {}  # MAC and key to the last state
        self._forgetting: dict[str, asyncio.Future[None]] = {}
        # The bridge that a device is on its way to, and the one that it came from
        self._moving: dict[str, tuple[str, asyncio.Future[str]]] = {}
        self._moved: dict[str, tuple[str, str | None]] = {}
        self._unsubscribe: list[CALLBACK_TYPE] = []
        self._notify_timer: asyncio.TimerHandle | None = None
        # When each bridge last reported its health, by its name
        self._heard: dict[str, float] = {}
        self._approvals = Approvals(hass)
        self.direct = DirectControl(
            hass,
            self._bridges,
            self._devices,
            self._approvals,
            self._bridge,
            self._log,
            self._changed,
        )
        self._problems = Problems(hass)
        self._leftovers = Leftovers(hass)
        # By the entry of ESPHome's integration that somebody has to remove: the MAC address of
        # its device, what there is of it, and the device in the registry that takes over from it
        self._takes_over: dict[str, tuple[str, Before, str]] = {}
        self._reports_problems = entry.options.get(CONF_REPORT_PROBLEMS, True)
        self.firmware = FirmwareUpdates(hass, entry, self._changed)
        self.installs = Installs(
            hass, entry, self.firmware, self._updates, self._online_device, self._changed
        )
        self.radios = Radios(hass, entry, self._online_bridge_of, self._changed)
        self.usb = UsbBridges(hass, entry, self._changed, lambda: self.backup_key.async_send())
        self.bridge_actions = BridgeActions(
            hass,
            self._bridges,
            self._bridge_ids,
            self._devices,
            self._contacts,
            self.usb,
            self._online_bridge,
            self._changed,
        )
        self.backup_key = BackupKey(
            hass,
            entry,
            self.usb,
            lambda: {mac for mac, _ in self._bridge_ids.values()},
            self._changed,
        )
        self._store = stored_contacts(hass)
        self._activity_store = stored_activity(hass)
        self.automations = Automations(hass, self._changed)
        self._save_waits = False
        # From before the restart, by the name of the bridge
        self._offline: dict[str, datetime] = {}
        self._restores: dict[str, Restore] = {}

    async def async_start(self) -> None:
        """Load what was saved and subscribe."""
        known = {f.name for f in fields(Contact)}
        for mac, contact in (await self._store.async_load() or {}).items():
            # A newer version may have saved more, if somebody went back to this one
            self._contacts[mac] = Contact(**{k: v for k, v in contact.items() if k in known})
        self._plan_takeovers()
        for entry in await self._activity_store.async_load() or []:
            self._remember(entry)
            self._recall(entry)
        await self.direct.async_start()
        await self._approvals.async_start()
        hass = self._hass
        self._unsubscribe = [
            await mqtt.async_subscribe(
                hass, DISCOVERY_TOPIC.format("+"), self._on_discovery, qos=1
            ),
            *[
                await mqtt.async_subscribe(hass, f"{DOMAIN}/+/{topic}", self._on_message, qos=1)
                for topic in TOPICS
            ],
            await Pictures(hass).async_subscribe(),
            await RunActions(hass, self._online_bridge_of).async_subscribe(),
            await self.radios.async_subscribe(),
            await mqtt.async_subscribe(
                hass, LEFTOVERS_TOPIC, self._leftovers.async_on_message, qos=1
            ),
            mqtt.async_subscribe_connection_status(hass, self._on_connection),
            hass.bus.async_listen(er.EVENT_ENTITY_REGISTRY_UPDATED, self._on_registry),
            hass.bus.async_listen(dr.EVENT_DEVICE_REGISTRY_UPDATED, self._on_registry),
            hass.bus.async_listen(dr.EVENT_DEVICE_REGISTRY_UPDATED, self._on_deleted, _is_deletion),
            async_dispatcher_connect(hass, SIGNAL_CONFIG_ENTRY_CHANGED, self._on_entry_change),
            async_track_time_interval(hass, self._find_problems, QUIET_CHECK),
            async_track_time_interval(hass, self.installs.async_look_at_esphome, ESPHOME_CHECK),
        ]
        self.backup_key.async_start()
        await self.automations.async_start()
        await self.usb.async_start()

    async def async_stop(self) -> None:
        """Unsubscribe."""
        while self._unsubscribe:
            self._unsubscribe.pop()()
        if self._notify_timer:
            self._notify_timer.cancel()
        self._approvals.async_stop()
        self.automations.async_stop()
        self._problems.async_show([])
        self.backup_key.async_stop()
        await self.usb.async_stop()

    async def async_save(self) -> None:
        """Save the contacts and the activity now."""
        await self._store.async_save(self._saved())
        await self._activity_store.async_save(self._all_activity())
        await self.direct.async_save()

    # What the page shows

    @callback
    def snapshot(self) -> dict[str, Any]:
        """Return everything that the page shows, ready for JSON.

        diagnostics.py lists what is private. Add a new address or name there.
        """
        return {
            "mqtt_connected": mqtt.is_connected(self._hass),
            "finds_devices": self._finds_devices(),
            "bridges": [
                self._bridge_snapshot(b)
                for b in sorted(self._bridges.values(), key=lambda b: b.name)
            ],
            "devices": [self._device_snapshot(d) for d in self._devices.values()],
            "activity": self._all_activity(),
            # The page asks for the key itself only when someone wants to see it
            "has_backup_key": self.backup_key.key is not None,
            # Until then, a bridge that changes to Wi-Fi asks for it
            "has_mqtt_login": stored_login(self._hass) is not None,
            "firmware_key": self.firmware.public_key,
            **self.installs.snapshot(),
            "usb": self.usb.snapshot(),
            "version": str(async_get_loaded_integration(self._hass, DOMAIN).version),
            "device_version": DEVICE_VERSION,
        }

    def _finds_devices(self) -> bool:
        """Return if Home Assistant makes entities from what the bridge says."""
        entries = self._hass.config_entries.async_entries(mqtt.DOMAIN)
        options = entries[0].options if entries else {}
        prefix = options.get(mqtt.CONF_DISCOVERY_PREFIX, mqtt.DEFAULT_PREFIX)
        return options.get(CONF_DISCOVERY, True) and DISCOVERY_TOPIC.startswith(f"{prefix}/")

    @callback
    def is_online(self, mac: str) -> bool:
        """Return if the bridge with this MAC address is connected to MQTT."""
        return any(
            bridge.online and self._bridge_ids.get(bridge.name, ("",))[0] == mac
            for bridge in self._bridges.values()
        )

    def _bridge_snapshot(self, bridge: Bridge) -> dict[str, Any]:
        pairing = bridge.pairing
        # The broker keeps what a bridge said last, also if its power failed while pairing was open
        ended = pairing.status == "open" and not bridge.online
        status = "cancelled" if ended else pairing.status
        ends_in = None
        if pairing.status == "open" and pairing.ends_at is not None:
            ends_in = max(0, round(pairing.ends_at - self._hass.loop.time()))
        mac, title = self._bridge_ids.get(bridge.name, (None, None))
        usb = self.usb.async_get(mac)
        return {
            "name": bridge.name,
            "mac": mac,
            "title": title or "ESP-NOW Bridge",
            "device_id": self._registry_id(f"{DOMAIN}_bridge_{mac}"),
            # Without the broker, nobody hears it
            "online": bridge.online and mqtt.is_connected(self._hass),
            "since": bridge.since.isoformat(),
            "offline_since": bridge.offline_since and bridge.offline_since.isoformat(),
            "restore": self._restore_snapshot(bridge),
            "has_code": bridge.has_code,
            # It reports its health once a minute, but a new channel at once
            "health": {**bridge.health, "channel": usb.info["channel"]} if usb else bridge.health,
            "update_entity": self.bridge_actions.update_entity(mac, on_usb=usb is not None),
            "backup": bridge.backup,
            "backup_state": bridge.backup_state,
            "backup_error": self.backup_key.error(mac),
            "led": {
                # Not for a bridge that has the pin in its YAML
                "can_set": self.bridge_actions.has_action(mac, LED_ACTION),
                "can_set_color": self.bridge_actions.has_action(mac, COLOR_LED_ACTION),
                "pin": bridge.led_pin,
                "inverted": bridge.led_inverted,
                "color": bridge.led_color,
            },
            "antenna": {
                "can_set": self.bridge_actions.has_action(mac, ANTENNA_ACTION),
                "low": bridge.antenna_low,
                "high": bridge.antenna_high,
            },
            "links": self.direct.snapshot(bridge),
            "automations": self._automations_snapshot(bridge),
            # It can still get the name of another one, with its devices
            "can_take_over": self.bridge_actions.has_action(mac, NAME_ACTION),
            # Wi-Fi gives a bridge the channel of the router
            "port": usb.port if usb else None,
            "can_set_channel": self.bridge_actions.has_action(mac, CHANNEL_ACTION),
            "more_channels": self.bridge_actions.more_channels(bridge),
            # Over Wi-Fi, if it can install the other firmware by itself
            "can_use_cable": name_with_action(self._hass, mac, CABLE_ACTION) is not None,
            "pairing": {
                "status": status,
                "device": pairing.device,
                "message": pairing.message,
                "ends_in": ends_in,
            },
        }

    def _automations_snapshot(self, bridge: Bridge) -> list[dict[str, Any]]:
        if not bridge.health.get("max_links"):
            return []
        components = {
            (device.mac, key): component
            for device in self._devices.values()
            if device.bridge == bridge.name
            for key, component in device.components.items()
        }
        entities = {
            entity_id: place
            for place, component in components.items()
            if (entity_id := self._entity_id(component))
        }
        version = bridge.health.get("links_version", 1)
        return self.automations.snapshot(entities, components, version)

    def _restore_snapshot(self, bridge: Bridge) -> dict[str, Any] | None:
        if not (restore := bridge.restore):
            return None
        return {
            "at": restore.at.isoformat(),
            "done_at": restore.done_at and restore.done_at.isoformat(),
            "missing": self._missing(bridge),
        }

    def _device_snapshot(self, device: Device) -> dict[str, Any]:
        contact = self._contacts.get(device.mac, Contact())
        wakes_every, awake_ms = contact.usual_wakes
        update = self._updates.get(device.mac)
        device_id = self._registry_id(f"{DOMAIN}_{device.mac}")
        before = async_find_before(self._hass, device.mac, device_id)
        return {
            "mac": device.mac,
            "bridge": device.bridge,
            "name": device.name,
            "model": device.model,
            "sw_version": device.sw_version,
            "library": device.library,
            "device_id": device_id,
            # What ESPHome's integration has of it, if it was on Wi-Fi before. It waits when somebody
            # wants this one in its place, and still has to remove it there.
            "before": before and {**before.snapshot(self._hass), "waits": contact.replaces_old},
            "expire_after": device.expire_after,
            "interval": contact.interval,
            "last_seen": contact.last_seen,
            "rssi": contact.rssi,
            "loss": contact.loss,
            "lossy": contact.is_lossy,
            "route": contact.route,
            "relay": self._relay(device),
            "relays": contact.relays,
            "first_relay": contact.first_relay if contact.first_relay in self._devices else None,
            "relay_rssi": contact.relay_rssi,
            "is_relay": contact.is_relay,
            "long_range": contact.long_range,
            "connection": self._connection(device),
            "choice_failed": contact.choice_failed,
            "problem": contact.problem,
            "quiet": contact.quiet,
            "low_battery": contact.low_battery,
            "awake": contact.awake,
            "awake_ms": awake_ms,
            "wakes_every": wakes_every,
            "learns_wakes": contact.learns_wakes,
            "battery": contact.battery,
            "update": vars(update) if update else None,
            **self.installs.device_snapshot(device, update),
            "requests": self._approvals.requests(device.mac),
            "live_log": self._live_log(device),
            "decisions": self._approvals.decisions(device.mac),
            "entities": [
                {
                    "key": key,
                    # Without a name, Home Assistant shows it with that of the device
                    "name": _text(component.get("name")) or device.name,
                    "platform": _text(component.get("platform")),
                    "device_class": component.get("device_class"),
                    "trigger": trigger_kind(component),
                    "check": check_kind(component),
                    "event_types": event_types(component),
                    "unit": component.get("unit_of_measurement"),
                    "commands": commands_for(component),
                    "values": values_for(component),
                    "entity_id": self._entity_id(component),
                }
                for key, component in (device.components | self.radios.configs(device.mac)).items()
                if not key.startswith(LIBRARY_KEY_PREFIX)
            ],
        }

    def _entity_id(self, component: dict[str, Any]) -> str | None:
        # MQTT has no radios, so those are from here
        of = DOMAIN if component.get("platform") == RADIO_FREQUENCY else mqtt.DOMAIN
        return er.async_get(self._hass).async_get_entity_id(
            _text(component.get("platform")), of, _text(component.get("unique_id"))
        )

    def _live_log(self, device: Device) -> dict[str, Any] | None:
        """What a device with the switch "Live log" wrote while it was on."""
        if device.components.get(LIVE_KEY, {}).get("platform") != "switch":
            return None
        return {
            "on": self._settings.get(device.mac, {}).get(LIVE_KEY) == "ON",
            "lines": list(self._live.get(device.mac, ())),
        }

    def _registry_device(self, identifier: str) -> dr.DeviceEntry | None:
        if entries := self._hass.config_entries.async_entries(mqtt.DOMAIN):
            return dr.async_get(self._hass).async_get_device_by_identifier(
                (mqtt.DOMAIN, identifier), entries[0].entry_id
            )
        return None

    def _registry_id(self, identifier: str) -> str | None:
        device = self._registry_device(identifier)
        return device.id if device else None

    def _title(self, ident: str, name: str) -> str:
        """Return the name that the user gave to a device or a bridge, or else its own."""
        device = self._registry_device(f"{DOMAIN}_{ident}")
        return (device and device.name_by_user) or name

    @callback
    def _changed(self) -> None:
        if self._notify_timer is None:
            self._notify_timer = self._hass.loop.call_later(NOTIFY_DELAY, self._notify)

    @callback
    def _notify(self) -> None:
        self._notify_timer = None
        self._approvals.async_notify({d.mac: d.name for d in self._devices.values()})
        async_dispatcher_send(self._hass, SIGNAL_CHANGED)

    @callback
    def _log(self, kind: str, *, device: str | None = None, **more: Any) -> None:
        known = self._devices.get(device) if device else None
        self._remember(
            {
                "time": dt_util.utcnow().isoformat(),
                "type": kind,
                "mac": device,
                "name": known.name if known else None,
                **more,
            }
        )
        self._save_later()

    def _remember(self, entry: dict[str, Any]) -> None:
        if entry["type"] in DOINGS:
            self._doings.append(entry)
        elif entry["type"] in CHANGES:
            self._changes.append(entry)
        elif entry["type"] == "logged":
            self._lines.append(entry)
        else:
            self._activity.append(entry)

    def _recall(self, entry: dict[str, Any]) -> None:
        """Take what a bridge did before the restart of Home Assistant from the activity."""
        at = datetime.fromisoformat(entry["time"])
        match entry["type"]:
            case "offline":
                self._offline[entry["bridge"]] = at
            case "online":
                self._offline.pop(entry["bridge"], None)
            case "restored":
                self._restores[entry["bridge"]] = Restore(at)
            case "all_back":
                if restore := self._restores.get(entry["bridge"]):
                    restore.done_at = at

    def _all_activity(self) -> list[dict[str, Any]]:
        entries = [*self._activity, *self._doings, *self._changes, *self._lines]
        return sorted(entries, key=lambda entry: entry["time"])

    # Who connects how, and who is quiet

    def _relay(self, device: Device) -> str | None:
        """Return the MAC address of the relay that a device uses, if it is a known device."""
        contact = self._contacts.get(device.mac, Contact())
        if contact.relay:
            return contact.relay if contact.relay in self._devices else None
        # An older bridge says only the name
        named = [
            d.mac
            for d in self._devices.values()
            if d.name == contact.route and d.bridge == device.bridge and d is not device
        ]
        return named[0] if len(named) == 1 else None

    def _connection(self, device: Device) -> str | None:
        """Return what the user chose for a device: DIRECT, or a relay that is still there."""
        bridge = self._bridges.get(device.bridge)
        way = bridge.connections.get(device.mac) if bridge else None
        return way if way in {DIRECT, *self._devices} else None

    def _relays(self) -> set[str | None]:
        return {self._relay(device) for device in self._devices.values()}

    def _quiet_after(self, device: Device, relays: set[str | None]) -> int:
        # An older bridge doesn't say who is awake, but a relay always is
        awake = self._contacts[device.mac].awake or device.mac in relays
        if awake:
            return min(device.expire_after or QUIET_AWAKE_AFTER, QUIET_AWAKE_AFTER)
        if device.expire_after:
            return device.expire_after
        contact = self._contacts[device.mac]
        if (interval := contact.interval) is None:
            return QUIET_AFTER
        # The longest one, in case its user has just given it more time to sleep
        after = max(interval * MISSED_REPORTS, max(contact.gaps) * 3 // 2, MIN_QUIET)
        return min(after, QUIET_AFTER)

    @callback
    def _find_problems(self, now: datetime) -> None:
        if not mqtt.is_connected(self._hass):
            return
        self._find_quiet(now)
        self._end_stale_online()
        self._plan_takeovers()
        self._entry.async_create_task(
            self._hass, self._leftovers.async_clear(self._needs_no_offer), eager_start=True
        )
        if self._reports_problems:
            self._problems.async_show(self._lasting_problems(now))

    def _end_stale_online(self) -> None:
        """Say "offline" for a bridge on a cable that the broker calls online, and that isn't there.

        A bridge on Wi-Fi has a last will for that. One on a cable uses Home Assistant's connection,
        which has none for it, so its "online" stays if Home Assistant ends without a word. A bridge
        that has moved to Wi-Fi since reports its health every minute, and is left alone.
        """
        now = self._hass.loop.time()
        for mac in self.usb.async_gone():
            for bridge in self._bridges.values():
                if (
                    bridge.online
                    and self._bridge_ids.get(bridge.name, ("",))[0] == mac
                    and now - self._heard.get(bridge.name, -math.inf) > GONE_AFTER
                ):
                    self._hass.async_create_task(
                        mqtt.async_publish(
                            self._hass, f"{DOMAIN}/{bridge.name}/availability", "offline", 1, True
                        )
                    )

    def _needs_no_offer(self, mac: str, since: datetime) -> bool:
        """Return if a message for ESPHome's integration about a board has no use any more."""
        if any(mac == known for known, _ in self._bridge_ids.values()) and is_in_esphome(
            self._hass, mac
        ):
            # The message would bring back an old IP address when Home Assistant restarts
            return True
        # Or the board has talked in another way since. Neither one has Wi-Fi as well.
        if self.usb.async_get(mac):
            return True
        contact = self._contacts.get(mac)
        seen = contact.last_seen if mac in self._devices and contact else None
        return seen is not None and datetime.fromisoformat(seen) > since

    def _find_quiet(self, now: datetime) -> None:
        relays = self._relays()
        found = False
        for mac, device in self._devices.items():
            contact = self._contacts.get(mac)
            bridge = self._bridges.get(device.bridge)
            if not contact or not contact.last_seen or contact.quiet or device.comes_and_goes:
                continue
            if not bridge or not bridge.online:
                continue
            after = self._quiet_after(device, relays)
            silence = (now - datetime.fromisoformat(contact.last_seen)).total_seconds()
            listening = (now - bridge.since).total_seconds()
            if silence > after and listening > min(after, MAX_GRACE):
                contact.quiet = found = True
                self._log("quiet", device=mac, bridge=device.bridge, seconds=round(silence))
        if found:
            self._changed()

    def _lasting_problems(self, now: datetime) -> list[Problem]:
        """Return what deserves a message. One cause gives one message, not one per device."""
        found = [
            Problem(
                "bridge_offline",
                bridge.name,
                name=self._title(f"bridge_{mac}", title or bridge.name),
            )
            for bridge in self._bridges.values()
            for mac, title in [self._bridge_ids.get(bridge.name, ("", ""))]
            if not bridge.online and (now - bridge.since).total_seconds() > REPORT_AFTER
        ]
        if not self._finds_devices():
            found.append(Problem("no_discovery", mqtt.DOMAIN))
        found.extend(
            Problem("left_in_esphome", mac, name=old.title, url=ESPHOME_ENTRIES)
            for mac, old in self.usb.async_leftovers()
        )
        relays = self._relays()
        silent = set()
        for mac, device in self._devices.items():
            contact = self._contacts.get(mac)
            bridge = self._bridges.get(device.bridge)
            if not contact or not contact.last_seen or not contact.quiet:
                continue
            silence = (now - datetime.fromisoformat(contact.last_seen)).total_seconds()
            listening = (now - bridge.since).total_seconds() if bridge and bridge.online else 0
            after = self._quiet_after(device, relays)
            if silence > after + REPORT_AFTER and listening > REPORT_AFTER:
                silent.add(mac)
        for mac, device in self._devices.items():
            place = {"path": f"/device/{mac}", "name": self._title(mac, device.name)}
            if mac in silent and self._relay(device) not in silent:
                found.append(Problem("silent_relay" if mac in relays else "silent", mac, **place))
            if (contact := self._contacts.get(mac)) and contact.low_battery:
                found.append(Problem("low_battery", mac, **place))
        return found

    # What the page does

    def set_battery(
        self, mac: str, capacity: int, sleep_current: int, board: str | None = None
    ) -> None:
        """Remember what the page needs to estimate how long a battery lasts, in mAh and µA."""
        contact = self._contacts.setdefault(self._device(mac).mac, Contact())
        contact.battery = {"capacity": capacity, "sleep_current": sleep_current}
        if board:
            contact.battery["board"] = board
        self._save_later()
        self._changed()

    async def async_forget(self, mac: str) -> bool:
        """Make the bridge delete a device. Returns if it did so in time.

        The bridge deletes the key first and then the discovery message, so that message
        tells when it is done.
        """
        device = self._device(mac)
        self._online_bridge(device.bridge)
        done = self._forgetting.setdefault(mac, self._hass.loop.create_future())
        try:
            await self._async_press_forget(mac)
            async with asyncio.timeout(FORGET_TIMEOUT):
                await asyncio.shield(done)
        except TimeoutError:
            return False
        finally:
            self._forgetting.pop(mac, None)
        return True

    async def _async_press_forget(self, mac: str) -> None:
        topic = f"{DOMAIN}/{mac}/set/{LIBRARY_KEY_PREFIX}forget"
        await mqtt.async_publish(self._hass, topic, "PRESS", 1)

    async def async_decide(self, mac: str, request: Request, allowed: bool | None) -> None:
        """Answer what a device asked for."""
        self._need_mqtt()
        await self._approvals.async_decide(self._device(mac).mac, request, allowed)
        self._changed()

    async def async_remove_device(self, mac: str) -> None:
        """Clear the messages of a device that its bridge no longer knows."""
        device = self._device(mac)
        self._need_mqtt()
        prefix = f"{DOMAIN}/{mac}/state/"
        topics = [_text(c.get("state_topic")) for c in device.components.values()]
        await self._clear(
            DISCOVERY_TOPIC.format(f"{DOMAIN}_{mac}"),
            *(topic for topic in topics if topic.startswith(prefix)),
            *(
                f"{DOMAIN}/{mac}/{key}"
                for key in ("update", "watch", "owner", "reachable", "actions", "radio")
            ),
        )

    async def async_find_place(
        self,
        mac: str,
        tell: Callable[[dict[str, Any]], None],
        per_second: int = 2,
        way: str | None = None,
    ) -> CALLBACK_TYPE:
        """Tell how well the bridge hears a device, for each of its packets, until it is stopped.

        The bridge asks a device that is always on so many times per second, a key of PLACE_SPEEDS.
        One that sleeps sends a packet when it wakes. Only a bridge that says how often it asks
        can do it once, and only one that says "fastest" more than twice.

        The way is AUTOMATIC, DIRECT or a relay, and then only what comes that way counts. It
        changes nothing that the user has saved, and the bridge forgets it when nobody asks any
        more. Only a bridge that names a way in what it says can do that.
        """
        self._online_bridge_of(mac)
        if way and way not in {AUTOMATIC, DIRECT, *self._devices}:
            raise self._error("invalid_connection")
        ask = f"{DOMAIN}/{mac}/set/{LIBRARY_KEY_PREFIX}place"
        payload = " ".join(filter(None, (PLACE_SPEEDS[per_second], way)))

        @callback
        def on_message(msg: mqtt.ReceiveMessage) -> None:
            place = json_object(msg.payload)
            heard = place.get("diagnostics")
            tell(
                {
                    "heard": _signal(heard) if isinstance(heard, dict) else None,
                    "asked": integer(place.get("asked")) or 0,
                    "answers": integer(place.get("answers")) or 0,
                    "per_second": integer(place.get("per_second")),
                    "fastest": integer(place.get("fastest")),
                    "way": place.get("way"),
                    "can_try": "way" in place,
                }
            )

        async def go_on(_now: datetime) -> None:
            if mqtt.is_connected(self._hass):
                await mqtt.async_publish(self._hass, ask, payload, 1)

        unsubscribe = await mqtt.async_subscribe(self._hass, f"{DOMAIN}/{mac}/place", on_message)
        await mqtt.async_publish(self._hass, ask, payload, 1)
        stop_asking = async_track_time_interval(self._hass, go_on, PLACE_AGAIN)

        @callback
        def stop() -> None:
            stop_asking()
            unsubscribe()

        return stop

    @callback
    def async_keep_entities(self, mac: str) -> None:
        """Let a device replace the one that it was in ESPHome's integration.

        It takes over when its owner has removed the old one there. Only they change what ESPHome's
        integration has.
        """
        self._device(mac)
        if not self._plan_takeover(mac):
            raise self._error("nothing_before")
        # Also after a restart of Home Assistant
        self._contacts.setdefault(mac, Contact()).replaces_old = True
        self._save_later()
        self._changed()

    @callback
    def _plan_takeover(self, mac: str) -> bool:
        """Note what a device takes over. Nothing says that after the old one is gone."""
        device_id = self._registry_id(f"{DOMAIN}_{mac}")
        before = async_find_before(self._hass, mac, device_id)
        if before is None or before.entry is None or device_id is None:
            return False
        self._takes_over[before.entry.entry_id] = (mac, before, device_id)
        return True

    @callback
    def _plan_takeovers(self) -> None:
        """Do so again for each that waits, because its entities can change until then."""
        waiting = {mac for mac, _, _ in self._takes_over.values()}
        for mac, contact in self._contacts.items():
            if not contact.replaces_old or self._plan_takeover(mac) or mac in waiting:
                continue
            if not is_in_esphome(self._hass, mac):  # gone while nothing here looked
                contact.replaces_old = False
                self._save_later()

    @callback
    def _on_entry_change(self, change: ConfigEntryChange, entry: ConfigEntry) -> None:
        if change is not ConfigEntryChange.REMOVED:
            return
        if plan := self._takes_over.pop(entry.entry_id, None):
            self._entry.async_create_task(
                self._hass, self._async_take_over(*plan), "espnow2mqtt replace the old device"
            )

    async def _async_take_over(self, mac: str, before: Before, device_id: str) -> None:
        await async_keep_entities(self._hass, before, device_id)
        if contact := self._contacts.get(mac):
            contact.replaces_old = False
            self._save_later()
        self._changed()

    def _replaced(self, mac: str, by: str) -> tuple[Before, str]:
        """Return what one device can take over from another, and its ID in the registry."""
        old_id, new_id = (self._registry_id(f"{DOMAIN}_{self._device(m).mac}") for m in (mac, by))
        if mac == by or not old_id or not new_id:
            raise self._error("not_replaceable")
        return async_find_replaced(self._hass, old_id, new_id), new_id

    @callback
    def replacement(self, mac: str, by: str) -> dict[str, Any]:
        """Return what is kept if another device takes the place of this one."""
        return self._replaced(mac, by)[0].snapshot(self._hass)

    async def async_replace_device(self, mac: str, by: str) -> None:
        """Forget a device, and give another one its entity IDs, settings and links."""
        before, device_id = self._replaced(mac, by)
        if (old := self._contacts.get(mac)) and old.battery:
            self._contacts.setdefault(by, Contact()).battery = old.battery
        bridge = self._bridges.get(self._device(mac).bridge)
        connections = dict(bridge.connections) if bridge else {}
        if not await self.async_forget(mac):
            await self.async_remove_device(mac)  # its bridge doesn't know it any more
        await async_keep_entities(self._hass, before, device_id)
        await self.direct.async_move(mac, by)
        await self._async_move_connection(connections, mac, by)

    async def async_move_device(self, mac: str, to: str) -> None:
        """Let the bridge of a device give it to another one, without a new pairing.

        The other bridge announces the device when it has it, so that message tells when it is
        done. The one that has it says why it can't.
        """
        device = self._device(mac)
        old, new = self._online_bridge(device.bridge), self._online_bridge(to)
        if old is new:
            return
        for bridge in (old, new):
            if not bridge.health.get("moves"):
                raise self._error("move_unsupported", name=self._bridge_title(bridge.name))
        if mac in self._moving:
            raise self._error("move_running")
        done: asyncio.Future[str] = self._hass.loop.create_future()
        self._moving[mac] = to, done
        try:
            topic = f"{DOMAIN}/{mac}/set/{LIBRARY_KEY_PREFIX}move"
            await mqtt.async_publish(self._hass, topic, to, 1)
            async with asyncio.timeout(MOVE_TIMEOUT):
                result = await done
        except TimeoutError:
            raise self._error("move_unconfirmed") from None
        finally:
            del self._moving[mac]
        if result != "moved":
            raise self._error(
                MOVE_ERRORS.get(result, "move_failed"),
                name=self._bridge_title(to),
                reason=result,
            )
        # The old bridge has no use any more for what the user chose there
        await self._async_publish_connections(old, old.connections)

    def _bridge_title(self, name: str) -> str:
        mac, title = self._bridge_ids.get(name, ("", ""))
        return self._title(f"bridge_{mac}", title or name)

    @callback
    def _on_other_bridge(self, mac: str, old: str) -> None:
        """Note that a device has another bridge than before."""
        new, mark = self._devices[mac].bridge, self._approvals.key_mark(mac)
        if contact := self._contacts.get(mac):
            contact.forget_signal()
        to, done = self._moving.get(mac, ("", None))
        before = self._moved.pop(mac, None)
        if done and to == new:
            self._moved[mac] = old, mark
            self._log("moved", device=mac, bridge=new)
            if not done.done():
                done.set_result("moved")
        elif before == (new, mark):  # with another key, somebody paired it
            self._log("moved_back", device=mac, bridge=new)
        self._hass.async_create_task(self.direct.async_follow(mac))

    def _on_move_result(self, text: str) -> None:
        mac, _, rest = text.partition(" ")
        to, _, result = rest.partition(" ")
        wanted, done = self._moving.get(mac, ("", None))
        # When it has moved, the message of its new bridge says so
        if done and to == wanted and result != "moved" and not done.done():
            done.set_result(result)

    async def async_set_connection(self, mac: str, way: str | None) -> None:
        """Choose how a device reaches its bridge. None lets it choose by itself."""
        device = self._device(mac)
        bridge = self._online_bridge(device.bridge)
        if way and not bridge.health.get("connections"):
            raise self._error("connections_unsupported")
        if way not in (None, DIRECT):
            relay = self._device(way)
            if relay.bridge != device.bridge or relay is device:
                raise self._error("invalid_connection")
        await self._async_publish_connections(bridge, {**bridge.connections, mac: way})

    async def _async_publish_connections(
        self, bridge: Bridge, connections: Mapping[str, str | None]
    ) -> None:
        # Without those that were forgotten or have another bridge now
        own = {d.mac for d in self._devices.values() if d.bridge == bridge.name}
        kept = {m: way for m, way in connections.items() if m in own and way in {DIRECT, *own}}
        if kept == bridge.connections:
            return
        for mac in {*kept, *bridge.connections}:
            if kept.get(mac) != bridge.connections.get(mac) and mac in self._contacts:
                self._contacts[mac].choice_failed = False
        # At once, because the next change can come before the broker returns this one
        before = bridge.connections
        bridge.connections = kept
        self._changed()
        topic = f"{DOMAIN}/{bridge.name}/connections"
        try:
            await mqtt.async_publish(self._hass, topic, connections_text(kept), 1, retain=True)
        except HomeAssistantError:
            # The bridge still has its old list, unless somebody changed it meanwhile
            if bridge.connections is kept:
                bridge.connections = before
                self._changed()
            raise

    async def _async_move_connection(self, before: dict[str, str], mac: str, by: str) -> None:
        """Give a device what the one before it had, also as a relay."""
        moved = {
            by if device == mac else device: by if way == mac else way
            for device, way in before.items()
            if {device, way} != {mac, by}
        }
        bridge = self._bridge(self._device(by).bridge)
        await self._async_publish_connections(bridge, {**bridge.connections, **moved})

    async def async_remove_bridge(self, name: str) -> None:
        """Clear the messages of a bridge that is gone or has another name now."""
        if name not in self._bridges:
            raise self._error("unknown_bridge", name=name)
        self._need_mqtt()
        if self._bridges[name].online:
            raise self._error("bridge_online")
        mac, _ = self._bridge_ids.get(name, (None, None))
        await self.direct.async_forget_bridge(name)
        await self._clear(*_bridge_topics(name))
        if mac:
            await self._clear(DISCOVERY_TOPIC.format(f"{DOMAIN}_bridge_{mac}"))

    async def _clear(self, *topics: str) -> None:
        for topic in topics:
            await mqtt.async_publish(self._hass, topic, "", 1, retain=True)

    def _device(self, mac: str) -> Device:
        if mac not in self._devices:
            raise self._error("unknown_device", mac=mac)
        return self._devices[mac]

    def _online_device(self, mac: str) -> Device:
        device = self._device(mac)
        self._online_bridge(device.bridge)
        return device

    def _online_bridge(self, name: str) -> Bridge:
        self._need_mqtt()
        bridge = self._bridges.get(name)
        if bridge is None:
            raise self._error("unknown_bridge", name=name)
        if not bridge.online:
            raise self._error("bridge_offline")
        return bridge

    def _online_bridge_of(self, mac: str) -> Bridge:
        return self._online_bridge(self._device(mac).bridge)

    def _need_mqtt(self) -> None:
        need_mqtt(self._hass)

    _error = staticmethod(error)

    # What arrives

    @callback
    def _on_connection(self, connected: bool) -> None:
        if connected:
            if self._broker_gone:
                self._broker_gone = False
                self._log("broker_back")
            self._approvals.async_share_again()
            for bridge in self._bridges.values():
                bridge.since = dt_util.utcnow()
                if text := connections_text(bridge.connections):
                    # The broker may have lost them, and then the bridge takes them as removed
                    topic = f"{DOMAIN}/{bridge.name}/connections"
                    publish = mqtt.async_publish(self._hass, topic, text, 1, retain=True)
                    self._hass.async_create_task(publish)
        elif not self._broker_gone and not self._hass.is_stopping:
            self._broker_gone = True
            self._forget_offline(dt_util.utcnow() - BROKER_STOPS)
            self._log("broker_gone")
        self._changed()

    def _forget_offline(self, since: datetime) -> None:
        """Remove what the broker said about the bridges when it stopped. They are fine."""
        for bridge in self._bridges.values():
            if bridge.online or not bridge.offline_since or bridge.offline_since < since:
                continue
            self._cut_off.add(bridge.name)
            bridge.offline_since = None  # it counts from when the broker is back
            for entry in reversed(self._activity):
                if entry["type"] == "offline" and entry["bridge"] == bridge.name:
                    self._activity.remove(entry)
                    break

    @callback
    def _on_registry(self, event: Event[Any]) -> None:
        self.automations.async_forget()
        if self._devices or self._bridges:
            self._changed()

    @callback
    def _on_deleted(self, event: Event[Any]) -> None:
        """Let the bridge forget a device that a person deleted, or it would announce it again."""
        # Without MQTT all of them go, and nobody has deleted a device
        if not self._hass.config_entries.async_loaded_entries(mqtt.DOMAIN):
            return
        for domain, identifier in event.data["device"]["identifiers"]:
            if domain == mqtt.DOMAIN and (found := DEVICE_ID.fullmatch(identifier)):
                # MQTT can be the first to read that the bridge has forgotten it
                self._hass.loop.call_soon(self._forget_deleted, found[1])

    @callback
    def _forget_deleted(self, mac: str) -> None:
        device = self._devices.get(mac)
        if device and self._bridge(device.bridge).online:
            self._hass.async_create_task(self._async_press_forget(mac))

    @callback
    def _on_discovery(self, msg: mqtt.ReceiveMessage) -> None:
        identifier = msg.topic.split("/")[2]
        if found := BRIDGE_ID.fullmatch(identifier):
            self._on_bridge_discovery(found[1], json_object(msg.payload))
        elif found := DEVICE_ID.fullmatch(identifier):
            self._on_device_discovery(found[1], json_object(msg.payload))

    def _on_bridge_discovery(self, mac: str, config: dict[str, Any]) -> None:
        before = [n for n, (known, _) in self._bridge_ids.items() if known == mac]
        for name in before:
            del self._bridge_ids[name]
        info = config.get("device")
        if name := _bridge_name(config):
            for old in before:
                if old != name:
                    self._forget_name(old)
            title = _text(info.get("name")) if isinstance(info, dict) else ""
            self._bridge_ids[name] = (mac, title)
            if not before:
                self.backup_key.async_send()
        self._changed()

    def _forget_name(self, name: str) -> None:
        """Clear what a bridge said under the name that it had before."""
        bridge = self._bridges.get(name)
        if bridge and not bridge.online and all(d.bridge != name for d in self._devices.values()):
            self._hass.async_create_task(self._clear(*_bridge_topics(name)))

    def _on_device_discovery(self, mac: str, config: dict[str, Any]) -> None:
        info = config.get("device")
        components = config.get("components")
        if not isinstance(info, dict) or not isinstance(components, dict):
            self.radios.async_forget(mac)
            self._drop_device(mac)
            return
        # A component with only a platform is one that the bridge removes. It sends all of those
        # first, and then what the device has
        stay = {key: c for key, c in components.items() if isinstance(c, dict) and "unique_id" in c}
        if components and not stay:
            return
        sw_version, library = _versions(_text(info.get("sw_version")))
        self.radios.async_welcome(mac)
        before = self._devices.get(mac)
        self._devices[mac] = Device(
            mac=mac,
            bridge=_bridge_name(config) or "bridge",
            name=_text(info.get("name")) or mac,
            model=_text(info.get("model")),
            sw_version=sw_version,
            library=library,
            components=stay,
        )
        if before and before.bridge != self._devices[mac].bridge:
            self._on_other_bridge(mac, before.bridge)
        # New firmware can leave the battery out, and then nothing says that it is good again
        if not any(c.get("device_class") == "battery" for c in stay.values()):
            if contact := self._contacts.get(mac):
                contact.low_battery = False
        self._changed()

    def _drop_device(self, mac: str) -> None:
        if mac not in self._devices:
            return
        self._log("forgotten", device=mac)
        # A device has no name yet when it pairs, and nobody can look it up after this
        for entry in (*self._activity, *self._doings, *self._changes, *self._lines):
            if entry["mac"] == mac:
                entry["name"] = self._devices[mac].name
        del self._devices[mac]
        self._moved.pop(mac, None)
        self._live.pop(mac, None)
        self._contacts.pop(mac, None)
        self._check_restores()
        self._updates.pop(mac, None)
        self.installs.async_forget(mac)
        self._settings.pop(mac, None)
        self._hass.async_create_task(self._approvals.async_forget(mac))
        self._save_later()
        if done := self._forgetting.get(mac):
            if not done.done():
                done.set_result(None)
        self._changed()

    @callback
    def _on_message(self, msg: mqtt.ReceiveMessage) -> None:
        _, name, *rest = msg.topic.split("/")
        if not rest:
            return
        if MAC.fullmatch(name):
            self._on_device_message(name, rest, msg)
        elif len(rest) == 1 and name != "firmware":
            self._on_bridge_message(name, rest[0], msg)

    def _on_bridge_message(self, name: str, key: str, msg: mqtt.ReceiveMessage) -> None:
        if key == "availability":
            if not msg.payload:
                self._bridges.pop(name, None)
            else:
                self._on_availability(self._bridge(name), msg)
        elif key == "state" and msg.payload:
            self._on_bridge_state(self._bridge(name), msg)
        elif key == "health" and msg.payload:
            health = json_object(msg.payload)
            self._bridge(name).health = {
                f: health[f] for f in HEALTH_FIELDS if isinstance(health.get(f), int | str)
            }
            if not msg.retain:
                self._heard[name] = self._hass.loop.time()
                self._send_time(name)
        elif key == "links":
            # An empty message is a deleted one, also of a bridge that is gone
            if self.direct.is_older_list(name, msg):
                return
            if msg.payload or name in self._bridges:
                self.direct.on_links(self._bridge(name), parse_links(str(msg.payload)))
        elif key == "connections":
            if msg.payload or name in self._bridges:
                self._bridge(name).connections = parse_connections(str(msg.payload))
        elif key == "link_result":
            # A retained one says nothing about now, and the bridge sends none
            found = parse_result(str(msg.payload))
            if msg.retain or found is None or name not in self._bridges:
                return
            self.direct.on_result(self._bridges[name], *found)
        elif key == "move_result" and not msg.retain:
            self._on_move_result(str(msg.payload))
        else:
            return
        self._changed()

    def _send_time(self, name: str) -> None:
        """Set the bridge's clock, for devices that show the time or start something at one."""
        now = round(dt_util.utcnow().timestamp())
        text = str(now)
        # An older one takes only the time in UTC
        version = self._bridge(name).health.get("links_version")
        if isinstance(version, int) and version >= ONLY_IF_VERSION:
            text += f" {local_time(now, dt_util.get_default_time_zone())}"
        self._hass.async_create_task(
            mqtt.async_publish(self._hass, f"{DOMAIN}/{name}/set/time", text)
        )

    def _bridge(self, name: str) -> Bridge:
        if name not in self._bridges:
            self._bridges[name] = Bridge(name, restore=self._restores.get(name))
        return self._bridges[name]

    def _on_availability(self, bridge: Bridge, msg: mqtt.ReceiveMessage) -> None:
        online = msg.payload == "online"
        if online and bridge.name in self._cut_off:
            self._cut_off.discard(bridge.name)
        elif online != bridge.online and not msg.retain:
            self._log("online" if online else "offline", bridge=bridge.name)
        if online != bridge.online:
            bridge.since = dt_util.utcnow()
        if online:
            bridge.offline_since = None
        elif not msg.retain:
            bridge.offline_since = dt_util.utcnow()
        elif bridge.offline_since is None:
            bridge.offline_since = self._offline.get(bridge.name)
        self._offline.pop(bridge.name, None)
        if online and not bridge.online:
            self.backup_key.async_send()
        bridge.online = online
        if not online and bridge.pairing.status == "open":
            # The bridge doesn't pair after a restart
            bridge.pairing = Pairing("cancelled")

    def _on_bridge_state(self, bridge: Bridge, msg: mqtt.ReceiveMessage) -> None:
        state = json_object(msg.payload)
        bridge.has_code = bool(state.get("pairing_code"))
        bridge.backup = _text(state.get("backup"))
        backup_before, bridge.backup_state = bridge.backup_state, _text(state.get("backup_state"))
        bridge.led_pin = integer(state.get("led_pin"))
        bridge.led_inverted = state.get("led_inverted") is True
        bridge.led_color = state.get("led_color") is True
        bridge.antenna_low = _integers(state.get("antenna_low"))
        bridge.antenna_high = _integers(state.get("antenna_high"))
        before = bridge.pairing
        device = _text(state.get("pairing_device")) or None
        error = _text(state.get("pairing_error")) or None
        result = _text(state.get("pairing_result"))
        # A bridge without devices gets some from a pairing or from the backup
        if (backup_before, bridge.backup_state) == ("none", "on") and result != "paired":
            self._on_restore(bridge)

        if state.get("permit_join") == "ON":
            if before.status != "open":
                # Nobody knows when a pairing started that was open before Home Assistant was
                ends_at = None if msg.retain else self._hass.loop.time() + PERMIT_JOIN_SECONDS
                bridge.pairing = Pairing("open", ends_at=ends_at)
            elif result == "refused":
                # The bridge has the code now, and the device asks again
                solved = error == "NeedsCode" and bridge.has_code
                before.device, before.message = device, None if solved else error
            return

        # What a bridge that was here first has to say is history
        if before.status == "idle" and msg.retain:
            return
        if result == "paired" and before.status == "paired" and before.device == device:
            # Its description came after its key, and the bridge may have refused that
            before.message = error
            return
        if before.status == "open" or (result == "paired" and before.status != "idle"):
            status = result if result in ("paired", "refused", "timeout") else "cancelled"
            bridge.pairing = Pairing(status, device, error)
            if status in ("paired", "refused"):
                self._log(status, device=device, bridge=bridge.name, message=error)

    def _on_restore(self, bridge: Bridge) -> None:
        bridge.restore = Restore(dt_util.utcnow())
        if self._missing(bridge):
            self._log("restored", bridge=bridge.name)
        else:
            bridge.restore = None

    def _missing(self, bridge: Bridge) -> list[str]:
        """Return the devices that the bridge has from the backup and hasn't heard since."""
        if not bridge.restore or bridge.restore.done_at:
            return []
        seen = {mac: contact.last_seen for mac, contact in self._contacts.items()}
        return [
            device.mac
            for device in self._devices.values()
            if device.bridge == bridge.name
            and not (
                (last := seen.get(device.mac)) and datetime.fromisoformat(last) >= bridge.restore.at
            )
        ]

    def _check_restores(self) -> None:
        for bridge in self._bridges.values():
            restore = bridge.restore
            if restore and not restore.done_at and not self._missing(bridge):
                restore.done_at = dt_util.utcnow()
                self._log("all_back", bridge=bridge.name)

    def _on_device_message(self, mac: str, rest: list[str], msg: mqtt.ReceiveMessage) -> None:
        if rest == ["watch"]:
            # It can come before the discovery message, because both are retained
            self._approvals.async_watch(mac, str(msg.payload))
            self._changed()
            return
        if rest == ["owner"]:
            self._approvals.async_owner(mac, str(msg.payload))
            self._changed()
            return
        if rest == ["update"]:
            self._on_update(mac, json_object(msg.payload), msg.retain)
            return
        if msg.retain and rest[0] == "state" and len(rest) == 2:
            # What changes is told by comparing with this. The description can come later
            self._settings.setdefault(mac, {})[rest[1]] = str(msg.payload)
        # A retained value says nothing about when the device sent it, and an empty one is a
        # deleted one
        if msg.retain or not msg.payload or mac not in self._devices:
            return
        if len(rest) == 2:
            component = self._devices[mac].components.get(rest[1], {})
            if component.get("platform") == "device_tracker":
                # The bridge says that, also when it hasn't heard the device for long
                self._on_setting(mac, rest[1], component, str(msg.payload))
                self._changed()
                return
        contact = self._on_heard(mac)
        self._check_restores()
        match rest:
            case ["diagnostics"]:
                self._on_diagnostics(mac, contact, json_object(msg.payload))
            case ["download"]:
                self._on_download_report(mac, msg)
            case ["state", key]:
                component = self._devices[mac].components.get(key, {})
                if component.get("device_class") == "battery":
                    is_binary = component.get("platform") == "binary_sensor"
                    self._on_battery(mac, contact, str(msg.payload), is_binary=is_binary)
                self._on_setting(mac, key, component, str(msg.payload))
            case ["event", key]:
                self._on_event(mac, key, msg)
            case ["call"]:
                self._hass.async_create_task(self._async_call(mac, json_object(msg.payload)))
            case ["log"]:
                line = json_object(msg.payload)
                self._on_line(mac, _text(line.get("level")), _text(line.get("text")))
        self._save_later()
        self._changed()

    def _on_heard(self, mac: str) -> Contact:
        """Note that a device said something now, and return what is known of its contact."""
        contact = self._contacts.setdefault(mac, Contact())
        now = dt_util.utcnow()
        if contact.last_seen:
            silence = round((now - datetime.fromisoformat(contact.last_seen)).total_seconds())
            if silence >= MIN_GAP:
                contact.add_gap(silence)
            if contact.quiet:
                self._log("back", device=mac, seconds=silence)
        contact.quiet = False
        contact.last_seen = now.isoformat()
        return contact

    def _on_diagnostics(self, mac: str, contact: Contact, diagnostics: dict[str, Any]) -> None:
        for name, value in _signal(diagnostics).items():
            setattr(contact, name, value)
        contact.loss = integer(diagnostics.get("loss"))
        if contact.loss is None or contact.loss < HIGH_LOSS:
            contact.lossy_since = None
        elif contact.lossy_since is None:
            contact.lossy_since = contact.last_seen
        self._on_relay(mac, contact, diagnostics)
        contact.long_range = diagnostics.get("long_range") is True
        contact.choice_failed = diagnostics.get("choice_failed") is True
        contact.problem = _text(diagnostics.get("problem"))
        contact.awake = diagnostics.get("awake") is True
        # A bridge that has just started doesn't know them until the device says them again
        if contact.awake or "awake_ms" in diagnostics:
            contact.awake_ms = integer(diagnostics.get("awake_ms"))
        if contact.awake or "wakes_every_s" in diagnostics:
            contact.wakes_every = integer(diagnostics.get("wakes_every_s"))
        wakes, all_awake_ms = map(integer, map(diagnostics.get, ("wakes", "wakes_awake_ms")))
        news = True
        if contact.awake:
            contact.totals = []
            contact.awake_times = []
        elif wakes is not None and all_awake_ms is not None:
            news = contact.add_total(int(dt_util.utcnow().timestamp()), wakes, all_awake_ms)
        if news and not contact.awake and (awake_ms := integer(diagnostics.get("awake_ms"))):
            contact.add_wake(awake_ms)
        # Only in the message right after the start
        if (start := _text(diagnostics.get("start"))) in STARTS:
            self._on_start(mac, start)

    def _on_relay(self, mac: str, contact: Contact, diagnostics: dict[str, Any]) -> None:
        """Remember that a device is a relay, because a bridge that restarts forgets it.

        A switch of the device can turn that off, and the device restarts then. One from
        RELAY_SAYS_SINCE on says it together with the start, so without that it is none any more.
        """
        if diagnostics.get("is_relay") is True:
            contact.is_relay = True
        elif "start" in diagnostics and (device := self._devices.get(mac)):
            if numbers(device.library) >= RELAY_SAYS_SINCE:
                contact.is_relay = False

    def _on_download_report(self, mac: str, msg: mqtt.ReceiveMessage) -> None:
        """Take what a device says about the firmware that it has just fetched."""
        if download := self._downloads.get(mac):
            report = json_object(msg.payload)
            download.report = {
                "storing": round((integer(report.get("storing_ms")) or 0) / 1000),
                "waiting": round((integer(report.get("waiting_ms")) or 0) / 1000),
                "lost": integer(report.get("lost")) or 0,
            }
            for key in DELIVERY:
                if (number := integer(report.get(key))) is not None:
                    download.report[key] = number

    def _on_event(self, mac: str, key: str, msg: mqtt.ReceiveMessage) -> None:
        component = self._devices[mac].components.get(key, {})
        detail = _text(component.get("name")) or key
        if component.get("platform") == "tag":
            # Without its id, which can be a key
            self._log("tag", device=mac, detail=detail)
        elif component.get("platform") == "event":  # an infrared receiver hears too much
            event_type = _text(json_object(msg.payload).get("event_type"))
            self._log("event", device=mac, detail=detail, message=event_type)

    def _on_setting(self, mac: str, key: str, component: dict[str, Any], payload: str) -> None:
        state = _setting(component, payload)
        if state is None:
            return
        settings = self._settings.setdefault(mac, {})
        before = _setting(component, settings.get(key, ""))
        settings[key] = payload
        # Without a state before, nobody knows if it changed
        if not before or state == before:
            return
        if state == "off" and component.get("device_class") in MOMENTS:
            return
        more: dict[str, Any] = {}
        lines = [e for e in self._changes if e["mac"] == mac and e["key"] == key]
        if len(lines) >= CHANGE_LINES:
            first = datetime.fromisoformat(lines[-CHANGE_LINES]["time"])
            if dt_util.utcnow() - first < CHANGE_WHILE:
                last = lines[-1]
                self._changes.remove(last)
                more = {"times": last.get("times", 1) + 1, "since": last.get("since", last["time"])}
        self._log(
            "control" if component["platform"] in CONTROLS else "sensor",
            device=mac,
            key=key,
            detail=_text(component.get("name")) or key,
            message=state,
            **more,
        )

    def _on_line(self, mac: str, level: str, text: str) -> None:
        if level not in LIVE_LEVELS or not text:
            return
        if self._settings.get(mac, {}).get(LIVE_KEY) == "ON":
            line = {"time": dt_util.utcnow().isoformat(), "level": level, "text": text}
            self._live.setdefault(mac, deque(maxlen=LIVE_LINES)).append(line)
            self._changed()
        # Devices with a version before 0.39.0 send these
        if level not in LEVELS or NOISE.fullmatch(text):
            return
        # A device says a line that stays true once an hour, so its line counts on
        more: dict[str, Any] = {}
        for last in reversed(self._lines):
            if (last["mac"], last["level"], last["message"]) != (mac, level, text):
                continue
            if dt_util.utcnow() - datetime.fromisoformat(last["time"]) < LINE_WHILE:
                self._lines.remove(last)
                more = {"times": last.get("times", 1) + 1, "since": last.get("since", last["time"])}
            break
        self._log("logged", device=mac, level=level, message=text, **more)

    def _on_start(self, mac: str, reason: str) -> None:
        # A device that crashes at every start would soon push everything else out
        more: dict[str, Any] = {}
        last = next((e for e in reversed(self._activity) if e["mac"] == mac), None)
        if last and last["type"] == "started" and last["message"] == reason:
            if dt_util.utcnow() - datetime.fromisoformat(last["time"]) < CHANGE_WHILE:
                self._activity.remove(last)
                more = {"times": last.get("times", 1) + 1, "since": last.get("since", last["time"])}
        self._log("started", device=mac, message=reason, **more)

    def _on_battery(self, mac: str, contact: Contact, payload: str, *, is_binary: bool) -> None:
        if is_binary:  # only says if it is low
            if payload == "ON" and not contact.low_battery:
                contact.low_battery = True
                self._log("low_battery", device=mac)
            elif payload == "OFF":
                contact.low_battery = False
            return
        try:
            level = float(payload)
        except ValueError:
            return
        if not math.isfinite(level):
            return
        if level < LOW_BATTERY and not contact.low_battery:
            contact.low_battery = True
            self._log("low_battery", device=mac, message=f"{level:.0f}")
        elif level >= GOOD_BATTERY:
            contact.low_battery = False

    def _on_update(self, mac: str, status: dict[str, Any], retained: bool) -> None:
        # Also from the bridge alone, so it doesn't count as a sign of the device
        installed = _text(status.get("installed_version"))
        if installed:
            before = self._updates.get(mac)
            self._updates[mac] = update = Update(
                installed=installed,
                latest=_text(status.get("latest_version")) or installed,
                in_progress=status.get("in_progress") is True,
                percent=integer(status.get("update_percentage")),
                # Behind the warning that an ESP8266 has
                problem=_text(status.get("release_summary")).rpartition("</ha-alert>")[2],
                product=_text(status.get("title")),
            )
            self.installs.async_on_update(mac)
            # Without its description, it has no name yet, and the page doesn't show it
            if before and not retained and mac in self._devices:
                self._time_download(mac, before, update)
                if before.installed != installed:
                    download = self._downloads.pop(mac, None)
                    seconds = download.seconds if download else None
                    report = (download and download.report) or {}
                    self._log("updated", device=mac, detail=installed, seconds=seconds, **report)
                elif update.problem and before.in_progress and not update.in_progress:
                    self._log(
                        "update_failed", device=mac, detail=update.latest, message=update.problem
                    )
        else:
            self._updates.pop(mac, None)
            self._downloads.pop(mac, None)
        self._changed()

    def _time_download(self, mac: str, before: Update, update: Update) -> None:
        if update.percent == before.percent:
            return
        # It is 0 again if the device starts from the beginning, such as after a deep sleep
        if update.percent == 0:
            self._downloads[mac] = Download(dt_util.utcnow())
        elif update.percent == 100 and (download := self._downloads.get(mac)):
            download.seconds = round((dt_util.utcnow() - download.started).total_seconds())

    async def _async_call(self, mac: str, call: dict[str, Any]) -> None:
        result = await self._approvals.async_call(mac, call)
        self._log(
            "call",
            device=mac,
            detail=_text(call.get("action")),
            message=_text(call.get("entity_id")),
            result=result,
        )
        self._changed()

    # What survives a restart

    def _saved(self) -> dict[str, dict[str, Any]]:
        self._save_waits = False
        return {mac: vars(contact) for mac, contact in self._contacts.items()}

    def _save_later(self) -> None:
        # Another call would put the save off again, and a chatty device would do so for ever
        if not self._save_waits:
            self._save_waits = True
            self._store.async_delay_save(self._saved, SAVE_DELAY)
            self._activity_store.async_delay_save(self._all_activity, SAVE_DELAY)


@callback
def _is_deletion(data: Mapping[str, Any]) -> bool:
    return data["action"] == "remove"


def _bridge_topics(name: str) -> list[str]:
    keys = ("state", "health", "links", "connections", "availability")
    return [f"{DOMAIN}/{name}/{key}" for key in keys]


def _bridge_name(config: dict[str, Any]) -> str | None:
    """Return which bridge a discovery message is from, by the availability topic in it."""
    components = config.get("components")
    inside = components.values() if isinstance(components, dict) else ()
    for part in (config, *(c for c in inside if isinstance(c, dict))):
        listed = part.get("availability")
        for entry in (
            part.get("availability_topic"),
            *(listed if isinstance(listed, list) else ()),
        ):
            topic = _text(entry.get("topic") if isinstance(entry, dict) else entry).split("/")
            if len(topic) == 3 and topic[0] == DOMAIN and topic[2] == "availability":
                return topic[1]
    return None
