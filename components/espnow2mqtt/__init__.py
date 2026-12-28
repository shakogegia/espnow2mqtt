import base64
import binascii
from pathlib import Path
import re
from typing import Any

from esphome.const import __version__ as ESPHOME_VERSION
from esphome.core import EsphomeError

# Before the imports that an older one doesn't have, or it would only name the first of them
if tuple(int(part) for part in ESPHOME_VERSION.split(".")[:2]) < (2026, 12):
    raise EsphomeError(
        f"espnow2mqtt needs ESPHome 2026.12 or later, and this is {ESPHOME_VERSION}. Update ESPHome first."
    )

from esphome import pins
import esphome.codegen as cg
from esphome.components.esp32 import (
    add_idf_sdkconfig_option,
    get_esp32_variant,
    include_builtin_idf_component,
    request_wifi,
    require_mbedtls_curve25519,
    require_mbedtls_ecp,
    require_mbedtls_sha512,
)
from esphome.components.esp32.const import VARIANT_ESP32, VARIANT_ESP32C2, VARIANT_ESP32C61
from esphome.components.espnow import (
    CONF_MAX_PAYLOAD_SIZE,
    DOMAIN as ESPNOW_DOMAIN,
    ESPNowComponent,
)
from esphome.components.logger import request_console, serial_hardware_uart
from esphome.components.mqtt import CONF_IDF_SEND_ASYNC, CONF_PERSIST_SUBSCRIPTIONS
import esphome.config_validation as cv
from esphome.const import (
    CONF_API,
    CONF_ENABLE_ON_BOOT,
    CONF_ENCRYPTION,
    CONF_ETHERNET,
    CONF_ID,
    CONF_INVERTED,
    CONF_MQTT,
    CONF_NAME,
    CONF_NUMBER,
    CONF_OTA,
    CONF_OUTPUT_POWER,
    CONF_PLATFORM,
    CONF_POWER_SAVE_MODE,
    CONF_REBOOT_TIMEOUT,
    CONF_SENSOR,
    CONF_WIFI,
)
from esphome.core import CORE
import esphome.final_validate as fv
from esphome.types import ConfigType

DEPENDENCIES = ["espnow"]

# The part of the chip that sends the color to an LED
WITHOUT_RMT = (VARIANT_ESP32C2, VARIANT_ESP32C61)
WITHOUT_LONG_RANGE = (VARIANT_ESP32C2,)

CONF_ANTENNA_ID = "antenna_id"
CONF_BACKUP_KEY = "backup_key"
CONF_CHOOSE_CHANNEL = "choose_channel"
CONF_COLOR_LED_PIN = "color_led_pin"
CONF_CONNECTION = "connection"
CONF_ESPNOW_ID = "espnow_id"
CONF_LED_PIN = "led_pin"
CONF_LONG_RANGE_ID = "long_range_id"
CONF_MQTT_CONNECTION_ID = "mqtt_connection_id"
CONF_NAME_ID = "name_id"
CONF_OWN_CHANNEL_ID = "own_channel_id"
CONF_SIGNED_UPDATES = "signed_updates"
CONF_USB_CONNECTION_ID = "usb_connection_id"
CONF_WIFI_POWER_ID = "wifi_power_id"
CONF_MQTT_LOGIN_FROM_HOME_ASSISTANT = "mqtt_login_from_home_assistant"

LIBRARY = Path(__file__).resolve().parents[2] / "lib" / "espnow2mqtt"

# Matches kMaxFrame in the library
MAX_FRAME_SIZE = 250

# Matches kUsbReceiveBuffer in the library
USB_RECEIVE_BUFFER = 3072

WIFI = "wifi"
USB = "usb"
ETHERNET = "ethernet"

BACKUP_KEY_SIZE = 32

# These get a firmware that somebody signed for the bridge
SIGNED_OTA_PLATFORMS = ("espnow2mqtt", "http_request")
MAX_NAME = 32

espnow2mqtt_ns = cg.esphome_ns.namespace("espnow2mqtt")
Espnow2MqttComponent = espnow2mqtt_ns.class_("Espnow2MqttComponent", cg.Component)
Connection = espnow2mqtt_ns.class_("Connection")
MqttConnection = espnow2mqtt_ns.class_("MqttConnection", Connection)
UsbConnection = espnow2mqtt_ns.class_("UsbConnection", Connection, cg.Component)
OwnChannel = espnow2mqtt_ns.class_("OwnChannel", cg.Component)
BridgeName = espnow2mqtt_ns.class_("BridgeName", cg.Component)
Antenna = espnow2mqtt_ns.class_("Antenna", cg.Component)
WifiPower = espnow2mqtt_ns.class_("WifiPower", cg.Component)
LongRange = espnow2mqtt_ns.class_("LongRange", cg.Component)


