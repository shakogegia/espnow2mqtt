import base64
import binascii
from collections.abc import Iterator
from itertools import chain, count
import json
import logging
from pathlib import Path
import re
import time
from typing import Any
import unicodedata
import zlib

from esphome.const import __version__ as ESPHOME_VERSION
from esphome.core import EsphomeError

# Before the imports that an older one doesn't have, or it would only name the first of them
if tuple(int(part) for part in ESPHOME_VERSION.split(".")[:2]) < (2026, 12):
    raise EsphomeError(
        f"espnow2mqtt needs ESPHome 2026.12 or later, and this is {ESPHOME_VERSION}. Update ESPHome first."
    )

from esphome import automation
import esphome.codegen as cg
from esphome.components import (
    alarm_control_panel,
    binary_sensor,
    button,
    climate,
    cover,
    datetime,
    esp32_camera,
    event,
    fan,
    light,
    lock,
    number,
    remote_base,
    select,
    sensor,
    switch,
    text,
    text_sensor,
    valve,
    water_heater,
)
from esphome.components.adc import ESP32_VARIANT_ADC2_PIN_TO_CHANNEL
from esphome.components.const import CONF_BUTTONS
from esphome.components.deep_sleep import DeepSleepComponent
from esphome.components.esp32 import (
    add_idf_sdkconfig_option,
    get_esp32_variant,
    idf_version,
    only_on_variant,
    request_wifi,
    require_mbedtls_curve25519,
    require_mbedtls_ecp,
    require_mbedtls_sha512,
    require_mbedtls_tls_extras,
)
from esphome.components.esp8266.const import reserve_preferences
from esphome.components.logger import request_log_listener
from esphome.components.wifi import NO_WIFI_VARIANTS
import esphome.config_validation as cv
from esphome.const import (
    CONF_ACTION,
    CONF_ACTIONS,
    CONF_ASSUMED_STATE,
    CONF_ATTRIBUTE,
    CONF_BINARY_SENSORS,
    CONF_DATA,
    CONF_DEVICE_CLASS,
    CONF_DEVICE_ID,
    CONF_DEVICES,
    CONF_DISABLED_BY_DEFAULT,
    CONF_ENTITY_CATEGORY,
    CONF_ENTITY_ID,
    CONF_ESPHOME,
    CONF_EVENT_TYPES,
    CONF_EXPIRE_AFTER,
    CONF_FREQUENCY,
    CONF_HUMIDITY,
    CONF_ICON,
    CONF_ID,
    CONF_INTERNAL,
    CONF_KEY,
    CONF_MODE,
    CONF_NAME,
    CONF_NUMBER,
    CONF_ON_CONNECT,
    CONF_ON_DISCONNECT,
    CONF_ON_VALUE,
    CONF_OPTIONS,
    CONF_PIN,
    CONF_PLATFORM,
    CONF_RUN_DURATION,
    CONF_SENSORS,
    CONF_SLEEP_DURATION,
    CONF_STATE,
    CONF_STATE_CLASS,
    CONF_STOP_ACTION,
    CONF_SWITCH,
    CONF_SWITCHES,
    CONF_TAG,
    CONF_TEXT_SENSORS,
    CONF_TRIGGER_ID,
    CONF_TURN_OFF_ACTION,
    CONF_TURN_ON_ACTION,
    CONF_UNIT_OF_MEASUREMENT,
    CONF_VARIABLES,
    CONF_VERSION,
    CONF_VOLUME,
    PLATFORM_ESP32,
    PLATFORM_ESP8266,
)
from esphome.core import CORE, ID, Lambda
from esphome.cpp_generator import MockObj, MockObjClass, TemplateArgsType
import esphome.final_validate as fv
from esphome.helpers import slugify
from esphome.types import ConfigType

_LOGGER = logging.getLogger(__name__)

DOMAIN = "espnow2mqtt_device"

CONF_ACCEPT_RISK = "accept_risk"
CONF_ALARM_CONTROL_PANELS = "alarm_control_panels"
CONF_AWAY_AFTER = "away_after"
CONF_DEEP_SLEEP_ID = "deep_sleep_id"
CONF_BUILD = "build"
CONF_CAMERA = "camera"
CONF_CAMERAS = "cameras"
CONF_CLEAN_SPOT_ACTION = "clean_spot_action"
CONF_CLIMATES = "climates"
CONF_COVERS = "covers"
CONF_DATETIMES = "datetimes"
CONF_DOCK_ACTION = "dock_action"
CONF_EVENTS = "events"
CONF_FAN_SPEED = "fan_speed"
CONF_FAN_SPEED_ACTION = "fan_speed_action"
CONF_FAN_SPEEDS = "fan_speeds"
CONF_FANS = "fans"
CONF_HUMIDIFIERS = "humidifiers"
CONF_INFRARED = "infrared"
CONF_LAWN_MOWERS = "lawn_mowers"
CONF_LIGHTS = "lights"
CONF_LOCATE_ACTION = "locate_action"
CONF_LOCKS = "locks"
CONF_MESSAGES = "messages"
CONF_OPTIONAL = "optional"
CONF_NUMBERS = "numbers"
CONF_ON_MESSAGE = "on_message"
CONF_PAIRING_CODE = "pairing_code"
CONF_PAUSE_ACTION = "pause_action"
CONF_PRESENCE = "presence"
CONF_PRODUCT = "product"
CONF_PUBLIC_KEY = "public_key"
CONF_RECEIVER = "receiver"
CONF_RELAY = "relay"
CONF_RELAY_SWITCH = "relay_switch"
CONF_REMOTE_RECEIVER_ID = "remote_receiver_id"
CONF_REMOTE_TRANSMITTER_ID = "remote_transmitter_id"
CONF_SELECTS = "selects"
CONF_RUNNING = "running"
CONF_SIRENS = "sirens"
CONF_SLEEP_SWITCH = "sleep_switch"
CONF_SLEEP_WHEN_DELIVERED = "sleep_when_delivered"
CONF_SEND_WARNINGS = "send_warnings"
CONF_LIVE_LOG = "live_log"
CONF_START_ACTION = "start_action"
CONF_TARGET_HUMIDITY = "target_humidity"
CONF_TEXTS = "texts"
CONF_TONES = "tones"
CONF_TRANSMITTER = "transmitter"
CONF_UPDATES = "updates"
CONF_VACUUMS = "vacuums"
CONF_VALVES = "valves"
CONF_WATER_HEATERS = "water_heaters"
CONF_WATCH = "watch"

LIBRARY = Path(__file__).resolve().parents[2] / "lib" / "espnow2mqtt"

# Limits of the library
MAX_ENTITIES = 64  # kMaxStoredEntities. The device also counts what a light and the like can do
MAX_DESCRIPTION = 4096  # kMaxStoredDescription
OLD_MAX_DESCRIPTION = 2048  # of a bridge before 0.33.0
MAX_OPTIONAL = 32
MAX_PAIRING_CODE = 32
SAFE_PAIRING_CODE = 6
MAX_VERSION = 31  # kMaxFirmwareVersion
PUBLIC_KEY_SIZE = 65  # SigningKey
MAX_STRING = 63  # kMaxString
MAX_CALL_DATA = 200  # a call must fit into one packet, together with the names in it
MAX_ACTION_VALUES = 16  # kMaxActionValues
# What one packet has room for: kMaxSealedPayload less the flags, a confirm and the count of a Hello
MAX_WATCHED = 207

DOORS = ("door", "garage", "gate")  # opens_a_door()

MAX_KEY = 32
KEY_PATTERN = re.compile(rf"[a-z0-9_]{{1,{MAX_KEY}}}")
NAME_PATTERN = re.compile(r"[a-z0-9_]+")
RESERVED_PREFIX = "e2m_"
# The keys of the entities that the device adds by itself, with their names
TAG_SCANNER = "tag_scanner"
OWN_ENTITIES = {TAG_SCANNER: "Tag scanner", CONF_LIVE_LOG: "Live log"}

# What the ESP8266 keeps in ESPHome's preferences, which check their own size
FLASH_BYTES = 36  # DeviceFlash
RTC_BYTES = 72  # DeviceRtc
FOUND_BYTES = 4  # which optional entities had a value

