"""What the bridges and their devices say on MQTT.

A bridge talks on espnow2mqtt/<name>/..., a device on espnow2mqtt/<mac>/.... Both also have a
retained discovery message for Home Assistant's MQTT integration, which says what they are.
"""

import asyncio
from collections import defaultdict, deque
from collections.abc import Callable, Mapping
from dataclasses import dataclass, field, fields, replace
from datetime import datetime, timedelta
import logging
import math
import re
from typing import TYPE_CHECKING, Any

from homeassistant.components import mqtt
from homeassistant.components.update import ATTR_INSTALLED_VERSION, ATTR_LATEST_VERSION
from homeassistant.config_entries import ConfigEntry
from homeassistant.const import CONF_DISCOVERY
from homeassistant.core import CALLBACK_TYPE, Event, HomeAssistant, callback
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers import device_registry as dr
from homeassistant.helpers import entity_registry as er
from homeassistant.helpers.dispatcher import async_dispatcher_send
from homeassistant.helpers.entity_component import async_update_entity
from homeassistant.helpers.event import async_track_time_interval
from homeassistant.helpers.storage import Store
from homeassistant.loader import async_get_loaded_integration
from homeassistant.util import dt as dt_util
from homeassistant.util.json import json_loads_object

from .approvals import Approvals, Request
from .backup import BackupKey
from .channels import Experience, experience, suggest
from .const import (
    CONF_REPORT_PROBLEMS,
    DEVICE_VERSION,
    DISCOVERY_TOPIC,
    DOMAIN,
    PERMIT_JOIN_SECONDS,
    SIGNAL_CHANGED,
    WATCHERS,
)
from .esphome_builder import Build, ESPHomeBuilder
from .esphome_changes import ESPHomeChanges
from .firmware import FirmwareError, Updates, chip, versions
from .handover import (
    ACTION as LOGIN_ACTION,
    HandoverError,
    async_call_bridge,
    async_give_login,
    bridge_with_action,
    broker_for_bridge,
    is_in_esphome,
    update_of_bridge,
)
from .leftovers import TOPIC as LEFTOVERS_TOPIC, Leftovers
from .links import (
    RAN,
    RESULTS_VERSION,
    Link,
    can_do,
    can_start,
    commands_for,
    event_types,
    link_line,
    links_text,
    needs_version,
    parse_links,
    parse_result,
    trigger_kind,
    values_for,
)
from .moved_device import Before, async_find_before, async_find_replaced, async_keep_entities
from .pictures import Pictures
from .problems import Problem, Problems
from .updates import FirmwareUpdates
from .usb_bridge import UsbBridge
from .usb_bridges import UsbBridges, async_ask
from .usb_switch import ACTION as CABLE_ACTION
from .usb_update import Release, async_install, async_newest_version, usb_update_entity

if TYPE_CHECKING:
    from .update import BridgeUpdate

MAC = re.compile(r"[0-9a-f]{12}")
DEVICE_ID = re.compile(rf"{DOMAIN}_({MAC.pattern})")
BRIDGE_ID = re.compile(rf"{DOMAIN}_bridge_({MAC.pattern})")

# How a device says its own version and that of the library in it
VERSIONS = re.compile(r"(?:(?P<own>.*) \()?espnow2mqtt (?P<library>[^ ()]+)\)?")

# The library adds these to every device, and the page shows them in its own way
LIBRARY_KEY_PREFIX = "e2m_"

ANTENNA_ACTION = "set_antenna"
CHANNEL_ACTION = "set_channel"
SCAN_ACTION = "scan_channels"
LED_ACTION = "set_led"
COLOR_LED_ACTION = "set_color_led"
NAME_ACTION = "set_name"

_LOGGER = logging.getLogger(__name__)

# How the bridge says which build a device has
BUILD = re.compile(r"(?:.* \()?build (\d+)\)?", re.DOTALL)
CHIP = re.compile(r"ESP32(-[A-Z]\d+)?|ESP8266")

FORGET_TIMEOUT = 10  # seconds
# How long the bridge has to stay reachable with another antenna. It tries one for 60 seconds.
ANTENNA_TEST = 10
OFFER_TIMEOUT = 10  # seconds
LOOK_TIMEOUT = 30  # seconds, for a bridge that looks on the website
LOOK_POLL = 0.25  # seconds
START_TIMEOUT = 5  # seconds
NOTIFY_DELAY = 0.1  # seconds, because one report is several messages
SAVE_DELAY = 5 * 60  # seconds
MAX_ACTIVITY = 100
MAX_PAUSED_LINKS = 64  # of a bridge, before those of forgotten devices go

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
KEPT_GAPS = 10
GAPS_ALIKE = 5  # of those, so that a door that opens in between doesn't matter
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
LOSSY_AFTER = 1800  # seconds. Somebody can be moving the device, or the Wi-Fi is busy for a while

TRY_TIMEOUT = 5  # seconds for a bridge to say what a link did

LOW_BATTERY = 15  # percent, also in the page
GOOD_BATTERY = 20  # it has to rise to this before it counts as low again

# Not all of espnow2mqtt/#, because new firmware for devices is there, too, and it is not text
TOPICS = (
    *("availability", "state", "health", "links", "link_result"),
    *("state/+", "event/+", "diagnostics", "call", "watch", "update", "download", "owner"),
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
    "temperature",
    "low_power",
)


@dataclass
class Contact:
    """The last time that a device was heard. Home Assistant remembers it over a restart."""

    last_seen: str | None = None
    rssi: int | None = None
    loss: int | None = None
    route: str | None = None  # the name of a relay, or Bridge
    relay: str | None = None  # its MAC address, if the bridge says it
    relays: int | None = None  # how many its packet passed, if the bridge says it
    first_relay: str | None = None  # the MAC address of the other one, if there are two
    relay_rssi: int | None = None  # how well the relay, or the first of two, hears it
    awake: bool = False  # it never sleeps
    awake_ms: int | None = None  # one that sleeps, for each time that it wakes
    wakes_every: int | None = None  # seconds
    quiet: bool = False  # it should have reported since
    gaps: list[int] = field(default_factory=list)  # seconds between its last reports
    low_battery: bool = False
    lossy_since: str | None = None  # every report since then came with a high packet loss


    @property
    def is_lossy(self) -> bool:
        """Return if the packet loss has been high for long, and not just in a bad moment."""
        if not self.lossy_since or not self.last_seen:
            return False
        lasted = datetime.fromisoformat(self.last_seen) - datetime.fromisoformat(self.lossy_since)
        return lasted.total_seconds() >= LOSSY_AFTER

    @property
    def interval(self) -> int | None:
        """The seconds between its reports, if it has a timer for them."""
        for gap in sorted(self.gaps, reverse=True):
            if sum(abs(other - gap) <= gap / 10 for other in self.gaps) >= GAPS_ALIKE:
                return gap
        return None