# Matches valid_bridge_name in the library
def _name(value: Any) -> str:
    value = cv.string_strict(value)
    if not re.fullmatch(rf"[a-z0-9_]{{1,{MAX_NAME}}}", value):
        raise cv.Invalid(
            f"The name is a part of the bridge's MQTT topics, so it can only have "
            f"a-z, 0-9 and _, and up to {MAX_NAME} of them"
        )
    if value == "firmware" or re.fullmatch(r"[0-9a-f]{12}", value):
        raise cv.Invalid(
            f"'{value}' would get the topics of a device or of a firmware. Take another name"
        )
    return value


def _backup_key(value: Any) -> str:
    value = cv.string_strict(value)
    try:
        key = base64.b64decode(value, validate=True)
    except binascii.Error:
        key = b""
    # Somebody who can read the broker can try to guess the key, so it can't be a password
    if len(key) != BACKUP_KEY_SIZE or base64.b64encode(key).decode() != value:
        raise cv.Invalid(
            f"The backup key must be {BACKUP_KEY_SIZE} random bytes in base64. "
            f"Make one with: openssl rand -base64 {BACKUP_KEY_SIZE}"
        )
    return value


def update_keys() -> list[bytes]:
    """Return the public keys that sign the firmware of the releases. There can be none."""
    lines = (Path(__file__).parent / "update-keys.txt").read_text().splitlines()
    return [base64.b64decode(line) for line in lines if line and not line.startswith("#")]


def _color_led_pin(value: ConfigType) -> ConfigType:
    if (variant := get_esp32_variant()) in WITHOUT_RMT:
        raise cv.Invalid(f"An {variant} can't control a color LED")
    if value[CONF_INVERTED]:
        raise cv.Invalid("A color LED has no 'inverted'")
    return value


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(Espnow2MqttComponent),
            cv.GenerateID(CONF_ESPNOW_ID): cv.use_id(ESPNowComponent),
            cv.GenerateID(CONF_MQTT_CONNECTION_ID): cv.declare_id(MqttConnection),
            cv.GenerateID(CONF_USB_CONNECTION_ID): cv.declare_id(UsbConnection),
            cv.GenerateID(CONF_OWN_CHANNEL_ID): cv.declare_id(OwnChannel),
            cv.GenerateID(CONF_NAME_ID): cv.declare_id(BridgeName),
            cv.GenerateID(CONF_ANTENNA_ID): cv.declare_id(Antenna),
            cv.GenerateID(CONF_WIFI_POWER_ID): cv.declare_id(WifiPower),
            cv.GenerateID(CONF_LONG_RANGE_ID): cv.declare_id(LongRange),
            cv.Optional(CONF_CONNECTION, default=WIFI): cv.one_of(WIFI, USB, ETHERNET, lower=True),
            cv.Optional(CONF_NAME): _name,
            cv.Optional(CONF_BACKUP_KEY): cv.sensitive(_backup_key),
            cv.Exclusive(CONF_LED_PIN, "led"): pins.gpio_output_pin_schema,
            cv.Exclusive(CONF_COLOR_LED_PIN, "led"): cv.All(
                pins.internal_gpio_output_pin_schema, _color_led_pin
            ),
            cv.Optional(CONF_MQTT_LOGIN_FROM_HOME_ASSISTANT, default=False): cv.boolean,
            cv.Optional(CONF_CHOOSE_CHANNEL, default=False): cv.boolean,
            # For the firmware of the releases, which only takes updates with a signature of the project
            cv.Optional(CONF_SIGNED_UPDATES, default=False): cv.boolean,
        }
    ).extend(cv.COMPONENT_SCHEMA),
    cv.only_on_esp32,
)


def _final_validate(config: ConfigType) -> ConfigType:
    full_config = fv.full_config.get()
    if config[CONF_CONNECTION] == USB:
        _validate_usb(config, full_config)
    else:
        if config[CONF_CONNECTION] == ETHERNET:
            _validate_ethernet(full_config)
        else:
            _validate_wifi(config, full_config)
        _validate_mqtt(config, full_config)

    size = full_config[ESPNOW_DOMAIN][CONF_MAX_PAYLOAD_SIZE]
    if size < MAX_FRAME_SIZE:
        raise cv.Invalid(
            f"espnow2mqtt needs 'max_payload_size: {MAX_FRAME_SIZE}' or more under 'espnow', "
            f"but it is {size}. Longer frames would get lost."
        )
    if config[CONF_SIGNED_UPDATES]:
        for ota in full_config.get(CONF_OTA, []):
            if ota[CONF_PLATFORM] not in SIGNED_OTA_PLATFORMS:
                raise cv.Invalid(
                    f"With '{CONF_SIGNED_UPDATES}: true', the bridge would refuse what you install with "
                    f"'{CONF_PLATFORM}: {ota[CONF_PLATFORM]}' under '{CONF_OTA}', because ESPHome doesn't sign it. "
                    "Remove one of them."
                )
    return config