espnow2mqtt_device_ns = cg.esphome_ns.namespace("espnow2mqtt_device")
Espnow2MqttDevice = espnow2mqtt_device_ns.class_("Espnow2MqttDevice", cg.Component)
ActionTrigger = espnow2mqtt_device_ns.class_("ActionTrigger", automation.Trigger)
Humidifier = espnow2mqtt_device_ns.class_("Humidifier")
Infrared = espnow2mqtt_device_ns.class_("Infrared", remote_base.RemoteReceiverListener)
# ESPHome's own entity for it, by its name, because older versions of ESPHome don't have it
EsphomeInfrared = cg.esphome_ns.namespace("infrared").class_("Infrared")
Notifier = espnow2mqtt_device_ns.class_("Notifier")
Presence = espnow2mqtt_device_ns.class_("Presence")
Siren = espnow2mqtt_device_ns.class_("Siren", cg.Component)
SirenOnTrigger = automation.Trigger.template(cg.std_string, cg.float_)
StateTrigger = automation.Trigger.template(cg.std_string)
CallAction = espnow2mqtt_device_ns.class_("CallAction", automation.Action)
ConnectedCondition = espnow2mqtt_device_ns.class_("ConnectedCondition", automation.Condition)
PairAction = espnow2mqtt_device_ns.class_("PairAction", automation.Action)
LawnMower = espnow2mqtt_device_ns.class_("LawnMower")
LawnMowerStateAction = espnow2mqtt_device_ns.class_("LawnMowerStateAction", automation.Action)
SendPictureAction = espnow2mqtt_device_ns.class_("SendPictureAction", automation.Action)
SirenOffAction = espnow2mqtt_device_ns.class_("SirenOffAction", automation.Action)
SirenOnAction = espnow2mqtt_device_ns.class_("SirenOnAction", automation.Action)
TagScannedAction = espnow2mqtt_device_ns.class_("TagScannedAction", automation.Action)
Vacuum = espnow2mqtt_device_ns.class_("Vacuum")
VacuumStateAction = espnow2mqtt_device_ns.class_("VacuumStateAction", automation.Action)

ENTITY_LISTS = {
    CONF_SENSORS: sensor.Sensor,
    CONF_BINARY_SENSORS: binary_sensor.BinarySensor,
    CONF_TEXT_SENSORS: text_sensor.TextSensor,
    CONF_EVENTS: event.Event,
    CONF_SWITCHES: switch.Switch,
    CONF_NUMBERS: number.Number,
    CONF_SELECTS: select.Select,
    CONF_BUTTONS: button.Button,
    # New lists go to the end, so that the entities of older configurations keep their numbers
    CONF_LIGHTS: light.LightState,
    CONF_COVERS: cover.Cover,
    CONF_VALVES: valve.Valve,
    CONF_LOCKS: lock.Lock,
    CONF_FANS: fan.Fan,
    CONF_CLIMATES: climate.Climate,
    CONF_TEXTS: text.Text,
    CONF_DATETIMES: datetime.DateTimeBase,
    CONF_WATER_HEATERS: water_heater.WaterHeater,
    CONF_ALARM_CONTROL_PANELS: alarm_control_panel.AlarmControlPanel,
    CONF_CAMERAS: esp32_camera.ESP32Camera,
}


# What the device tells about each entity, for _description_size()
HEADER_SIZE = 30  # the version, the chip and the count
DESCRIBED = (
    CONF_UNIT_OF_MEASUREMENT,
    CONF_DEVICE_CLASS,
    CONF_STATE_CLASS,
    CONF_ENTITY_CATEGORY,
    CONF_ICON,
)
CHOICES = {CONF_SELECTS: CONF_OPTIONS, CONF_EVENTS: CONF_EVENT_TYPES}
MAX_CHOICES = 255  # their count is one byte
# The decimals, the range, and the count of the choices
FIXED_SIZES = {CONF_SENSORS: 3, CONF_NUMBERS: 12, CONF_TEXTS: 12, CONF_SELECTS: 1, CONF_EVENTS: 1}

HINTS = {CONF_NUMBERS: ("BOX", "SLIDER"), CONF_TEXTS: ("PASSWORD",)}  # the modes that take a hint
HINTS_SIZE = 8  # what is in front of all hints

# Only these have no value until something measures it
READING_LISTS = (CONF_SENSORS, CONF_BINARY_SENSORS, CONF_TEXT_SENSORS)

# What a config for Wi-Fi has and a device can't use
RADIO_USERS = ("wifi", "espnow")
NETWORKS = ("ethernet", "openthread")
NETWORK_USERS = (
    *("api", "ota", "mqtt", "web_server", "captive_portal", "http_request", "improv_serial"),
    *("bluetooth_proxy", "safe_mode"),
)
NETWORK_PLATFORMS = {
    "sensor": ("homeassistant", "wifi_signal"),
    "binary_sensor": ("homeassistant", "status"),
    "text_sensor": ("homeassistant", "wifi_info"),
    "time": ("homeassistant", "sntp"),
    "button": ("safe_mode",),
    "switch": ("safe_mode",),
}


def _in_config_for_wifi(raw_config: ConfigType) -> list[str]:
    """Return what has to go, as somebody finds it in the YAML."""
    unusable = RADIO_USERS
    if not any(network in raw_config for network in NETWORKS):
        unusable += NETWORK_USERS
    found = [name for name in unusable if name in raw_config]
    if unusable == RADIO_USERS:
        return found
    for domain, platforms in NETWORK_PLATFORMS.items():
        entries = raw_config.get(domain) or []
        for entry in entries if isinstance(entries, list) else [entries]:
            platform = entry.get(CONF_PLATFORM) if isinstance(entry, dict) else None
            if platform in platforms and (name := f"{domain}.{platform}") not in found:
                found.append(name)
    return found


def AUTO_LOAD() -> list[str]:
    """Return what this component needs, and for a config that it refuses, what the rest needs.

    ESPHome looks for missing components first and stops there. It would only say that something
    such as "api" requires "network", and not that it has to go.
    """
    if _in_config_for_wifi(CORE.raw_config or {}):
        return ["json", "network", "wifi", "api", "ota"]
    return ["json"]


def _no_network(config: ConfigType) -> ConfigType:
    """Refuse a config that is still for Wi-Fi, with everything that has to go at once."""
    if found := _in_config_for_wifi(CORE.raw_config or {}):
        *others, last = (f"'{name}'" for name in found)
        names = f"{', '.join(others)} and {last}" if others else last
        raise cv.Invalid(
            f"espnow2mqtt_device uses the radio itself and has no network, so remove {names}. The "
            "device reaches Home Assistant through the bridge. What to use instead: "
            "https://shakogegia.github.io/espnow2mqtt/esphome#change"
        )
    return config


def _key(value: Any) -> str:
    value = cv.string_strict(value)
    if not KEY_PATTERN.fullmatch(value) or value.startswith(RESERVED_PREFIX):
        raise cv.Invalid(
            f"'{value}' can't be a key. Use 1 to 32 characters from a-z, 0-9 and _, "
            f"and don't start with {RESERVED_PREFIX}"
        )
    return value


def _add_key(config: ConfigType) -> ConfigType:
    if CONF_KEY in config:
        return config
    try:
        return {**config, CONF_KEY: _key(config[CONF_ID].id.lower())}
    except cv.Invalid as err:
        raise cv.Invalid(f"{err}. Give this entity another one with 'key:'") from err


def _entity_schema(name: str, entity_class: MockObj) -> cv.Schema:
    return cv.maybe_simple_value(
        {
            cv.Required(CONF_ID): cv.use_id(entity_class),
            cv.Optional(CONF_KEY): _key,
            **({cv.Optional(CONF_OPTIONAL): cv.boolean} if name in READING_LISTS else {}),
        },
        _add_key,
        key=CONF_ID,
    )


def _short_text(value: Any) -> str:
    value = cv.string_strict(value)
    if not 0 < len(value.encode()) <= MAX_STRING:
        raise cv.Invalid(f"This text must have 1 to {MAX_STRING} bytes")
    return value