@dataclass
class Device:
    """A paired device, as its discovery message describes it."""

    mac: str
    bridge: str
    name: str
    model: str
    sw_version: str  # of its own firmware
    library: str  # the version of espnow2mqtt in it, or empty if it is too old to say it
    components: dict[str, dict[str, Any]]

    @property
    def expire_after(self) -> int | None:
        """The seconds after which a silent device counts as gone, if it says so."""
        times = [_integer(c.get("expire_after")) for c in self.components.values()]
        return min((time for time in times if time and time > 0), default=None)

    @property
    def comes_and_goes(self) -> bool:
        """Whether the bridge says if it is home. Then its silence is no problem."""
        return any(c.get("platform") == "device_tracker" for c in self.components.values())


@dataclass(frozen=True)
class Built:
    """A firmware that ESPHome built, and that is on the MQTT server."""

    at: float  # in the loop's time
    updates: Updates
    chip: str | None
    file: str
    versions: frozenset[str]


@dataclass
class Update:
    """The firmware of a device that takes updates through the bridge."""

    installed: str
    latest: str
    in_progress: bool
    percent: int | None  # none until the download starts, and 100 while the device restarts
    problem: str  # why the last try failed
    product: str  # which firmware fits, or empty if the bridge is too old to say it


@dataclass
class Download:
    """The last time that a device got a firmware from the bridge, from the start to the end."""

    started: datetime
    seconds: int | None = None
    # What the device says about it: the seconds that went into its flash and into waiting for
    # data, and how often packets got lost. The bridge adds how it sent it.
    report: dict[str, int] | None = None


@dataclass
class Pairing:
    """The last pairing on a bridge. The device is a MAC address."""

    status: str = "idle"  # open, paired, refused, timeout or cancelled
    device: str | None = None
    message: str | None = None
    ends_at: float | None = None  # on the event loop's clock


@dataclass
class Restore:
    """How a new bridge got the devices of an earlier one from the backup."""

    at: datetime
    done_at: datetime | None = None  # when the last device was back


@dataclass
class Bridge:
    """A bridge, under the name in its topics."""

    name: str
    online: bool = False
    since: datetime = field(default_factory=dt_util.utcnow)  # when it went online or offline
    offline_since: datetime | None = None  # if Home Assistant has seen it go
    restore: Restore | None = None
    has_code: bool = False
    pairing: Pairing = field(default_factory=Pairing)
    health: dict[str, Any] = field(default_factory=dict)
    backup: str = ""  # in the bridge's words
    backup_state: str = ""  # off, none, on, unreadable or failed
    led_pin: int | None = None  # if Home Assistant has set it
    led_inverted: bool = False
    led_color: bool = False
    antenna_low: list[int] = field(default_factory=list)  # its pins, by their level
    antenna_high: list[int] = field(default_factory=list)
    links: list[Link] = field(default_factory=list)


def stored_contacts(hass: HomeAssistant) -> Store[dict[str, dict[str, Any]]]:
    """Return the file that keeps the contacts."""
    return Store(hass, 1, DOMAIN)


def stored_paused_links(hass: HomeAssistant) -> Store[dict[str, str]]:
    """Return the file with the links that are turned off, as the bridge's list of each bridge."""
    return Store(hass, 1, f"{DOMAIN}.paused_links")


def stored_activity(hass: HomeAssistant) -> Store[list[dict[str, Any]]]:
    """Return the file that keeps the recent activity."""
    return Store(hass, 1, f"{DOMAIN}.activity")


def _json_object(payload: Any) -> dict[str, Any]:
    # Unlike Python's own, it takes nothing that Home Assistant can't send to the page
    try:
        return json_loads_object(payload)
    except ValueError:
        return {}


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
            state = _text(_json_object(payload).get("state")).lower()
        case "alarm_control_panel":
            return payload if payload in ALARM_SETTLED or payload.startswith("armed_") else None
        case "vacuum" | "lawn_mower":
            state = _text(_json_object(payload).get("state"))
            return state if state in ROBOT_SETTLED else None
        case "device_tracker":
            return payload if payload in ("home", "not_home") else None
        case "climate" | "water_heater":
            return _text(_json_object(payload).get("mode")) or None
        case "datetime":
            moment = dt_util.parse_datetime(payload)
            return f"{dt_util.as_local(moment):%Y-%m-%d %H:%M:%S}" if moment else None
        case "number" | "select" | "text" | "date" | "time":
            return payload if payload != "None" else None
        case _:
            return None
    return state if state in SETTLED else None


def _build(text: str) -> int:
    """Return the build number in a version as the bridge writes it, or 0."""
    found = BUILD.fullmatch(text)
    return int(found[1]) if found else 0


def _integer(value: Any) -> int | None:
    return value if isinstance(value, int) and not isinstance(value, bool) else None