def _validate_usb(config: ConfigType, full_config: ConfigType) -> None:
    for component in (CONF_WIFI, CONF_ETHERNET, CONF_MQTT):
        if component in full_config:
            raise cv.Invalid(
                f"A bridge with '{CONF_CONNECTION}: {USB}' works without '{component}:', so remove that. "
                "The computer at the other end of the cable has the MQTT connection."
            )
    if config[CONF_MQTT_LOGIN_FROM_HOME_ASSISTANT]:
        raise cv.Invalid(f"'{CONF_MQTT_LOGIN_FROM_HOME_ASSISTANT}' needs a bridge with 'mqtt:'")
    if serial_hardware_uart() is None:
        raise cv.Invalid(
            f"'{CONF_CONNECTION}: {USB}' uses the port of the log, so it needs 'logger:' with a baud rate above 0"
        )


def _validate_ethernet(full_config: ConfigType) -> None:
    if CONF_ETHERNET not in full_config:
        raise cv.Invalid(
            f"'{CONF_CONNECTION}: {ETHERNET}' needs '{CONF_ETHERNET}:', with the pins of your board"
        )
    if CONF_WIFI in full_config:
        raise cv.Invalid(
            f"A bridge with '{CONF_CONNECTION}: {ETHERNET}' works without '{CONF_WIFI}:', so remove that. "
            "The router would choose the channel of the radio again."
        )


def _validate_wifi(config: ConfigType, full_config: ConfigType) -> None:
    if CONF_WIFI not in full_config:
        raise cv.Invalid(
            f"espnow2mqtt needs '{CONF_WIFI}:', unless it has '{CONF_CONNECTION}: {USB}' "
            f"or '{CONF_CONNECTION}: {ETHERNET}'"
        )
    if config[CONF_CHOOSE_CHANNEL]:
        raise cv.Invalid(
            f"'{CONF_CHOOSE_CHANNEL}' is for a bridge with '{CONF_CONNECTION}: {USB}' "
            f"or '{CONF_CONNECTION}: {ETHERNET}'. On Wi-Fi, the bridge uses the channel of the router."
        )
    if (mode := full_config[CONF_WIFI][CONF_POWER_SAVE_MODE]) != "NONE":
        raise cv.Invalid(
            f"espnow2mqtt needs 'power_save_mode: none' under 'wifi', but it is {str(mode).lower()}. "
            "Wi-Fi power save turns the radio off between beacons, which drops ESP-NOW packets."
        )


def _validate_mqtt(config: ConfigType, full_config: ConfigType) -> None:
    if CONF_MQTT not in full_config:
        raise cv.Invalid(
            f"espnow2mqtt needs '{CONF_MQTT}:', unless it has '{CONF_CONNECTION}: {USB}'"
        )

    for key, reason in (
        (
            CONF_PERSIST_SUBSCRIPTIONS,
            "After a lost connection the broker would not send the entity states again, "
            "so devices would get old ones.",
        ),
        (
            CONF_IDF_SEND_ASYNC,
            "The bridge would confirm events to devices that a lost connection can still drop.",
        ),
    ):
        if full_config[CONF_MQTT].get(key):
            raise cv.Invalid(f"espnow2mqtt needs '{key}: false' under 'mqtt'. {reason}")

    if config[CONF_MQTT_LOGIN_FROM_HOME_ASSISTANT]:
        if full_config[CONF_MQTT][CONF_ENABLE_ON_BOOT]:
            raise cv.Invalid(
                f"'{CONF_MQTT_LOGIN_FROM_HOME_ASSISTANT}' needs 'enable_on_boot: false' under 'mqtt'. "
                "The bridge starts the MQTT client itself once it has a login."
            )
        # Checked again on the chip, because the key itself can come later
        if CONF_ENCRYPTION not in full_config.get(CONF_API, {}):
            raise cv.Invalid(
                f"'{CONF_MQTT_LOGIN_FROM_HOME_ASSISTANT}' needs 'encryption:' under 'api', "
                "or the password would cross the network in the clear."
            )


FINAL_VALIDATE_SCHEMA = _final_validate