def _own_entity_schema(entity_class: MockObj, more: dict[Any, Any]) -> cv.Schema:
    """Return the schema of an entity that ESPHome doesn't have, so that this component makes it."""
    return cv.All(
        cv.Schema(
            {
                cv.Required(CONF_ID): cv.declare_id(entity_class),
                cv.Required(CONF_NAME): _short_text,
                cv.Optional(CONF_KEY): _key,
                cv.Optional(CONF_ICON, default=""): cv.icon,
                **more,
            }
        ),
        _add_key,
    )


def _tone(value: Any) -> str:
    value = _short_text(value)
    if value.isdigit():
        raise cv.Invalid(f"'{value}' can't be a tone, because Home Assistant takes it for a number")
    return value


def _trigger(trigger_class: MockObj) -> cv.Schema:
    return automation.validate_automation(
        {cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(trigger_class)}, single=True
    )


SIREN_SCHEMA = _own_entity_schema(
    Siren,
    {
        cv.Optional(CONF_TONES, default=[]): cv.ensure_list(_tone),
        cv.Optional(CONF_VOLUME, default=False): cv.boolean,
        cv.Required(CONF_TURN_ON_ACTION): _trigger(SirenOnTrigger),
        cv.Required(CONF_TURN_OFF_ACTION): _trigger(automation.Trigger.template()),
    },
)

# What a robot can do: the actions here, and the names in the library
MOWER_TASKS = {
    CONF_START_ACTION: "start",
    CONF_PAUSE_ACTION: "pause",
    CONF_STOP_ACTION: "stop",
    CONF_DOCK_ACTION: "dock",
}
VACUUM_TASKS = {
    **MOWER_TASKS,
    CONF_CLEAN_SPOT_ACTION: "clean_spot",
    CONF_LOCATE_ACTION: "locate",
}


def _fan_speed(value: Any) -> str:
    value = _short_text(value)
    if value.lower() in VACUUM_TASKS.values() and value.isupper():
        raise cv.Invalid(f"'{value}' can't be a fan speed, because it is a command for the robot")
    return value


def _tasks(tasks: dict[str, str]) -> dict[Any, Any]:
    return {cv.Optional(task): _trigger(automation.Trigger.template()) for task in tasks}


VACUUM_SCHEMA = cv.All(
    _own_entity_schema(
        Vacuum,
        {
            **_tasks(VACUUM_TASKS),
            cv.Inclusive(CONF_FAN_SPEEDS, "fan_speeds and fan_speed_action"): cv.All(
                cv.ensure_list(_fan_speed), cv.Length(min=1)
            ),
            cv.Inclusive(CONF_FAN_SPEED_ACTION, "fan_speeds and fan_speed_action"): _trigger(StateTrigger),
        },
    ),
    cv.has_at_least_one_key(*VACUUM_TASKS),
)

LAWN_MOWER_SCHEMA = cv.All(
    _own_entity_schema(LawnMower, _tasks(MOWER_TASKS)), cv.has_at_least_one_key(*MOWER_TASKS)
)

HUMIDIFIER_SCHEMA = _own_entity_schema(
    Humidifier,
    {
        cv.Optional(CONF_DEVICE_CLASS, default="humidifier"): cv.one_of(
            "humidifier", "dehumidifier", lower=True
        ),
        cv.Required(CONF_SWITCH): cv.use_id(switch.Switch),
        cv.Required(CONF_TARGET_HUMIDITY): cv.use_id(number.Number),
        cv.Optional(CONF_HUMIDITY): cv.use_id(sensor.Sensor),
        cv.Optional(CONF_MODE): cv.use_id(select.Select),
        cv.Optional(CONF_RUNNING): cv.use_id(binary_sensor.BinarySensor),
    },
)

INFRARED_SCHEMA = cv.All(
    _own_entity_schema(
        Infrared,
        {
            cv.Optional(CONF_TRANSMITTER): cv.use_id(remote_base.RemoteTransmitterBase),
            cv.Optional(CONF_RECEIVER): cv.use_id(remote_base.RemoteReceiverBase),
        },
    ),
    cv.has_exactly_one_key(CONF_TRANSMITTER, CONF_RECEIVER),
)

MESSAGE_SCHEMA = _own_entity_schema(
    Notifier, {cv.Required(CONF_ON_MESSAGE): _trigger(StateTrigger)}
)

PRESENCE_SCHEMA = _own_entity_schema(
    Presence,
    {
        cv.Optional(CONF_AWAY_AFTER, default="10min"): cv.All(
            cv.positive_time_period_seconds,
            cv.Range(min=cv.TimePeriod(seconds=10), max=cv.TimePeriod(days=7)),
        ),
    },
)

# After the others, so that these keep their numbers here, too
OWN_ENTITY_LISTS = {
    CONF_HUMIDIFIERS: HUMIDIFIER_SCHEMA,
    CONF_SIRENS: SIREN_SCHEMA,
    CONF_INFRARED: INFRARED_SCHEMA,
    CONF_MESSAGES: MESSAGE_SCHEMA,
    CONF_PRESENCE: PRESENCE_SCHEMA,
    CONF_VACUUMS: VACUUM_SCHEMA,
    CONF_LAWN_MOWERS: LAWN_MOWER_SCHEMA,
}


def _all_entities(value: Any) -> Iterator[ConfigType]:
    """Yield every entity of a configuration, also those in a sensor's."""
    if isinstance(value, list):
        for item in value:
            yield from _all_entities(item)
    elif isinstance(value, dict):
        id_ = value.get(CONF_ID)
        if (
            isinstance(id_, ID)
            and id_.is_declaration
            and isinstance(id_.type, MockObjClass)
            and id_.type.inherits_from(cg.EntityBase)
        ):
            yield value
        for item in value.values():
            yield from _all_entities(item)


def _is_shown(entity: ConfigType) -> bool:
    # ESPHome makes an entity without a name internal
    return CONF_NAME in entity and not entity.get(CONF_INTERNAL)


def _kind(entity: ConfigType) -> str | None:
    """Return the list that an entity belongs in, if there is one."""
    kinds = (name for name, kind in ENTITY_LISTS.items() if entity[CONF_ID].type.inherits_from(kind))
    return next(kinds, None)


def _has_action(value: Any, *actions: str) -> bool:
    """Return if an automation in the configuration has one of our actions."""
    if isinstance(value, list):
        return any(_has_action(item, *actions) for item in value)
    return isinstance(value, dict) and any(
        name in [f"{DOMAIN}.{action}" for action in actions] or _has_action(item, *actions)
        for name, item in value.items()
    )


def _others(full_config: ConfigType) -> list[ConfigType]:
    return [
        entity
        for name, component in full_config.items()
        if name != DOMAIN
        for entity in _all_entities(component)
        if _is_shown(entity)
    ]


def _is_automatic(config: ConfigType) -> bool:
    return not _entities(config)


def _loses_letters(name: str, key: str) -> bool:
    """Return if a name is in another alphabet, so that its key doesn't say what it is."""
    # A single one is often part of a unit, such as µg
    lost = sum(
        char.isalpha() and not unicodedata.name(char, "").startswith("LATIN") for char in name
    )
    return lost > 1 or not key.strip("_") or (lost > 0 and not re.search("[a-z]", key))


def _full_name(entity: ConfigType, full_config: ConfigType) -> str:
    """Return the name with that of its sub-device, as describe() makes it."""
    name = entity.get(CONF_NAME) or ""
    if CONF_DEVICE_ID not in entity:
        return name
    devices = {device[CONF_ID].id: device for device in full_config[CONF_ESPHOME][CONF_DEVICES]}
    return f"{devices[entity[CONF_DEVICE_ID].id][CONF_NAME]} {name}".strip()


def _without_prefix(key: str) -> str:
    return re.sub(f"^({RESERVED_PREFIX})+", "", key)


def _automatic_key(entity: ConfigType, name: str, taken: set[str]) -> str:
    # An id that ESPHome made up changes with the order in the file
    id_ = entity[CONF_ID]
    text = id_.id.lower() if id_.is_manual else slugify(name)
    key = _without_prefix(re.sub(r"[^a-z0-9_]", "", text))[:MAX_KEY]
    if name and not id_.is_manual and _loses_letters(name, key):
        # Several names could end as the same key, and its number would depend on their order
        end = f"{zlib.crc32(name.encode()):08x}"
        start = _without_prefix(key[: MAX_KEY - len(end) - 1].strip("_"))
        key = f"{start}_{end}".removeprefix("_")
    key = key or "main"
    others = (f"{key[: MAX_KEY - 3]}_{number}" for number in count(2))
    return next(free for free in chain([key], others) if free not in taken)


