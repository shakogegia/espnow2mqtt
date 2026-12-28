"""The names of the options in the YAML, the limits of the library and the C++ classes."""

from pathlib import Path
import re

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
    radio_frequency,
    remote_base,
    select,
    sensor,
    switch,
    text,
    text_sensor,
    valve,
    water_heater,
)
from esphome.components.const import CONF_BUTTONS
from esphome.const import (
    CONF_BINARY_SENSORS,
    CONF_DEVICE_CLASS,
    CONF_ENTITY_CATEGORY,
    CONF_EVENT_TYPES,
    CONF_ICON,
    CONF_OPTIONS,
    CONF_SENSORS,
    CONF_STATE_CLASS,
    CONF_SWITCHES,
    CONF_TEXT_SENSORS,
    CONF_UNIT_OF_MEASUREMENT,
)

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
CONF_FLASH_LIGHTS = "flash_lights"
CONF_LIGHTS = "lights"
CONF_LOCATE_ACTION = "locate_action"
CONF_LOCKS = "locks"
CONF_LONG_RANGE = "long_range"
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
CONF_RADIO_FREQUENCIES = "radio_frequencies"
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
RTC_BYTES = 76  # DeviceRtc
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
    CONF_RADIO_FREQUENCIES: radio_frequency.RadioFrequency,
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
FIXED_SIZES = {
    CONF_SENSORS: 3,
    CONF_NUMBERS: 12,
    CONF_TEXTS: 12,
    CONF_RADIO_FREQUENCIES: 12,
    CONF_SELECTS: 1,
    CONF_EVENTS: 1,
}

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