async def to_code(config: ConfigType) -> None:
    # PlatformIO copies a file:// library once, and would keep the old code after an update
    cg.add_library("espnow2mqtt", None, LIBRARY.as_uri().replace("file://", "symlink://", 1))
    # Packets use AES-CCM, and pairing X25519, with a code also SHA-512
    add_idf_sdkconfig_option("CONFIG_MBEDTLS_CCM_C", True)
    require_mbedtls_curve25519()
    require_mbedtls_sha512()
    add_idf_sdkconfig_option("CONFIG_MBEDTLS_ECDH_C", True)
    add_idf_sdkconfig_option("CONFIG_MBEDTLS_ECP_DP_CURVE25519_ENABLED", True)

    is_usb = config[CONF_CONNECTION] == USB
    has_wifi = config[CONF_CONNECTION] == WIFI
    connection = cg.new_Pvariable(
        config[CONF_USB_CONNECTION_ID if is_usb else CONF_MQTT_CONNECTION_ID]
    )

    if not is_usb:
        cg.add(connection.set_reboot_timeout(CORE.config[CONF_MQTT][CONF_REBOOT_TIMEOUT]))

    name = cg.new_Pvariable(config[CONF_NAME_ID])
    cg.add(name.set_connection(connection))
    await cg.register_component(name, {})
    if CONF_NAME in config:
        cg.add(name.set_fixed(config[CONF_NAME]))

    antenna = cg.new_Pvariable(config[CONF_ANTENNA_ID])
    await cg.register_component(antenna, {})

    # An output_power in the YAML is final
    if has_wifi and CORE.config[CONF_WIFI].get(CONF_OUTPUT_POWER) is None:
        await cg.register_component(cg.new_Pvariable(config[CONF_WIFI_POWER_ID]), {})

    var = cg.new_Pvariable(config[CONF_ID])
    cg.add(var.set_name(name))
    cg.add(var.set_connection(connection))
    cg.add(var.set_antenna(antenna))
    await cg.register_component(var, config)
    await cg.register_parented(var, config[CONF_ESPNOW_ID])
    if get_esp32_variant() not in WITHOUT_LONG_RANGE:
        cg.add_define("USE_ESPNOW2MQTT_LONG_RANGE")
        long_range = cg.new_Pvariable(config[CONF_LONG_RANGE_ID])
        await cg.register_component(long_range, {})
        cg.add(var.set_long_range(long_range))
    if not has_wifi:
        cg.add_define("USE_ESPNOW2MQTT_OWN_CHANNEL")
        channel = cg.new_Pvariable(config[CONF_OWN_CHANNEL_ID])
        await cg.register_component(channel, {})
        await cg.register_parented(channel, config[CONF_ESPNOW_ID])
        cg.add(channel.set_bridge(var))
        cg.add(connection.set_channel(channel))
        if config[CONF_CHOOSE_CHANNEL]:
            cg.add(channel.set_choose())
    if config[CONF_CONNECTION] == ETHERNET:
        # Without a 'wifi:', ESPHome takes the radio out of the firmware
        request_wifi()
    if is_usb:
        cg.add_define("USE_ESPNOW2MQTT_USB")
        request_console(USB_RECEIVE_BUFFER)
        await cg.register_component(connection, {})
        cg.add(connection.set_bridge(var, name))
    if config[CONF_SIGNED_UPDATES] and (keys := update_keys()):
        cg.add_define("USE_ESPNOW2MQTT_SIGNED_UPDATES")
        require_mbedtls_ecp()  # to check the signature
        # signed_updates.cpp has the function that takes its place
        cg.add_build_flag("-Wl,--wrap=esp_ota_set_boot_partition")
        cg.add_build_flag("-Wl,--undefined=__wrap_esp_ota_set_boot_partition")
        for key in keys:
            cg.add(espnow2mqtt_ns.trust_update_key(cg.ArrayInitializer(*key)))
        cg.add(espnow2mqtt_ns.check_running_firmware())
    if CONF_BACKUP_KEY in config:
        cg.add(var.set_config_backup_key(config[CONF_BACKUP_KEY]))
    if CONF_LED_PIN in config:
        cg.add(var.set_led_pin(await cg.gpio_pin_expression(config[CONF_LED_PIN])))
    if CONF_COLOR_LED_PIN in config:
        cg.add(var.set_color_led_pin(config[CONF_COLOR_LED_PIN][CONF_NUMBER]))
    include_builtin_idf_component("esp_driver_rmt")
    # The first ESP32 has no driver for its sensor. On the others, only one component can use it.
    has_own = any(
        sensor.get(CONF_PLATFORM) == "internal_temperature"
        for sensor in CORE.config.get(CONF_SENSOR, [])
    )
    if get_esp32_variant() != VARIANT_ESP32 and not has_own:
        cg.add_define("USE_ESPNOW2MQTT_TEMPERATURE")
    if config[CONF_MQTT_LOGIN_FROM_HOME_ASSISTANT]:
        cg.add(var.set_mqtt_login_from_home_assistant())