def _as_infrared(entity: ConfigType) -> ConfigType | None:
    """Return what ESPHome's own infrared entity sends or hears with, as an entry of 'infrared'.

    ESPHome made the entity for its API. The one of this component uses the same transmitter or
    receiver, and the bridge knows it.
    """
    if not entity[CONF_ID].type.inherits_from(EsphomeInfrared) or entity.get(CONF_FREQUENCY):
        return None  # With a frequency, it is a radio
    if CONF_REMOTE_TRANSMITTER_ID in entity:
        return {CONF_TRANSMITTER: entity[CONF_REMOTE_TRANSMITTER_ID]}
    if CONF_REMOTE_RECEIVER_ID in entity:
        return {CONF_RECEIVER: entity[CONF_REMOTE_RECEIVER_ID]}
    return None  # Another platform than ir_rf_proxy


def _own_keys(config: ConfigType, full_config: ConfigType) -> set[str]:
    """Return the keys of what the device adds to the entities of the user."""
    keys = {TAG_SCANNER} if _has_action(full_config, "tag_scanned") else set()
    return keys | ({CONF_LIVE_LOG} if config[CONF_LIVE_LOG] else set())


def _with_all_entities(config: ConfigType, full_config: ConfigType) -> ConfigType:
    """Fill the lists with everything that has a name, because the user made none."""
    lists: ConfigType = {name: [] for name in (*ENTITY_LISTS, CONF_INFRARED)}
    keys = _own_keys(config, full_config) | {action[CONF_ACTION] for action in config[CONF_ACTIONS]}
    for entity in _others(full_config):
        name = _full_name(entity, full_config)
        if kind := _kind(entity):
            key = _automatic_key(entity, name, keys)
            keys.add(key)
            lists[kind].append({CONF_ID: entity[CONF_ID], CONF_KEY: key})
        elif remote := _as_infrared(entity):
            key = _automatic_key(entity, name, keys)
            keys.add(key)
            own = ID(f"{entity[CONF_ID].id}_through_the_bridge", is_declaration=True, type=Infrared)
            # A longer name is cut on the way, as that of every entity
            name = (name or _title(entity)).encode()[:MAX_STRING].decode(errors="ignore")
            icon = entity.get(CONF_ICON, "")
            lists[CONF_INFRARED].append(
                {CONF_ID: own, CONF_NAME: name, CONF_KEY: key, CONF_ICON: icon, **remote}
            )
    return _check_entities({**config, **lists})


# The entities of the platform espnow2mqtt_device that follow a state of Home Assistant
STATE_PLATFORMS = ("sensor", "binary_sensor", "text_sensor", "switch", "number", "select", "text")
TIME_PATH = "bridge.time"  # kTimePath


def _watched_paths(config: ConfigType, full_config: ConfigType) -> list[str]:
    """Return what the device asks the bridge for, each path once."""
    watched = list(config[CONF_WATCH])
    for domain in STATE_PLATFORMS:
        watched += [e for e in full_config.get(domain, []) if e.get(CONF_PLATFORM) == DOMAIN]
    paths = [
        f"{watch[CONF_ENTITY_ID]}#{watch[CONF_ATTRIBUTE]}" if CONF_ATTRIBUTE in watch else watch[CONF_ENTITY_ID]
        for watch in watched
    ]
    if any(clock.get(CONF_PLATFORM) == DOMAIN for clock in full_config.get("time", [])):
        paths.append(TIME_PATH)
    return list(dict.fromkeys(paths))


def _check_watched(config: ConfigType, full_config: ConfigType) -> None:
    paths = _watched_paths(config, full_config)
    if (size := sum(1 + len(path) for path in paths)) > MAX_WATCHED:
        raise cv.Invalid(
            f"The device reads {len(paths)} states of Home Assistant, and their names take {size} "
            f"bytes. It names all of them in one packet, which has room for {MAX_WATCHED}. Read "
            "fewer states, or let Home Assistant put several into one template sensor"
        )


def _title(entity: ConfigType) -> str:
    return entity[CONF_NAME] or CORE.friendly_name or CORE.name


def _warn_about_the_rest(config: ConfigType, full_config: ConfigType) -> None:
    """Say which entities the user may miss in Home Assistant."""
    listed = {entity[CONF_ID].id for _, _, entity in _entities(config)}
    others = [e for e in _others(full_config) if e[CONF_ID].id not in listed]
    missing = [f"'{_title(e)}' to '{kind}'" for e in others if (kind := _kind(e))]
    # ESPHome's own infrared is in the list when its transmitter or receiver is
    used = {
        entity[part].id
        for entity in config[CONF_INFRARED]
        for part in (CONF_TRANSMITTER, CONF_RECEIVER)
        if part in entity
    }
    for entity in others:
        for part, id_ in (_as_infrared(entity) or {}).items():
            if id_.id not in used:
                missing.append(f"the {part} of '{_title(entity)}' to '{CONF_INFRARED}'")
    if missing:
        _LOGGER.warning(
            "Home Assistant gets only the entities in the lists of espnow2mqtt_device. "
            "To show the others, add %s. If you don't need them there, give them 'internal: true'",
            ", ".join(missing),
        )
    if unknown := [f"'{_title(e)}'" for e in others if _kind(e) is None and not _as_infrared(e)]:
        _LOGGER.warning(
            "espnow2mqtt_device can't show this kind of entity in Home Assistant: %s",
            ", ".join(unknown),
        )
    presses = any(e.get(CONF_PLATFORM) == DOMAIN for e in full_config.get("button", []))
    acts = _has_action(full_config, "call", "tag_scanned") or presses
    reads = any(path != TIME_PATH for path in _watched_paths(config, full_config))
    does_more = config[CONF_RELAY] or reads or config[CONF_ACTIONS] or acts
    if not listed and not others and not does_more:
        _LOGGER.warning(
            "Nothing on this device has a 'name', so Home Assistant only shows how well it is connected. "
            "Give a 'name' to each sensor, switch or the like that you want to see there"
        )


def _entities(config: ConfigType) -> list[tuple[str, int, ConfigType]]:
    return [
        (name, index, entity)
        for name in (*ENTITY_LISTS, *OWN_ENTITY_LISTS)
        for index, entity in enumerate(config[name])
    ]


def _check_entities(config: ConfigType) -> ConfigType:
    entities = _entities(config)
    # An action takes the place of an entity, though Home Assistant shows none for it
    actions = config[CONF_ACTIONS]
    if (count := len(entities) + len(actions)) > MAX_ENTITIES:
        what = "entities and actions" if actions else "entities"
        raise cv.Invalid(f"A device can have {MAX_ENTITIES} {what}, not {count}")
    if sum(entity.get(CONF_OPTIONAL, False) for _, _, entity in entities) > MAX_OPTIONAL:
        raise cv.Invalid(f"A device can have {MAX_OPTIONAL} optional entities")
    if len(config[CONF_PRESENCE]) > 1:
        raise cv.Invalid("A device can only be in one place", path=[CONF_PRESENCE, 1])
    seen: set[str] = set()
    for name, index, entity in entities:
        if (key := entity[CONF_KEY]) in seen:
            raise cv.Invalid(f"Two entities have the key '{key}'", path=[name, index])
        seen.add(key)
    for index, action in enumerate(actions):
        if (key := action[CONF_ACTION]) in seen:
            raise cv.Invalid(
                f"'{key}' is the key of an entity or the name of another action already",
                path=[CONF_ACTIONS, index, CONF_ACTION],
            )
        seen.add(key)
    return config


def _wire_size(text: Any) -> int:
    """Return how many bytes a text takes, with its length in front of it."""
    cut = str(text or "").encode()[:MAX_STRING].decode(errors="ignore")
    return 1 + len(cut.encode())