def _integers(value: Any) -> list[int]:
    return [v for v in value if _integer(v) is not None] if isinstance(value, list) else []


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
        self._doings: deque[dict[str, Any]] = deque(maxlen=MAX_ACTIVITY)
        self._changes: deque[dict[str, Any]] = deque(maxlen=MAX_ACTIVITY)
        self._settings: dict[str, dict[str, str]] = {}  # MAC and key to the last state
        self._forgetting: dict[str, asyncio.Future[None]] = {}
        # What each bridge last said about a link, and who waits for it to say more
        self._link_results: dict[tuple[str, Link], tuple[str, datetime]] = {}
        self._link_waiters: dict[tuple[str, Link], list[asyncio.Future[str]]] = {}
        # What the bridge has to say about the firmware of a device before the next step
        self._awaited: dict[str, tuple[Callable[[Update], bool], asyncio.Future[None]]] = {}
        self._builds: dict[str, Build] = {}
        self._builder = ESPHomeBuilder(hass, entry.options, self._changed)
        self._esphome_changes = ESPHomeChanges(self._builder)
        self._asks_esphome = False
        # The last build of each product, for its other devices
        self._built: dict[str, Built] = {}
        self._building: defaultdict[str, asyncio.Lock] = defaultdict(asyncio.Lock)
        # By the MAC address of the bridge, those that its devices had trouble with
        self._failed_channels: dict[str, set[int]] = {}
        self._unsubscribe: list[CALLBACK_TYPE] = []
        self._notify_timer: asyncio.TimerHandle | None = None
        self._approvals = Approvals(hass)
        self._problems = Problems(hass)
        self._leftovers = Leftovers(hass)
        self._reports_problems = entry.options.get(CONF_REPORT_PROBLEMS, True)
        self.firmware = FirmwareUpdates(hass, entry, self._changed)
        self.usb = UsbBridges(hass, entry, self._changed, lambda: self.backup_key.async_send())
        self.usb_updates: dict[str, BridgeUpdate] = {}  # by the MAC address of the bridge
        self.backup_key = BackupKey(hass, entry, self.usb, self._changed)
        self._store = stored_contacts(hass)
        self._activity_store = stored_activity(hass)
        # The links that the user turned off, by the name of the bridge. The bridge never
        # hears of them, so they are also off after its restart.
        self._paused: dict[str, list[Link]] = {}
        self._paused_store = stored_paused_links(hass)
        self._paused_unsaved = False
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
        for entry in await self._activity_store.async_load() or []:
            self._remember(entry)
            self._recall(entry)
        for name, text in (await self._paused_store.async_load() or {}).items():
            self._paused[name] = parse_links(text)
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
            await mqtt.async_subscribe(
                hass, LEFTOVERS_TOPIC, self._leftovers.async_on_message, qos=1
            ),
            mqtt.async_subscribe_connection_status(hass, self._on_connection),
            hass.bus.async_listen(er.EVENT_ENTITY_REGISTRY_UPDATED, self._on_registry),
            hass.bus.async_listen(dr.EVENT_DEVICE_REGISTRY_UPDATED, self._on_registry),
            hass.bus.async_listen(
                dr.EVENT_DEVICE_REGISTRY_UPDATED, self._on_deleted, _is_deletion
            ),
            async_track_time_interval(hass, self._find_problems, QUIET_CHECK),
            async_track_time_interval(hass, self.async_look_at_esphome, ESPHOME_CHECK),
        ]
        self.backup_key.async_start()
        await self.usb.async_start()

    async def async_stop(self) -> None:
        """Unsubscribe."""
        while self._unsubscribe:
            self._unsubscribe.pop()()
        if self._notify_timer:
            self._notify_timer.cancel()
        self._approvals.async_stop()
        self._problems.async_show([])
        self.backup_key.async_stop()
        await self.usb.async_stop()

    async def async_save(self) -> None:
        """Save the contacts and the activity now."""
        await self._store.async_save(self._saved())
        await self._activity_store.async_save(self._all_activity())
        await self._async_save_paused()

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
            "firmware_key": self.firmware.public_key,
            "has_esphome": self._builder.has_esphome,
            "esphome_page": self._builder.page,
            "esphome_problem": self._esphome_problem(),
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
            "online": bridge.online,
            "since": bridge.since.isoformat(),
            "offline_since": bridge.offline_since and bridge.offline_since.isoformat(),
            "restore": self._restore_snapshot(bridge),
            "has_code": bridge.has_code,
            # It reports its health once a minute, but a new channel at once
            "health": {**bridge.health, "channel": usb.info["channel"]} if usb else bridge.health,
            "update_entity": self._update_entity(mac, on_usb=usb is not None),
            "backup": bridge.backup,
            "backup_state": bridge.backup_state,
            "backup_error": self.backup_key.error(mac),
            "led": {
                # Not for a bridge that has the pin in its YAML
                "can_set": self._has_action(mac, LED_ACTION),
                "can_set_color": self._has_action(mac, COLOR_LED_ACTION),
                "pin": bridge.led_pin,
                "inverted": bridge.led_inverted,
                "color": bridge.led_color,
            },
            "antenna": {
                "can_set": self._has_action(mac, ANTENNA_ACTION),
                "low": bridge.antenna_low,
                "high": bridge.antenna_high,
            },
            "links": [
                self._link_snapshot(link, bridge.name, paused=paused)
                for paused, links in enumerate((bridge.links, self._paused_now(bridge)))
                for link in links
                if self._has_devices(link)
            ],
            # It can still get the name of another one, with its devices
            "can_take_over": self._has_action(mac, NAME_ACTION),
            # Wi-Fi gives a bridge the channel of the router
            "port": usb.port if usb else None,
            "can_set_channel": usb is not None,
            # Over Wi-Fi, if it can install the other firmware by itself
            "can_use_cable": bridge_with_action(self._hass, mac, CABLE_ACTION) is not None,
            "pairing": {
                "status": status,
                "device": pairing.device,
                "message": pairing.message,
                "ends_in": ends_in,
            },
        }

    def _link_snapshot(self, link: Link, bridge: str, *, paused: bool) -> dict[str, Any]:
        mark = self._approvals.key_mark(link.source)
        # The bridge ignores it then, until the user says that it is still the same device
        new_key = mark is not None and mark != link.key_mark
        last = None if paused else self._link_results.get((bridge, link))
        return {
            **{k: v for k, v in vars(link).items() if k != "key_mark"},
            "new_key": new_key,
            "works": not new_key and self._works(link, bridge),
            "paused": bool(paused),
            # What the bridge last did with it, since Home Assistant started
            "last": last and {"result": last[0], "at": last[1].isoformat()},
        }

    def _restore_snapshot(self, bridge: Bridge) -> dict[str, Any] | None:
        if not (restore := bridge.restore):
            return None
        return {
            "at": restore.at.isoformat(),
            "done_at": restore.done_at and restore.done_at.isoformat(),
            "missing": self._missing(bridge),
        }

    def _device_snapshot(self, device: Device) -> dict[str, Any]:
        entities = er.async_get(self._hass)
        contact = self._contacts.get(device.mac, Contact())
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
            # What ESPHome's integration has of it, if it was on Wi-Fi before
            "before": before and before.snapshot(self._hass),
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
            "quiet": contact.quiet,
            "low_battery": contact.low_battery,
            "awake": contact.awake,
            "awake_ms": contact.awake_ms,
            "wakes_every": contact.wakes_every,
            "update": vars(update) if update else None,
            "build": build.snapshot() if (build := self._builds.get(device.mac)) else None,
            **self._esphome_state(device, update),
            "requests": self._approvals.requests(device.mac),
            "decisions": self._approvals.decisions(device.mac),
            "entities": [
                {
                    "key": key,
                    # Without a name, Home Assistant shows it with that of the device
                    "name": _text(component.get("name")) or device.name,
                    "platform": _text(component.get("platform")),
                    "device_class": component.get("device_class"),
                    "trigger": trigger_kind(component),
                    "event_types": event_types(component),
                    "unit": component.get("unit_of_measurement"),
                    "commands": commands_for(component),
                    "values": values_for(component),
                    "entity_id": entities.async_get_entity_id(
                        _text(component.get("platform")),
                        mqtt.DOMAIN,
                        _text(component.get("unique_id")),
                    ),
                }
                for key, component in device.components.items()
                if not key.startswith(LIBRARY_KEY_PREFIX)
            ],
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
        entries = [*self._activity, *self._doings, *self._changes]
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
        self._entry.async_create_task(
            self._hass, self._leftovers.async_clear(self._needs_no_offer), eager_start=True
        )
        if self._reports_problems:
            self._problems.async_show(self._lasting_problems(now))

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
            Problem("left_in_esphome", mac, name=old.title, fix={"mac": mac})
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

    async def async_pair(self, bridge_name: str, code: str) -> None:
        """Let one device pair. The code goes first, because the bridge drops it afterwards."""
        bridge = self._online_bridge(bridge_name)
        await mqtt.async_publish(self._hass, f"{DOMAIN}/{bridge.name}/set/pairing_code", code, 1)
        await mqtt.async_publish(self._hass, f"{DOMAIN}/{bridge.name}/set/permit_join", "ON", 1)
        if bridge.pairing.status == "open":
            # With the code that a device turned out to need. The two minutes start again
            ends_at = self._hass.loop.time() + PERMIT_JOIN_SECONDS
            bridge.pairing = Pairing("open", ends_at=ends_at)
            self._changed()

    async def async_stop_pairing(self, bridge_name: str) -> None:
        """Stop pairing."""
        bridge = self._online_bridge(bridge_name)
        await mqtt.async_publish(self._hass, f"{DOMAIN}/{bridge.name}/set/permit_join", "OFF", 1)

    async def async_set_led(
        self, bridge_name: str, pin: int | None, *, inverted: bool, color: bool
    ) -> None:
        """Tell the bridge which pin its LED is on. It blinks the LED before it answers."""
        bridge = self._online_bridge(bridge_name)
        if color and pin is not None:
            await self._async_ask_bridge(bridge, COLOR_LED_ACTION, {"pin": pin})
        else:
            values = {"pin": -1 if pin is None else pin, "inverted": inverted}
            await self._async_ask_bridge(bridge, LED_ACTION, values)

    async def async_set_antenna(self, bridge_name: str, low: list[int], high: list[int]) -> None:
        """Switch the bridge to another antenna, and keep it only if the bridge is still there."""
        bridge = self._online_bridge(bridge_name)
        values = {"low": low, "high": high}
        await self._async_ask_bridge(bridge, ANTENNA_ACTION, values)
        await asyncio.sleep(ANTENNA_TEST)
        try:
            # The second time tells the bridge to keep it
            await self._async_ask_bridge(bridge, ANTENNA_ACTION, values)
        except HomeAssistantError as err:
            if err.translation_key == "bridge_refused":
                raise
            raise self._error("antenna_lost") from err

    async def async_take_over(self, new_name: str, old_name: str) -> None:
        """Give a bridge without devices the name of a dead one. It restarts and restores its backup."""
        new = self._online_bridge(new_name)
        if old_name not in self._bridges:
            raise self._error("unknown_bridge", name=old_name)
        if self._bridges[old_name].online:
            raise self._error("old_bridge_online")
        # The bridge refuses it if it has a device
        await self._async_ask_bridge(new, NAME_ACTION, {"name": old_name})

    async def async_connect_bridge(self, name: str) -> None:
        """Give a bridge the MQTT login of Home Assistant again, if it only can't reach the broker."""
        self._need_mqtt()
        if name not in self._bridges:
            raise self._error("unknown_bridge", name=name)
        try:
            login = broker_for_bridge(self._hass)
        except HandoverError as err:
            raise self._error(err.key) from err
        await self._async_ask_bridge(self._bridges[name], LOGIN_ACTION, login)

    async def async_set_channel(self, bridge_name: str, channel: int) -> None:
        """Move a bridge without Wi-Fi to another channel. Its devices look for it and follow."""
        bridge = self._online_bridge(bridge_name)
        usb = self._usb(bridge)
        old = usb.info["channel"] if usb else None
        if usb and old != channel:
            self._judge_channel(usb.mac, old, bridge)
        await self._async_ask_bridge(bridge, CHANNEL_ACTION, {"channel": channel})
        if old != channel:
            for contact in self._contacts_of(bridge):
                contact.loss = None  # that was on the old one
            self._changed()

    async def async_suggest_channel(self, bridge_name: str) -> dict[str, Any]:
        """Let a bridge without Wi-Fi listen for some seconds, and return which channel is good."""
        bridge = self._online_bridge(bridge_name)
        await self._async_ask_bridge(bridge, SCAN_ACTION, {})
        if (usb := self._usb(bridge)) is None:
            raise self._error("usb_unreachable")
        current = usb.info["channel"]
        suggestion = suggest(
            current,
            usb.channels,
            self._judge_channel(usb.mac, current, bridge),
            has_devices=bool(self._contacts_of(bridge)),
            failed=self._failed_channels.get(usb.mac, ()),
        )
        return {
            "channel": suggestion and suggestion.channel,
            "reason": suggestion and suggestion.reason,
            "current": current,
            "networks": {load.channel: load.networks for load in usb.channels},
        }

    def _judge_channel(self, mac: str, channel: int, bridge: Bridge) -> Experience:
        """Return how the devices get along with the channel, and remember it if it is bad."""
        devices = experience(self._contacts_of(bridge))
        failed = self._failed_channels.setdefault(mac, set())
        if devices is Experience.WORKS:
            failed.discard(channel)
        elif devices is not Experience.UNKNOWN:
            failed.add(channel)
        return devices

    def _contacts_of(self, bridge: Bridge) -> list[Contact]:
        return [
            self._contacts.get(device.mac, Contact())
            for device in self._devices.values()
            if device.bridge == bridge.name
        ]

    def _usb(self, bridge: Bridge) -> UsbBridge | None:
        mac, _ = self._bridge_ids.get(bridge.name, (None, None))
        return self.usb.async_get(mac)

    def _has_action(self, mac: str | None, action: str) -> bool:
        return (
            self.usb.async_get(mac) is not None
            or bridge_with_action(self._hass, mac, action) is not None
        )

    async def async_install_on_bridge(
        self, mac: str, release: Release, progress: Callable[[float], None]
    ) -> None:
        """Update the firmware of a bridge on a USB cable."""
        if (bridge := self.usb.async_get(mac)) is None:
            raise self._error("usb_unreachable")
        try:
            await async_install(self._hass, bridge, release, progress)
        except HandoverError as err:
            if err.detail:
                raise self._error("bridge_refused", reason=err.detail) from err
            raise self._error("usb_unreachable") from err

    async def async_check_for_update(self, name: str) -> dict[str, Any]:
        """Look for new firmware of a bridge now, and return the newest version."""
        bridge = self._online_bridge(name)
        mac, _ = self._bridge_ids.get(name, (None, None))
        if mac and self.usb.async_get(mac):
            await self.async_check_bridge_update(mac)
        entity_id = self._update_entity(mac, on_usb=self._usb(bridge) is not None)
        if entity_id is None or (state := self._hass.states.get(entity_id)) is None:
            raise self._error("no_update_entity")
        newest = state.attributes.get(ATTR_LATEST_VERSION)
        installed = state.attributes.get(ATTR_INSTALLED_VERSION)
        if self._usb(bridge) is None:
            newest = await self._async_look_on_wifi(entity_id, installed)
        return {"version": newest, "is_new": newest != installed}

    async def _async_look_on_wifi(self, entity_id: str, installed: str | None) -> str:
        """Let the bridge look, and return the newest version.

        The bridge doesn't say if it failed, or that there is nothing new. So Home Assistant looks
        on the website as well, and waits until the bridge knows the same.
        """
        try:
            newest = await async_newest_version(self._hass)
        except HandoverError as err:
            raise self._error("bridge_refused", reason=err.detail) from err

        def knows() -> bool:
            state = self._hass.states.get(entity_id)
            return state is not None and state.attributes.get(ATTR_LATEST_VERSION) == newest

        if newest == installed or knows():
            return newest
        await async_update_entity(self._hass, entity_id)
        try:
            async with asyncio.timeout(LOOK_TIMEOUT):
                while not knows():
                    await asyncio.sleep(LOOK_POLL)
        except TimeoutError as err:
            raise self._error("bridge_cant_look", version=newest) from err
        return newest

    async def async_check_bridge_update(self, mac: str) -> None:
        """Look for new firmware of a bridge on a USB cable now, and not only every 6 hours."""
        if self.usb.async_get(mac) is None:
            raise self._error("usb_unreachable")
        if (update := self.usb_updates.get(mac)) is None:
            raise self._error("no_update_entity")
        try:
            await update.async_look()
        except HandoverError as err:
            raise self._error("bridge_refused", reason=err.detail) from err
        update.async_write_ha_state()

    async def _async_ask_bridge(self, bridge: Bridge, action: str, values: dict[str, Any]) -> None:
        mac, _ = self._bridge_ids.get(bridge.name, (None, None))
        usb = self.usb.async_get(mac)
        entry = bridge_with_action(self._hass, mac, action)
        if usb is None and entry is None:
            raise self._error("bridge_unreachable")
        try:
            if usb:
                await async_ask(usb, action, values)
            elif action == LOGIN_ACTION:
                await async_give_login(self._hass, entry, values)
            else:
                await async_call_bridge(self._hass, entry, action, values)
        except HandoverError as err:
            if err.key == "refused":
                raise self._error("bridge_refused", reason=err.detail) from err
            raise self._error("usb_unreachable" if usb else "bridge_unreachable") from err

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

    async def async_install(self, mac: str) -> None:
        """Let the bridge send the newest firmware to a device."""
        device = self._device(mac)
        self._online_bridge(device.bridge)
        await mqtt.async_publish(
            self._hass, f"{DOMAIN}/{mac}/set/{LIBRARY_KEY_PREFIX}update", "INSTALL", 1
        )

    async def async_update(self, mac: str, image: bytes) -> None:
        """Sign a firmware for a device, and let the bridge send it."""
        device = self._device(mac)
        self._online_bridge(device.bridge)
        if (build := self._builds.get(mac)) and not build.running:
            del self._builds[mac]  # what went wrong there doesn't matter any more
        try:
            updates = self.firmware.check(image)
            self._check_firmware(device, updates, chip(image))
            await self.firmware.async_publish(image, updates)
        except FirmwareError as err:
            raise self._error(err.key, **err.placeholders) from err
        await self._async_install_build(mac, updates.build)

    async def _async_install_build(self, mac: str, build: int) -> None:
        """Install a firmware that is on the MQTT server."""
        # The bridge reads it, too, and ignores the user before that
        if not await self._async_await(mac, lambda u: _build(u.latest) == build, OFFER_TIMEOUT):
            raise self._error("firmware_not_offered")
        offered = self._updates.get(mac)
        await self.async_install(mac)
        # Until it starts, the page would ask a person to install it. A problem can be an old one.
        await self._async_await(
            mac, lambda u: u.in_progress or (u is not offered and bool(u.problem)), START_TIMEOUT
        )

    async def _async_await(
        self, mac: str, is_it: Callable[[Update], bool], seconds: float
    ) -> bool:
        """Wait until the bridge says something about the firmware of a device. Returns if it did."""
        said = self._hass.loop.create_future()
        self._awaited[mac] = is_it, said
        self._find_awaited(mac)
        try:
            async with asyncio.timeout(seconds):
                await said
        except TimeoutError:
            return False
        finally:
            self._awaited.pop(mac, None)
        return True

    @callback
    def async_build(self, mac: str, version: str | None = None) -> None:
        """Let ESPHome build new firmware for a device, and install it. The page shows how it goes.

        With the version of espnow2mqtt that the device should get, ESPHome gets the newest code
        first. The same version again is not installed then, unless the YAML has changes.
        """
        device = self._device(mac)
        self._online_bridge(device.bridge)
        now = self._takes_firmware(device)
        if self.firmware.public_key is None:
            raise self._error("no_firmware_key")
        if (build := self._builds.get(mac)) and build.running:
            raise self._error("build_running")
        self._builds[mac] = build = Build()
        self._changed()
        self._entry.async_create_background_task(
            self._hass,
            self._async_build(device, now.product, build, version),
            f"ESP-NOW build for {mac}",
        )

    async def _async_build(
        self, device: Device, product: str, build: Build, version: str | None
    ) -> None:
        asked_at = self._hass.loop.time()
        update = self._updates[device.mac]
        installed = ""

        def check(updates: dict[str, Any]) -> None:
            if not updates.get("public_key"):
                raise FirmwareError("firmware_without_updates")
            if updates["public_key"] != self.firmware.public_key:
                raise FirmwareError("other_firmware_key")

        def check_versions(file: str, found: frozenset[str], updates: Updates) -> None:
            if installed in found and version not in found:
                # Otherwise this build counts as a change that the device doesn't have
                self._esphome_changes.has_nothing_new(updates, _build(update.installed))
                raise FirmwareError("same_version", file=file, version=installed)

        try:
            if version:
                # The YAML can have changes that the page doesn't show yet
                await self._async_compare_with_esphome()
                if not self._esphome_state(device, update)["changed_file"]:
                    installed = device.library
            # One build is enough for all devices of a product
            async with self._building[product]:
                built = self._built.get(product)
                if built is None or built.at < asked_at:
                    image = await self._builder.async_build(
                        product,
                        device.name,
                        build,
                        check,
                        fetch=version is not None,
                        installed=installed,
                    )
                    found = versions(image)
                    updates = self.firmware.check(image)
                    check_versions(build.file, found, updates)
                    await self.async_update(device.mac, image)
                    self._built[product] = Built(
                        self._hass.loop.time(),
                        updates,
                        chip(image),
                        build.file,
                        found,
                    )
                else:
                    check_versions(built.file, built.versions, built.updates)
                    self._check_firmware(device, built.updates, built.chip)
                    await self._async_install_build(device.mac, built.updates.build)
            self._builds.pop(device.mac, None)
        except FirmwareError as err:
            build.error = str(self._error(err.key, **err.placeholders))
        except HomeAssistantError as err:
            build.error = str(err)
        except Exception:
            _LOGGER.exception("Building the firmware of %s failed", device.mac)
            build.error = str(self._error("build_failed", file=build.file or product))
        self._changed()

    async def async_create_in_esphome(self, title: str, chip: str, example: str | None) -> str:
        """Make the config of a new device in ESPHome, and return the name of its file."""
        version = str(async_get_loaded_integration(self._hass, DOMAIN).version)
        try:
            return await self._builder.async_create(
                title, chip, self.firmware.public_key, example, version
            )
        except FirmwareError as err:
            raise self._error(err.key, **err.placeholders) from err

    @callback
    def async_look_at_esphome(self, now: datetime | None = None) -> None:
        """See what has changed in ESPHome, if somebody has the page open."""
        if not self._hass.data.get(WATCHERS) or self._asks_esphome:
            return
        self._asks_esphome = True
        self._entry.async_create_background_task(
            self._hass, self._async_ask_esphome(), "ESP-NOW changes in ESPHome"
        )

    async def _async_ask_esphome(self) -> None:
        try:
            await self._async_compare_with_esphome()
        finally:
            self._asks_esphome = False

    async def _async_compare_with_esphome(self) -> None:
        installed: dict[str, int] = {}
        for update in self._updates.values():
            if update.product:
                build = _build(update.installed)
                installed[update.product] = max(build, installed.get(update.product, 0))
        if installed and self.firmware.public_key:
            await self._esphome_changes.async_check(installed)
            self._changed()

    def _esphome_problem(self) -> str | None:
        """Return why nobody knows what has changed in ESPHome."""
        key = self._esphome_changes.problem
        return str(self._error(key)) if key else None

    def _esphome_state(self, device: Device, update: Update | None) -> dict[str, Any]:
        """Return the YAML file of a device, and if it has changes that the device doesn't have."""
        key = self.firmware.public_key
        build = update and _build(update.installed)
        if not (key and build and update.product):
            return {
                "esphome_file": None,
                "changed_file": None,
                "up_to_date": False,
                "not_in_esphome": False,
            }
        changes = self._esphome_changes
        return {
            "esphome_file": changes.file_of(update.product, key, build, device.name),
            "changed_file": changes.changed_file(update.product, key, build, device.name),
            "up_to_date": changes.is_up_to_date(update.product, key, build),
            "not_in_esphome": changes.is_missing(update.product),
        }

    def _takes_firmware(self, device: Device) -> Update:
        now = self._updates.get(device.mac)
        if now is None:
            raise self._error("updates_off")
        if not now.product:
            raise self._error("update_bridge_first")
        if now.in_progress:
            raise self._error("update_running")
        return now

    def _check_firmware(self, device: Device, updates: Updates, built_for: str | None) -> None:
        """Refuse a firmware that doesn't fit the device or isn't newer."""
        now = self._takes_firmware(device)
        if updates.product != now.product:
            raise self._error("other_product", product=updates.product, wanted=now.product)
        if built_for and CHIP.fullmatch(device.model) and built_for != device.model:
            raise self._error("other_chip", chip=built_for, wanted=device.model)
        if (installed := _build(now.installed)) >= updates.build:
            raise self._error("old_build", build=str(updates.build), installed=str(installed))

    def _find_awaited(self, mac: str) -> None:
        if mac in self._awaited and mac in self._updates:
            is_it, said = self._awaited[mac]
            if not said.done() and is_it(self._updates[mac]):
                said.set_result(None)

    async def async_decide(self, mac: str, request: Request, allowed: bool | None) -> None:
        """Answer what a device asked for."""
        self._need_mqtt()
        await self._approvals.async_decide(self._device(mac).mac, request, allowed)
        self._changed()

    async def async_change_links(
        self,
        name: str,
        remove: list[dict[str, str]],
        add: list[dict[str, str]],
        *,
        paused: bool = False,
    ) -> None:
        """Change what a bridge does by itself, in one go.

        A link that is added is for the key that its device has now. One that is paused stays
        here, and the bridge gets it when somebody adds it again without that.
        """
        self._need_mqtt()
        bridge = self._bridges.get(name)
        if bridge is None:
            raise self._error("unknown_bridge")

        def link_of(fields: dict[str, str]) -> Link:
            mark = self._approvals.key_mark(fields["source"])
            if not mark or not bridge.health.get("max_links"):
                raise self._error("links_unsupported")
            return Link(key_mark=mark, **fields)

        def kept(links: list[Link]) -> list[Link]:
            return [
                link
                for link in links
                if {k: v for k, v in vars(link).items() if k != "key_mark"} not in remove
            ]

        links, waiting = kept(bridge.links), kept(self._paused_now(bridge))
        for link in map(link_of, add):
            if not self._works(link, name):
                raise self._error("invalid_link")
            trigger = self._devices[link.source].components[link.trigger]
            if needs_version(link, trigger) > bridge.health.get("links_version", 1):
                raise self._error("links_unsupported")
            links = [other for other in links if not other.same_place(link)]
            waiting = [other for other in waiting if not other.same_place(link)]
            (waiting if paused else links).append(link)
        if add and len(links) > bridge.health["max_links"]:
            links = [link for link in links if self._has_devices(link)]
        if add and len(links) > bridge.health["max_links"]:
            raise self._error("too_many_links", max=str(bridge.health["max_links"]))
        # What is turned off is in the file before the bridge loses it, and what is turned on
        # leaves the file after the bridge has it. So nothing is lost if the broker fails.
        turned_on = [
            link
            for link in self._paused.get(name, [])
            if link not in waiting and any(other.same_place(link) for other in links)
        ]
        before = bridge.links
        self._set_paused(name, waiting + turned_on)
        await self._async_save_paused()
        try:
            await self._async_publish_links(bridge, links)
        except HomeAssistantError:
            # The bridge still has its old list, unless somebody changed it meanwhile
            if bridge.links is links:
                bridge.links = before
                self._changed()
            raise
        self._set_paused(name, waiting)
        await self._async_save_paused()

    def _paused_now(self, bridge: Bridge) -> list[Link]:
        """Return the links of a bridge that are off, without those that it runs after all."""
        return [
            link
            for link in self._paused.get(bridge.name, [])
            if not any(other.same_place(link) for other in bridge.links)
        ]

    def _set_paused(self, name: str, links: list[Link]) -> None:
        # Only those of forgotten devices can pile up, because the page doesn't show them
        if len(links) > MAX_PAUSED_LINKS:
            links = [link for link in links if self._has_devices(link)]
        if links != self._paused.get(name, []):
            self._paused[name] = links
            self._paused_unsaved = True
            self._changed()

    async def _async_save_paused(self) -> None:
        """Write what is off to its file, if that has changed since it was written."""
        if not self._paused_unsaved:
            return
        # Before the file, so that a change during the writing is written after it
        self._paused_unsaved = False
        try:
            await self._paused_store.async_save(
                {name: links_text(links) for name, links in self._paused.items() if links}
            )
        except BaseException:
            self._paused_unsaved = True
            raise

    async def _async_publish_links(self, bridge: Bridge, links: list[Link]) -> None:
        # At once, because the next change can come before the broker returns this one
        bridge.links = links
        self._changed()
        await mqtt.async_publish(
            self._hass, f"{DOMAIN}/{bridge.name}/links", links_text(links), 1, retain=True
        )

    def _has_devices(self, link: Link) -> bool:
        """Return if both are paired. A link waits for one that was forgotten, unseen."""
        return link.source in self._devices and link.target in self._devices

    def _works(self, link: Link, bridge: str) -> bool:
        """Return if both devices have this bridge and what the link needs."""
        source, target = self._devices.get(link.source), self._devices.get(link.target)
        if not source or not target or source.bridge != bridge or target.bridge != bridge:
            return False
        return can_start(source.components.get(link.trigger, {}), link.when) and can_do(
            target.components.get(link.control, {}), link.command
        )

    async def async_remove_device(self, mac: str) -> None:
        """Clear the messages of a device that its bridge no longer knows."""
        device = self._device(mac)
        self._need_mqtt()
        prefix = f"{DOMAIN}/{mac}/state/"
        topics = [_text(c.get("state_topic")) for c in device.components.values()]
        await self._clear(
            DISCOVERY_TOPIC.format(f"{DOMAIN}_{mac}"),
            *(topic for topic in topics if topic.startswith(prefix)),
            *(f"{DOMAIN}/{mac}/{key}" for key in ("update", "watch", "owner", "reachable")),
        )

    async def async_keep_entities(self, mac: str) -> None:
        """Let a device replace the one that it was in ESPHome's integration."""
        self._device(mac)
        device_id = self._registry_id(f"{DOMAIN}_{mac}")
        if (before := async_find_before(self._hass, mac, device_id)) is None:
            raise self._error("nothing_before")
        await async_keep_entities(self._hass, before, device_id)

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
        if not await self.async_forget(mac):
            await self.async_remove_device(mac)  # its bridge doesn't know it any more
        await async_keep_entities(self._hass, before, device_id)
        await self._async_move_links(mac, by)

    async def _async_move_links(self, mac: str, by: str) -> None:
        name = self._device(by).bridge
        bridge = self._bridge(name)
        mark = self._approvals.key_mark(by)

        def moved_to_new(old: list[Link]) -> list[Link]:
            links: list[Link] = []
            for link in old:
                moved = link
                if mark and link.source == mac:
                    moved = replace(moved, source=by, key_mark=mark)
                if link.target == mac:
                    moved = replace(moved, target=by)
                if moved is not link and not self._works(moved, name):
                    continue
                if not any(other.same_place(moved) for other in links):
                    links.append(moved)
            return links

        links = moved_to_new(bridge.links)
        # The bridge goes on with what it does, also if the other device had that turned off
        paused = [
            link
            for link in moved_to_new(self._paused.get(name, []))
            if not any(other.same_place(link) for other in links)
        ]
        self._set_paused(name, paused)
        await self._async_save_paused()
        if links != bridge.links:
            await self._async_publish_links(bridge, links)

    async def async_remove_bridge(self, name: str) -> None:
        """Clear the messages of a bridge that is gone or has another name now."""
        if name not in self._bridges:
            raise self._error("unknown_bridge", name=name)
        self._need_mqtt()
        if self._bridges[name].online:
            raise self._error("bridge_online")
        mac, _ = self._bridge_ids.get(name, (None, None))
        self._set_paused(name, [])
        await self._async_save_paused()
        await self._clear(*_bridge_topics(name))
        if mac:
            await self._clear(DISCOVERY_TOPIC.format(f"{DOMAIN}_bridge_{mac}"))

    async def _clear(self, *topics: str) -> None:
        for topic in topics:
            await mqtt.async_publish(self._hass, topic, "", 1, retain=True)

    def _update_entity(self, mac: str | None, *, on_usb: bool) -> str | None:
        """Return the entity for the bridge's firmware. A bridge that moved can have both."""
        usb, wifi = usb_update_entity(self._hass, mac), update_of_bridge(self._hass, mac)
        return usb or wifi if on_usb else wifi or usb

    def _device(self, mac: str) -> Device:
        if mac not in self._devices:
            raise self._error("unknown_device", mac=mac)
        return self._devices[mac]

    def _online_bridge(self, name: str) -> Bridge:
        self._need_mqtt()
        bridge = self._bridges.get(name)
        if bridge is None:
            raise self._error("unknown_bridge", name=name)
        if not bridge.online:
            raise self._error("bridge_offline")
        return bridge

    def _need_mqtt(self) -> None:
        if not mqtt.is_connected(self._hass):
            raise self._error("mqtt_disconnected")

    @staticmethod
    def _error(key: str, **placeholders: str) -> HomeAssistantError:
        return HomeAssistantError(
            translation_domain=DOMAIN,
            translation_key=key,
            translation_placeholders=placeholders,
        )

    # What arrives

    @callback
    def _on_connection(self, connected: bool) -> None:
        if connected:
            self._approvals.async_share_again()
            for bridge in self._bridges.values():
                bridge.since = dt_util.utcnow()
        self._changed()

    @callback
    def _on_registry(self, event: Event[Any]) -> None:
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
            self._on_bridge_discovery(found[1], _json_object(msg.payload))
        elif found := DEVICE_ID.fullmatch(identifier):
            self._on_device_discovery(found[1], _json_object(msg.payload))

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
            self._drop_device(mac)
            return
        # A component with only a platform is one that the bridge removes. It sends all of those
        # first, and then what the device has
        stay = {key: c for key, c in components.items() if isinstance(c, dict) and "unique_id" in c}
        if components and not stay:
            return
        sw_version, library = _versions(_text(info.get("sw_version")))
        self._devices[mac] = Device(
            mac=mac,
            bridge=_bridge_name(config) or "bridge",
            name=_text(info.get("name")) or mac,
            model=_text(info.get("model")),
            sw_version=sw_version,
            library=library,
            components=stay,
        )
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
        for entry in (*self._activity, *self._doings, *self._changes):
            if entry["mac"] == mac:
                entry["name"] = self._devices[mac].name
        del self._devices[mac]
        self._contacts.pop(mac, None)
        self._check_restores()
        self._updates.pop(mac, None)
        self._builds.pop(mac, None)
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
            health = _json_object(msg.payload)
            self._bridge(name).health = {
                f: health[f] for f in HEALTH_FIELDS if isinstance(health.get(f), int | str)
            }
            if not msg.retain:
                self._send_time(name)
        elif key == "links":
            # An empty message is a deleted one, also of a bridge that is gone
            if msg.payload or name in self._bridges:
                links = self._bridge(name).links = parse_links(str(msg.payload))
                for of, link in list(self._link_results):
                    if of == name and link not in links:
                        del self._link_results[of, link]
        elif key == "link_result":
            # A retained one says nothing about now, and the bridge sends none
            found = parse_result(str(msg.payload))
            if msg.retain or found is None or name not in self._bridges:
                return
            self._on_link_result(name, *found)
        else:
            return
        self._changed()

    def _on_link_result(self, name: str, result: str, link: Link) -> None:
        for waiter in self._link_waiters.pop((name, link), []):
            if not waiter.done():
                waiter.set_result(result)
        if link not in self._bridge(name).links:
            return
        before = self._link_results.get((name, link))
        self._link_results[name, link] = (result, dt_util.utcnow())
        # Once, and not after every motion
        if result not in RAN and (before is None or before[0] != result):
            target = self._devices.get(link.target)
            control = target.components.get(link.control, {}) if target else {}
            self._log(
                "link_failed",
                device=link.target,
                bridge=name,
                detail=_text(control.get("name")) or link.control,
                message=result,
            )

    async def async_try_links(self, name: str, wanted: list[dict[str, str]]) -> list[str]:
        """Let a bridge do now what it does after a press, and return what it says about each.

        The bridge does it as if the button was pressed, so the time until it sets something
        back runs, and a light that is on already stays on.
        """
        self._need_mqtt()
        bridge = self._bridges.get(name)
        if bridge is None:
            raise self._error("unknown_bridge")
        if bridge.health.get("links_version", 1) < RESULTS_VERSION:
            raise self._error("links_unsupported")
        links = []
        for fields in wanted:
            mark = self._approvals.key_mark(fields["source"])
            link = Link(key_mark=mark or "", **fields)
            if link not in bridge.links:
                raise self._error("unknown_link")
            links.append(link)
        loop = self._hass.loop
        waiters = [loop.create_future() for _ in links]
        for link, waiter in zip(links, waiters, strict=True):
            self._link_waiters.setdefault((name, link), []).append(waiter)
            await mqtt.async_publish(
                self._hass, f"{DOMAIN}/{name}/set/try_link", link_line(link), 1
            )
        await asyncio.wait(waiters, timeout=TRY_TIMEOUT)
        for link, waiter in zip(links, waiters, strict=True):
            if waiter.done():
                continue
            waiter.cancel()
            others = self._link_waiters.get((name, link), [])
            if waiter in others:
                others.remove(waiter)
            if not others:
                self._link_waiters.pop((name, link), None)
        return [waiter.result() if not waiter.cancelled() else "no_answer" for waiter in waiters]

    def _send_time(self, name: str) -> None:
        """Set the bridge's clock, for devices that show the time or start something at one."""
        self._hass.async_create_task(
            mqtt.async_publish(
                self._hass, f"{DOMAIN}/{name}/set/time", str(round(dt_util.utcnow().timestamp()))
            )
        )

    def _bridge(self, name: str) -> Bridge:
        if name not in self._bridges:
            self._bridges[name] = Bridge(name, restore=self._restores.get(name))
        return self._bridges[name]

    def _on_availability(self, bridge: Bridge, msg: mqtt.ReceiveMessage) -> None:
        online = msg.payload == "online"
        if online != bridge.online and not msg.retain:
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
        state = _json_object(msg.payload)
        bridge.has_code = bool(state.get("pairing_code"))
        bridge.backup = _text(state.get("backup"))
        backup_before, bridge.backup_state = bridge.backup_state, _text(state.get("backup_state"))
        bridge.led_pin = _integer(state.get("led_pin"))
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
                (last := seen.get(device.mac))
                and datetime.fromisoformat(last) >= bridge.restore.at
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
            self._on_update(mac, _json_object(msg.payload), msg.retain)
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
        contact = self._contacts.setdefault(mac, Contact())
        now = dt_util.utcnow()
        if contact.last_seen:
            silence = round((now - datetime.fromisoformat(contact.last_seen)).total_seconds())
            if silence >= MIN_GAP:
                contact.gaps = [*contact.gaps, silence][-KEPT_GAPS:]
            if contact.quiet:
                self._log("back", device=mac, seconds=silence)
        contact.quiet = False
        contact.last_seen = now.isoformat()
        self._check_restores()
        match rest:
            case ["diagnostics"]:
                diagnostics = _json_object(msg.payload)
                contact.rssi = _integer(diagnostics.get("rssi"))
                contact.loss = _integer(diagnostics.get("loss"))
                if contact.loss is None or contact.loss < HIGH_LOSS:
                    contact.lossy_since = None
                elif contact.lossy_since is None:
                    contact.lossy_since = contact.last_seen
                contact.route = _text(diagnostics.get("route")) or None
                contact.relay = _text(diagnostics.get("relay")) or None
                contact.relays = _integer(diagnostics.get("relays"))
                contact.first_relay = _text(diagnostics.get("first_relay")) or None
                # With two relays, older bridges say it of the last one, which the packet didn't go to first
                heard_first = "first_relay_rssi" if (contact.relays or 1) > 1 else "relay_rssi"
                contact.relay_rssi = _integer(diagnostics.get(heard_first))
                contact.awake = diagnostics.get("awake") is True
                # A bridge that has just started doesn't know them until the device says them again
                if contact.awake or "awake_ms" in diagnostics:
                    contact.awake_ms = _integer(diagnostics.get("awake_ms"))
                if contact.awake or "wakes_every_s" in diagnostics:
                    contact.wakes_every = _integer(diagnostics.get("wakes_every_s"))
            case ["download"]:
                if download := self._downloads.get(mac):
                    report = _json_object(msg.payload)
                    download.report = {
                        "storing": round((_integer(report.get("storing_ms")) or 0) / 1000),
                        "waiting": round((_integer(report.get("waiting_ms")) or 0) / 1000),
                        "lost": _integer(report.get("lost")) or 0,
                    }
                    for key in DELIVERY:
                        if (number := _integer(report.get(key))) is not None:
                            download.report[key] = number
            case ["state", key]:
                component = self._devices[mac].components.get(key, {})
                if component.get("device_class") == "battery":
                    is_binary = component.get("platform") == "binary_sensor"
                    self._on_battery(mac, contact, str(msg.payload), is_binary=is_binary)
                self._on_setting(mac, key, component, str(msg.payload))
            case ["event", key]:
                component = self._devices[mac].components.get(key, {})
                detail = _text(component.get("name")) or key
                if component.get("platform") == "tag":
                    self._log("tag", device=mac, detail=detail)  # without its id, which can be a key
                elif component.get("platform") == "event":  # an infrared receiver hears too much
                    event_type = _text(_json_object(msg.payload).get("event_type"))
                    self._log("event", device=mac, detail=detail, message=event_type)
            case ["call"]:
                self._hass.async_create_task(self._async_call(mac, _json_object(msg.payload)))
        self._save_later()
        self._changed()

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
                percent=_integer(status.get("update_percentage")),
                # Behind the warning that an ESP8266 has
                problem=_text(status.get("release_summary")).rpartition("</ha-alert>")[2],
                product=_text(status.get("title")),
            )
            self._find_awaited(mac)
            if before and not retained:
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
    return [f"{DOMAIN}/{name}/{key}" for key in ("state", "health", "links", "availability")]


def _bridge_name(config: dict[str, Any]) -> str | None:
    """Return which bridge a discovery message is from, by the availability topic in it."""
    components = config.get("components")
    inside = components.values() if isinstance(components, dict) else ()
    for part in (config, *(c for c in inside if isinstance(c, dict))):
        listed = part.get("availability")
        for entry in (part.get("availability_topic"), *(listed if isinstance(listed, list) else ())):
            topic = _text(entry.get("topic") if isinstance(entry, dict) else entry).split("/")
            if len(topic) == 3 and topic[0] == DOMAIN and topic[2] == "availability":
                return topic[1]
    return None