def _description_size(config: ConfigType, full_config: ConfigType) -> int:
    """Return how many bytes the device needs at least to describe itself, as encode() does it.

    What a light and the like can do is missing, because only the device knows that.
    """
    configs = {entity[CONF_ID].id: entity for entity in _all_entities(full_config)}
    size = HEADER_SIZE + _wire_size(CORE.friendly_name or CORE.name)
    for key in _own_keys(config, full_config):
        size += 3 + _wire_size(key) + _wire_size(OWN_ENTITIES[key])
    hints = 0
    for name, _, listed in _entities(config):
        if listed.get(CONF_OPTIONAL):
            continue
        entity = {**configs.get(listed[CONF_ID].id, {}), **listed}
        size += 3 + _wire_size(entity[CONF_KEY]) + _wire_size(_full_name(entity, full_config))
        size += sum(_wire_size(entity[field]) for field in DESCRIBED if entity.get(field))
        size += FIXED_SIZES.get(name, 0)
        size += sum(_wire_size(choice) for choice in entity.get(CHOICES.get(name), ()))
        hints += bool(
            entity.get(CONF_DISABLED_BY_DEFAULT)
            or str(entity.get(CONF_MODE)) in HINTS.get(name, ())
            or (name == CONF_SWITCHES and entity.get(CONF_ASSUMED_STATE))
        )
    for action in config[CONF_ACTIONS]:
        # The name of an action is its key
        size += 3 + 2 * _wire_size(action[CONF_ACTION]) + 1
        size += sum(_wire_size(f"{name}:{kind}") for name, kind in action[CONF_VARIABLES].items())
    return size + (HINTS_SIZE + 2 * hints if hints else 0)


def _check_choices(config: ConfigType, full_config: ConfigType) -> None:
    configs = {entity[CONF_ID].id: entity for entity in _all_entities(full_config)}
    for name, index, listed in _entities(config):
        entity = {**configs.get(listed[CONF_ID].id, {}), **listed}
        if (count := len(entity.get(CHOICES.get(name), ()))) > MAX_CHOICES:
            raise cv.Invalid(
                f"'{_title(entity)}' has {count} options, but a device can send only {MAX_CHOICES}. "
                "Use fewer, or give it 'internal: true' if you don't need it in Home Assistant",
                path=[name, index],
            )


def _pairing_code(value: Any) -> str:
    value = cv.string_strict(value)
    if not 0 < len(value.encode()) <= MAX_PAIRING_CODE:
        raise cv.Invalid(f"The pairing code must have 1 to {MAX_PAIRING_CODE} bytes")
    if len(value) < SAFE_PAIRING_CODE:
        _LOGGER.warning(
            "The pairing code is short, so an attacker could guess it. Use %d random digits or more",
            SAFE_PAIRING_CODE,
        )
    return value


def _dotted_name(value: Any) -> str:
    value = cv.string_strict(value)
    parts = value.split(".")
    if len(parts) != 2 or not all(NAME_PATTERN.fullmatch(part) for part in parts):
        raise cv.Invalid(f"'{value}' must look like light.desk, in lowercase")
    return value


def _attribute(value: Any) -> str:
    value = cv.string_strict(value)
    if not NAME_PATTERN.fullmatch(value) or value == "state":
        raise cv.Invalid(
            f"'{value}' can't be watched. An attribute has only a-z, 0-9 and _, "
            "and the state itself needs no attribute"
        )
    return value


def _product(value: Any) -> str:
    value = cv.string_strict(value)
    if not KEY_PATTERN.fullmatch(value):
        raise cv.Invalid(f"'{value}' can't be a product. Use 1 to 32 characters from a-z, 0-9 and _")
    return value


def _version(value: Any) -> str:
    value = cv.string_strict(value)  # YAML reads 1.10 as the number 1.1
    if len(value.encode()) > MAX_VERSION:
        raise cv.Invalid(f"The version can have at most {MAX_VERSION} bytes")
    return value


def _public_key(value: Any) -> str:
    value = cv.string_strict(value)
    try:
        key = base64.b64decode(value, validate=True)
    except binascii.Error:
        key = b""
    if len(key) != PUBLIC_KEY_SIZE or key[0] != 4 or base64.b64encode(key).decode() != value:
        raise cv.Invalid(
            "This is not a public key. The device's page under ESP-NOW in Home Assistant has "
            "yours, or: tools/ota.py key"
        )
    return value


UPDATES_SCHEMA = cv.Schema(
    {
        cv.Optional(CONF_PRODUCT): _product,  # the name of the device
        cv.Optional(CONF_BUILD): cv.int_range(min=1, max=0xFFFFFFFF),  # the time of the build
        cv.Optional(CONF_VERSION, default=""): _version,
        cv.Required(CONF_PUBLIC_KEY): _public_key,
        cv.Optional(CONF_ACCEPT_RISK, default=False): cv.boolean,
    }
)

RISK = (
    "An ESP8266 can't go back to its old firmware. If the new one doesn't work, or the power fails "
    "while it is installed, the device stays dead until you connect it to a computer over USB"
)


def _accept_risk(updates: ConfigType) -> ConfigType:
    """Refuse updates on a chip without a way back, until the user has read what can happen."""
    if CORE.is_esp8266 and not updates[CONF_ACCEPT_RISK]:
        raise cv.Invalid(
            f"{RISK}. To use updates over ESP-NOW anyway, add '{CONF_ACCEPT_RISK}: true' below "
            f"'{CONF_UPDATES}'. More on https://shakogegia.github.io/espnow2mqtt/updates#esp8266"
        )
    return updates


WATCH_SCHEMA = cv.Schema(
    {
        cv.Required(CONF_ENTITY_ID): _dotted_name,
        cv.Optional(CONF_ATTRIBUTE): _attribute,
        cv.Required(CONF_ON_VALUE): automation.validate_automation(
            {cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(StateTrigger)}, single=True
        ),
    }
)

# What Home Assistant can give an action, as under `api:`. A list can't come through the bridge
ACTION_TYPES = {"bool": cg.bool_, "int": cg.int32, "float": cg.float_, "string": cg.std_string}


def _action_variables(value: Any) -> dict[str, str]:
    value = cv.Schema({cv.validate_id_name: cv.one_of(*ACTION_TYPES, lower=True)})(value)
    if len(value) > MAX_ACTION_VALUES:
        raise cv.Invalid(f"An action can have {MAX_ACTION_VALUES} variables, not {len(value)}")
    for name, kind in value.items():
        # The device names each one to the bridge as name:type
        if len(f"{name}:{kind}") > MAX_STRING:
            raise cv.Invalid(f"The name '{name}' is too long", path=[name])
    return value


ACTIONS_SCHEMA = automation.validate_automation(
    {
        cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(ActionTrigger),
        cv.Required(CONF_ACTION): _key,
        cv.Optional(CONF_VARIABLES, default={}): _action_variables,
    }
)

CONNECTION_AUTOMATION = automation.validate_automation(
    {cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(automation.Trigger.template())}, single=True
)


def _chip_with_wifi(config: ConfigType) -> ConfigType:
    if CORE.is_esp8266:
        return config
    return only_on_variant(unsupported=list(NO_WIFI_VARIANTS), msg_prefix="ESP-NOW")(config)


CONFIG_SCHEMA = cv.All(
    _no_network,
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(Espnow2MqttDevice),
            cv.Optional(CONF_PAIRING_CODE): cv.sensitive(_pairing_code),
            cv.Optional(CONF_EXPIRE_AFTER): cv.All(
                cv.positive_time_period_seconds,
                cv.Range(min=cv.TimePeriod(seconds=1), max=cv.TimePeriod(seconds=65535)),
            ),
            **{
                cv.Optional(name, default=[]): cv.ensure_list(_entity_schema(name, entity_class))
                for name, entity_class in ENTITY_LISTS.items()
            },
            **{
                cv.Optional(name, default=[]): cv.ensure_list(schema)
                for name, schema in OWN_ENTITY_LISTS.items()
            },
            cv.Optional(CONF_RELAY, default=False): cv.boolean,
            cv.Optional(CONF_RELAY_SWITCH): cv.use_id(switch.Switch),
            cv.Optional(CONF_UPDATES): cv.All(UPDATES_SCHEMA, _accept_risk),
            cv.Optional(CONF_WATCH, default=[]): cv.ensure_list(WATCH_SCHEMA),
            cv.Optional(CONF_ACTIONS, default=[]): ACTIONS_SCHEMA,
            cv.OnlyWith(CONF_DEEP_SLEEP_ID, "deep_sleep"): cv.use_id(DeepSleepComponent),
            cv.Optional(CONF_SLEEP_WHEN_DELIVERED, default=False): cv.boolean,
            cv.Optional(CONF_SEND_WARNINGS, default=True): cv.boolean,
            cv.Optional(CONF_LIVE_LOG, default=False): cv.boolean,
            cv.Optional(CONF_SLEEP_SWITCH): cv.use_id(switch.Switch),
            cv.Optional(CONF_ON_CONNECT): CONNECTION_AUTOMATION,
            cv.Optional(CONF_ON_DISCONNECT): CONNECTION_AUTOMATION,
        }
    ).extend(cv.COMPONENT_SCHEMA),
    _check_entities,
    cv.only_on([PLATFORM_ESP32, PLATFORM_ESP8266]),
    _chip_with_wifi,
)


def _opens_a_door(config: ConfigType, full_config: ConfigType) -> bool:
    doors = [
        cover[CONF_ID]
        for cover in full_config.get("cover", [])
        if cover.get(CONF_DEVICE_CLASS) in DOORS
    ]
    return bool(config[CONF_LOCKS]) or any(entity[CONF_ID] in doors for entity in config[CONF_COVERS])


def _warn_about_analog_pins(config: ConfigType, full_config: ConfigType) -> None:
    """Name the pins that some chips can't measure while the radio is on."""
    # With this option, the radio starts after the readings
    if config[CONF_SLEEP_WHEN_DELIVERED] or not CORE.is_esp32:
        return
    shared = ESP32_VARIANT_ADC2_PIN_TO_CHANNEL.get(get_esp32_variant(), {})
    for entry in full_config.get("sensor", []):
        pin = entry.get(CONF_PIN) if entry.get(CONF_PLATFORM) == "adc" else None
        if isinstance(pin, dict) and pin.get(CONF_NUMBER) in shared:
            _LOGGER.warning(
                "The 'adc' sensor on GPIO%s can fail, because this chip measures that pin with "
                "a part that the radio needs. See 'Pins' on "
                "https://shakogegia.github.io/espnow2mqtt/boards#pins for the pins that work",
                pin[CONF_NUMBER],
            )


def _product_of(updates: ConfigType) -> str:
    return updates.get(CONF_PRODUCT) or CORE.name.replace("-", "_")


def _final_validate(config: ConfigType) -> ConfigType:
    full_config = fv.full_config.get()
    if _is_automatic(config):
        config = _with_all_entities(config, full_config)
    own = _own_keys(config, full_config)
    for name, index, entity in _entities(config):
        if (key := entity[CONF_KEY]) in own:
            raise cv.Invalid(
                f"The device has an entity '{OWN_ENTITIES[key]}' with the key '{key}' already. "
                "Give this one another key with 'key:'",
                path=[name, index],
            )
    actions = config[CONF_ACTIONS]
    for index, action in enumerate(actions):
        if (key := action[CONF_ACTION]) in own:
            raise cv.Invalid(
                f"The device has an entity '{OWN_ENTITIES[key]}' with the key '{key}' already. "
                "Give this action another name",
                path=[CONF_ACTIONS, index, CONF_ACTION],
            )
    if (total := len(_entities(config)) + len(actions) + len(own)) > MAX_ENTITIES:
        what = "entities and actions" if actions else "entities"
        raise cv.Invalid(
            f"A device can have {MAX_ENTITIES} {what}, not {total}. "
            f"It adds {len(own)} by itself: {', '.join(OWN_ENTITIES[key] for key in sorted(own))}"
        )
    _warn_about_the_rest(config, full_config)
    _check_watched(config, full_config)
    _check_choices(config, full_config)
    if (size := _description_size(config, full_config)) > MAX_DESCRIPTION:
        raise cv.Invalid(
            f"The names, units and so on of {len(_entities(config))} entities take {size} bytes or "
            f"more, but a bridge keeps only {MAX_DESCRIPTION} for each device. Give 'internal: true' "
            "to entities that you don't need in Home Assistant, or use shorter names and ids"
        )
    if size > OLD_MAX_DESCRIPTION:
        _LOGGER.warning(
            "This device has so many entities that it needs a bridge with version 0.33.0 or later. "
            "An older one doesn't show it in Home Assistant, so update the bridge first"
        )

    if CONF_PAIRING_CODE not in config and _opens_a_door(config, full_config):
        _LOGGER.warning(
            "This device can open a door and has no 'pairing_code'. Until it is paired, and after "
            "'Forget device', any bridge near it can pair with it and open the door. A code "
            "changes nothing for a device that is already paired"
        )

    if CONF_PAIRING_CODE not in config and config[CONF_ALARM_CONTROL_PANELS]:
        _LOGGER.warning(
            "This device has an alarm and no 'pairing_code'. Until it is paired, and after 'Forget "
            "device', any bridge near it can pair with it, see the alarm and use it"
        )

    _warn_about_analog_pins(config, full_config)

    if CONF_UPDATES in config:
        with cv.prepend_path([CONF_UPDATES, CONF_PRODUCT]):
            _product(_product_of(config[CONF_UPDATES]))
        if CORE.is_esp8266:
            _LOGGER.warning(
                "%s. Try each new firmware on a device within reach first%s",
                RISK,
                ", and don't update with a weak battery" if CONF_DEEP_SLEEP_ID in config else "",
            )

    for presence in config[CONF_PRESENCE]:
        sleeps = full_config.get("deep_sleep", {}).get(CONF_SLEEP_DURATION)
        if sleeps and sleeps.total_seconds * 2 > presence[CONF_AWAY_AFTER].total_seconds:
            _LOGGER.warning(
                "The device sleeps for %s, so 'away_after: %s' says that it is away as soon as one "
                "packet gets lost. Make it at least two times as long",
                sleeps,
                presence[CONF_AWAY_AFTER],
            )

    if config[CONF_LIVE_LOG]:
        if "logger" not in full_config:
            raise cv.Invalid("A live log needs ESPHome's 'logger'", path=[CONF_LIVE_LOG])
        if CONF_DEEP_SLEEP_ID in config and CONF_SLEEP_SWITCH not in config:
            raise cv.Invalid(
                "Only a device that is always on has a live log, so with 'deep_sleep' it also "
                "needs a 'sleep_switch'",
                path=[CONF_LIVE_LOG],
            )
    if config[CONF_RELAY] and CONF_DEEP_SLEEP_ID in config:
        raise cv.Invalid(
            "A relay must always be on, so it can't have 'deep_sleep'", path=[CONF_RELAY]
        )
    if CONF_RELAY_SWITCH in config:
        if config[CONF_RELAY]:
            raise cv.Invalid(
                "With 'relay: true' the device is always a relay. Remove one of the two",
                path=[CONF_RELAY_SWITCH],
            )
        if CONF_DEEP_SLEEP_ID in config and CONF_SLEEP_SWITCH not in config:
            raise cv.Invalid(
                "A relay must always be on, so with 'deep_sleep' it also needs a 'sleep_switch'",
                path=[CONF_RELAY_SWITCH],
            )

    sleep = full_config.get("deep_sleep", {}).get(CONF_SLEEP_DURATION)
    expire_after = config.get(CONF_EXPIRE_AFTER)
    if sleep and expire_after and expire_after.total_seconds < 2 * sleep.total_seconds:
        _LOGGER.warning(
            "'expire_after' is %s and the device sleeps for %s. One late or lost report then makes "
            "its sensors unavailable. Set 'expire_after' to at least two or three times the sleep",
            expire_after,
            sleep,
        )

    if CONF_SLEEP_SWITCH in config and CONF_DEEP_SLEEP_ID not in config:
        raise cv.Invalid("This needs the 'deep_sleep' component", path=[CONF_SLEEP_SWITCH])

    if config[CONF_SLEEP_WHEN_DELIVERED]:
        path = [CONF_SLEEP_WHEN_DELIVERED]
        if CONF_DEEP_SLEEP_ID not in config:
            raise cv.Invalid("This needs the 'deep_sleep' component", path=path)
        if CONF_RUN_DURATION not in full_config["deep_sleep"]:
            raise cv.Invalid(
                "This needs a 'run_duration' under 'deep_sleep', or a sensor that fails "
                "keeps the device awake",
                path=path,
            )
    return config


FINAL_VALIDATE_SCHEMA = _final_validate


def _add_rollback() -> None:
    require_mbedtls_ecp()  # to check the signature
    # ESPHome keeps every firmware that starts, but this one first has to reach the bridge.
    # The names are the same as with ESPHome's own enable_ota_rollback, which is only for 'ota'
    cg.add_define("USE_OTA_ROLLBACK")
    if idf_version() >= cv.Version(6, 2, 0):
        add_idf_sdkconfig_option("CONFIG_BOOTLOADER_APP_ROLLBACK", True)
        add_idf_sdkconfig_option("CONFIG_BOOTLOADER_APP_ROLLBACK_CONFIRM_BY_APP", True)
    else:
        add_idf_sdkconfig_option("CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE", True)


def _add_updates(var: MockObj, updates: ConfigType) -> None:
    if CORE.is_esp32:
        _add_rollback()
    # Not in the schema, because ESPHome can keep a checked configuration for later
    build = updates.get(CONF_BUILD) or int(time.time())
    # Home Assistant and tools/ota.py find this in the binary
    fields = ", ".join(
        str(cg.safe_exp(value))
        for value in (
            "e2m-firmware-1",
            _product_of(updates),
            updates[CONF_VERSION],
            updates[CONF_PUBLIC_KEY],
        )
    )
    cg.add_global(
        cg.RawStatement(
            f"static const e2m::Updates espnow2mqtt_updates = {{{fields}, {build}u}};"
        )
    )
    cg.add(var.set_updates(cg.RawExpression("&espnow2mqtt_updates")))


async def _add_siren(config: ConfigType) -> None:
    var = cg.new_Pvariable(config[CONF_ID], config[CONF_NAME], config[CONF_ICON])
    await cg.register_component(var, config)
    for tone in config[CONF_TONES]:
        cg.add(var.add_tone(tone))
    cg.add(var.set_has_volume(config[CONF_VOLUME]))
    turn_on = cg.new_Pvariable(config[CONF_TURN_ON_ACTION][CONF_TRIGGER_ID])
    await automation.build_automation(
        turn_on, [(cg.std_string, "tone"), (cg.float_, "volume")], config[CONF_TURN_ON_ACTION]
    )
    turn_off = cg.new_Pvariable(config[CONF_TURN_OFF_ACTION][CONF_TRIGGER_ID])
    await automation.build_automation(turn_off, [], config[CONF_TURN_OFF_ACTION])
    cg.add(var.set_triggers(turn_on, turn_off))


async def _add_robot(config: ConfigType, tasks: dict[str, str]) -> MockObj:
    var = cg.new_Pvariable(config[CONF_ID], config[CONF_NAME], config[CONF_ICON])
    for action, task in tasks.items():
        if action in config:
            trigger = cg.new_Pvariable(config[action][CONF_TRIGGER_ID])
            await automation.build_automation(trigger, [], config[action])
            cg.add(var.add_task(task, trigger))
    return var


async def _add_vacuum(config: ConfigType) -> None:
    var = await _add_robot(config, VACUUM_TASKS)
    if CONF_FAN_SPEEDS in config:
        for speed in config[CONF_FAN_SPEEDS]:
            cg.add(var.add_fan_speed(speed))
        action = config[CONF_FAN_SPEED_ACTION]
        trigger = cg.new_Pvariable(action[CONF_TRIGGER_ID])
        await automation.build_automation(trigger, [(cg.std_string, "x")], action)
        cg.add(var.set_fan_speed_trigger(trigger))


async def _add_humidifier(config: ConfigType) -> None:
    var = cg.new_Pvariable(
        config[CONF_ID],
        config[CONF_NAME],
        config[CONF_ICON],
        config[CONF_DEVICE_CLASS] == "dehumidifier",
        await cg.get_variable(config[CONF_SWITCH]),
        await cg.get_variable(config[CONF_TARGET_HUMIDITY]),
    )
    for part in (CONF_HUMIDITY, CONF_MODE, CONF_RUNNING):
        if part in config:
            cg.add(getattr(var, f"set_{part}")(await cg.get_variable(config[part])))
    cg.add_define("USE_ESPNOW2MQTT_HUMIDIFIER")


async def _add_infrared(config: ConfigType) -> None:
    var = cg.new_Pvariable(config[CONF_ID], config[CONF_NAME], config[CONF_ICON])
    if CONF_TRANSMITTER in config:
        cg.add(var.set_transmitter(await cg.get_variable(config[CONF_TRANSMITTER])))
    else:
        remote_base.add_listener(await cg.get_variable(config[CONF_RECEIVER]), var)
    cg.add_define("USE_ESPNOW2MQTT_INFRARED")


async def _add_message(config: ConfigType) -> None:
    var = cg.new_Pvariable(config[CONF_ID], config[CONF_NAME], config[CONF_ICON])
    trigger = cg.new_Pvariable(config[CONF_ON_MESSAGE][CONF_TRIGGER_ID])
    await automation.build_automation(trigger, [(cg.std_string, "x")], config[CONF_ON_MESSAGE])
    cg.add(var.set_trigger(trigger))


def _add_presence(config: ConfigType) -> None:
    cg.new_Pvariable(
        config[CONF_ID],
        config[CONF_NAME],
        config[CONF_ICON],
        config[CONF_AWAY_AFTER].total_seconds,
    )


async def to_code(config: ConfigType) -> None:
    # PlatformIO copies a file:// library once, and would keep the old code after an update
    cg.add_library("espnow2mqtt", None, LIBRARY.as_uri().replace("file://", "symlink://", 1))
    if CORE.is_esp8266:
        reserve_preferences(1, FLASH_BYTES, in_flash=True)
        reserve_preferences(1, RTC_BYTES, in_flash=False)
        if any(entity.get(CONF_OPTIONAL) for _, _, entity in _entities(config)):
            reserve_preferences(1, FOUND_BYTES, in_flash=True)
    else:
        request_wifi()
        require_mbedtls_curve25519()
        require_mbedtls_sha512()
        require_mbedtls_tls_extras(["CONFIG_MBEDTLS_CCM_C"])

    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    if CONF_PAIRING_CODE in config:
        cg.add(var.set_pairing_code(config[CONF_PAIRING_CODE]))
    if CONF_EXPIRE_AFTER in config:
        cg.add(var.set_expire_after(config[CONF_EXPIRE_AFTER].total_seconds))
    if CONF_DEEP_SLEEP_ID in config:
        deep_sleep = await cg.get_variable(config[CONF_DEEP_SLEEP_ID])
        sleep = CORE.config["deep_sleep"].get(CONF_SLEEP_DURATION)
        cg.add(var.set_deep_sleep(deep_sleep, sleep.total_milliseconds if sleep else 0))
        cg.add(var.set_sleep_when_delivered(config[CONF_SLEEP_WHEN_DELIVERED]))
        if CORE.is_esp32:
            # Or the bootloader reads the whole firmware at every wake to check it. Any other
            # start still does, and Arduino has the same setting
            add_idf_sdkconfig_option("CONFIG_BOOTLOADER_SKIP_VALIDATE_IN_DEEP_SLEEP", True)
    if CONF_SLEEP_SWITCH in config:
        cg.add(var.set_sleep_switch(await cg.get_variable(config[CONF_SLEEP_SWITCH])))

    if (config[CONF_SEND_WARNINGS] or config[CONF_LIVE_LOG]) and "logger" in CORE.config:
        # This line runs before any setup(), so Home Assistant also gets what goes wrong there
        request_log_listener()
        cg.add_define("USE_ESPNOW2MQTT_LOG")
        cg.add(var.listen_to_log(config[CONF_SEND_WARNINGS], config[CONF_LIVE_LOG]))

    if config[CONF_RELAY]:
        cg.add(var.set_relay(True))
    if CONF_RELAY_SWITCH in config:
        cg.add(var.set_relay_switch(await cg.get_variable(config[CONF_RELAY_SWITCH])))

    if CONF_UPDATES in config:
        _add_updates(var, config[CONF_UPDATES])

    if _is_automatic(config):
        config = _with_all_entities(config, CORE.config)
    for humidifier in config[CONF_HUMIDIFIERS]:
        await _add_humidifier(humidifier)
    for siren in config[CONF_SIRENS]:
        await _add_siren(siren)
    for infrared in config[CONF_INFRARED]:
        await _add_infrared(infrared)
    for message in config[CONF_MESSAGES]:
        await _add_message(message)
    for presence in config[CONF_PRESENCE]:
        _add_presence(presence)
    for vacuum in config[CONF_VACUUMS]:
        await _add_vacuum(vacuum)
    for mower in config[CONF_LAWN_MOWERS]:
        await _add_robot(mower, MOWER_TASKS)

    if config[CONF_CAMERAS]:
        # Without it, the camera hands out the frame that it took right after the last picture
        cg.add_define("USE_ESP32_CAMERA_CAPTURE")
    for _, _, entity in _entities(config):
        cg.add(var.add(entity[CONF_KEY], await cg.get_variable(entity[CONF_ID])))
        if entity.get(CONF_OPTIONAL):
            cg.add(var.make_optional())

    for action in config[CONF_ACTIONS]:
        variables = action[CONF_VARIABLES]
        types = [ACTION_TYPES[kind] for kind in variables.values()]
        trigger = cg.new_Pvariable(
            action[CONF_TRIGGER_ID], cg.TemplateArguments(*types), list(variables)
        )
        await automation.build_automation(trigger, list(zip(types, variables)), action)
        cg.add(var.add(action[CONF_ACTION], trigger))

    for watch in config[CONF_WATCH]:
        path = watch[CONF_ENTITY_ID]
        if CONF_ATTRIBUTE in watch:
            path += f"#{watch[CONF_ATTRIBUTE]}"
        trigger = cg.new_Pvariable(watch[CONF_ON_VALUE][CONF_TRIGGER_ID])
        cg.add(var.add_watch(path, trigger))
        await automation.build_automation(
            trigger, [(cg.std_string, "x")], watch[CONF_ON_VALUE]
        )

    for name, setter in ((CONF_ON_CONNECT, var.set_on_connect), (CONF_ON_DISCONNECT, var.set_on_disconnect)):
        if name in config:
            trigger = cg.new_Pvariable(config[name][CONF_TRIGGER_ID])
            cg.add(setter(trigger))
            await automation.build_automation(trigger, [], config[name])


# Actions


def _json_value(value: Any) -> Any:
    if isinstance(value, Lambda):
        return cv.lambda_(value)
    try:
        json.dumps(value, allow_nan=False)
    except (TypeError, ValueError) as err:
        raise cv.Invalid(f"Home Assistant can't get this value: {err}") from err
    return value


def _json_text(data: dict[str, Any]) -> str:
    return json.dumps(data, separators=(",", ":"), ensure_ascii=False)


def _call_data(value: Any) -> dict[str, Any]:
    value = cv.Schema({cv.string_strict: _json_value})(value)
    fixed = {key: item for key, item in value.items() if not isinstance(item, Lambda)}
    if (size := len(_json_text(fixed).encode())) > MAX_CALL_DATA:
        raise cv.Invalid(f"The data has {size} bytes as JSON, but only {MAX_CALL_DATA} fit")
    return value


CALL_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.use_id(Espnow2MqttDevice),
        cv.Required(CONF_ACTION): cv.templatable(_dotted_name),
        cv.Optional(CONF_ENTITY_ID): cv.templatable(_dotted_name),
        cv.Optional(CONF_DATA, default={}): _call_data,
    }
)


@automation.register_action(
    "espnow2mqtt_device.call", CallAction, CALL_SCHEMA, synchronous=True
)
async def call_to_code(
    config: ConfigType, action_id: ID, template_arg: cg.TemplateArguments, args: TemplateArgsType
) -> MockObj:
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    cg.add(var.set_action(await cg.templatable(config[CONF_ACTION], args, cg.std_string)))
    if CONF_ENTITY_ID in config:
        entity_id = await cg.templatable(config[CONF_ENTITY_ID], args, cg.std_string)
        cg.add(var.set_entity_id(entity_id))
    for key, value in config[CONF_DATA].items():
        if isinstance(value, Lambda):
            cg.add(var.add_data(key, await cg.process_lambda(value, args)))
        else:
            cg.add(var.add_json(key, _json_text(value)))
    return var


@automation.register_action(
    "espnow2mqtt_device.pair",
    PairAction,
    automation.maybe_simple_id({cv.GenerateID(): cv.use_id(Espnow2MqttDevice)}),
    synchronous=True,
)
async def pair_to_code(
    config: ConfigType, action_id: ID, template_arg: cg.TemplateArguments, args: TemplateArgsType
) -> MockObj:
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    return var


@automation.register_condition(
    "espnow2mqtt_device.connected",
    ConnectedCondition,
    automation.maybe_simple_id({cv.GenerateID(): cv.use_id(Espnow2MqttDevice)}),
)
async def connected_to_code(
    config: ConfigType, condition_id: ID, template_arg: cg.TemplateArguments, args: TemplateArgsType
) -> MockObj:
    var = cg.new_Pvariable(condition_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    return var


@automation.register_action(
    "espnow2mqtt_device.tag_scanned",
    TagScannedAction,
    cv.maybe_simple_value(
        {
            cv.GenerateID(): cv.use_id(Espnow2MqttDevice),
            cv.Required(CONF_TAG): cv.templatable(cv.string_strict),
        },
        key=CONF_TAG,
    ),
    synchronous=True,
)
async def tag_scanned_to_code(
    config: ConfigType, action_id: ID, template_arg: cg.TemplateArguments, args: TemplateArgsType
) -> MockObj:
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    cg.add((await cg.get_variable(config[CONF_ID])).set_scans_tags(True))
    cg.add(var.set_tag(await cg.templatable(config[CONF_TAG], args, cg.std_string)))
    return var


@automation.register_action(
    "espnow2mqtt_device.send_picture",
    SendPictureAction,
    cv.maybe_simple_value(
        {
            cv.GenerateID(): cv.use_id(Espnow2MqttDevice),
            cv.Required(CONF_CAMERA): cv.use_id(esp32_camera.ESP32Camera),
        },
        key=CONF_CAMERA,
    ),
    synchronous=True,
)
async def send_picture_to_code(
    config: ConfigType, action_id: ID, template_arg: cg.TemplateArguments, args: TemplateArgsType
) -> MockObj:
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    cg.add(var.set_camera(await cg.get_variable(config[CONF_CAMERA])))
    return var


SIREN_ACTION_SCHEMA = automation.maybe_simple_id({cv.Required(CONF_ID): cv.use_id(Siren)})


@automation.register_action(
    "espnow2mqtt_device.siren_on", SirenOnAction, SIREN_ACTION_SCHEMA, synchronous=True
)
@automation.register_action(
    "espnow2mqtt_device.siren_off", SirenOffAction, SIREN_ACTION_SCHEMA, synchronous=True
)
async def siren_to_code(
    config: ConfigType, action_id: ID, template_arg: cg.TemplateArguments, args: TemplateArgsType
) -> MockObj:
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    return var


# Working is cleaning or mowing
ROBOT_STATES = ("docked", "paused", "idle", "returning", "error")


@automation.register_action(
    "espnow2mqtt_device.vacuum_state",
    VacuumStateAction,
    cv.All(
        cv.Schema(
            {
                cv.Required(CONF_ID): cv.use_id(Vacuum),
                cv.Optional(CONF_STATE): cv.templatable(cv.one_of("cleaning", *ROBOT_STATES)),
                cv.Optional(CONF_FAN_SPEED): cv.templatable(_fan_speed),
            }
        ),
        cv.has_at_least_one_key(CONF_STATE, CONF_FAN_SPEED),
    ),
    synchronous=True,
)
@automation.register_action(
    "espnow2mqtt_device.lawn_mower_state",
    LawnMowerStateAction,
    cv.Schema(
        {
            cv.Required(CONF_ID): cv.use_id(LawnMower),
            cv.Required(CONF_STATE): cv.templatable(cv.one_of("mowing", *ROBOT_STATES)),
        }
    ),
    synchronous=True,
)
async def robot_state_to_code(
    config: ConfigType, action_id: ID, template_arg: cg.TemplateArguments, args: TemplateArgsType
) -> MockObj:
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    for value in (CONF_STATE, CONF_FAN_SPEED):
        if value in config:
            text = await cg.templatable(config[value], args, cg.std_string)
            cg.add(getattr(var, f"set_{value}")(text))
    return var
