import base64
import binascii
from pathlib import Path
import re
from typing import Any

from esphome import pins
import esphome.codegen as cg
from esphome.components.esp32 import add_idf_sdkconfig_option, require_mbedtls_curve25519
from esphome.components.espnow import (
    CONF_MAX_PAYLOAD_SIZE,
    DOMAIN as ESPNOW_DOMAIN,
    ESPNowComponent,
)
from esphome.components.mqtt import CONF_IDF_SEND_ASYNC, CONF_PERSIST_SUBSCRIPTIONS
import esphome.config_validation as cv
from esphome.const import (
    CONF_API,
    CONF_ENABLE_ON_BOOT,
    CONF_ENCRYPTION,
    CONF_ID,
    CONF_MQTT,
    CONF_NAME,
    CONF_OUTPUT_POWER,
    CONF_POWER_SAVE_MODE,
    CONF_WIFI,
)
from esphome.core import CORE
import esphome.final_validate as fv
from esphome.types import ConfigType

DEPENDENCIES = ["espnow", "mqtt", "wifi"]

CONF_BACKUP_KEY = "backup_key"
CONF_CONNECTION_ID = "connection_id"
CONF_ESPNOW_ID = "espnow_id"
CONF_LED_PIN = "led_pin"
CONF_NAME_ID = "name_id"
CONF_WIFI_POWER_ID = "wifi_power_id"
CONF_MQTT_LOGIN_FROM_HOME_ASSISTANT = "mqtt_login_from_home_assistant"

LIBRARY = Path(__file__).resolve().parents[2] / "lib" / "espnow2mqtt"

# Matches kMaxFrame in the library
MAX_FRAME_SIZE = 250

BACKUP_KEY_SIZE = 32
MAX_NAME = 32

espnow2mqtt_ns = cg.esphome_ns.namespace("espnow2mqtt")
Espnow2MqttComponent = espnow2mqtt_ns.class_("Espnow2MqttComponent", cg.Component)
Connection = espnow2mqtt_ns.class_("Connection")
MqttConnection = espnow2mqtt_ns.class_("MqttConnection", Connection)
BridgeName = espnow2mqtt_ns.class_("BridgeName", cg.Component)
WifiPower = espnow2mqtt_ns.class_("WifiPower", cg.Component)


# Matches valid_bridge_name in the library
def _name(value: Any) -> str:
    value = cv.string_strict(value)
    if not re.fullmatch(rf"[a-z0-9_]{{1,{MAX_NAME}}}", value):
        raise cv.Invalid(
            f"The name is a part of the bridge's MQTT topics, so it can only have "
            f"a-z, 0-9 and _, and up to {MAX_NAME} of them"
        )
    if value == "firmware" or re.fullmatch(r"[0-9a-f]{12}", value):
        raise cv.Invalid(f"'{value}' would get the topics of a device or of a firmware. Take another name")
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


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(Espnow2MqttComponent),
            cv.GenerateID(CONF_ESPNOW_ID): cv.use_id(ESPNowComponent),
            cv.GenerateID(CONF_CONNECTION_ID): cv.declare_id(MqttConnection),
            cv.GenerateID(CONF_NAME_ID): cv.declare_id(BridgeName),
            cv.GenerateID(CONF_WIFI_POWER_ID): cv.declare_id(WifiPower),
            cv.Optional(CONF_NAME): _name,
            cv.Optional(CONF_BACKUP_KEY): cv.sensitive(_backup_key),
            cv.Optional(CONF_LED_PIN): pins.gpio_output_pin_schema,
            cv.Optional(CONF_MQTT_LOGIN_FROM_HOME_ASSISTANT, default=False): cv.boolean,
        }
    ).extend(cv.COMPONENT_SCHEMA),
    cv.only_on_esp32,
)


def _final_validate(config: ConfigType) -> ConfigType:
    full_config = fv.full_config.get()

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
            raise cv.Invalid(
                f"espnow2mqtt needs '{key}: false' under 'mqtt'. {reason}"
            )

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

    size = full_config[ESPNOW_DOMAIN][CONF_MAX_PAYLOAD_SIZE]
    if size < MAX_FRAME_SIZE:
        raise cv.Invalid(
            f"espnow2mqtt needs 'max_payload_size: {MAX_FRAME_SIZE}' or more under 'espnow', "
            f"but it is {size}. Longer frames would get lost."
        )

    if (mode := full_config[CONF_WIFI][CONF_POWER_SAVE_MODE]) != "NONE":
        raise cv.Invalid(
            f"espnow2mqtt needs 'power_save_mode: none' under 'wifi', but it is {str(mode).lower()}. "
            "Wi-Fi power save turns the radio off between beacons, which drops ESP-NOW packets."
        )
    return config


FINAL_VALIDATE_SCHEMA = _final_validate


async def to_code(config: ConfigType) -> None:
    # PlatformIO copies a file:// library once, and would keep the old code after an update
    cg.add_library("espnow2mqtt", None, LIBRARY.as_uri().replace("file://", "symlink://", 1))
    # Packets use AES-CCM, and pairing X25519
    add_idf_sdkconfig_option("CONFIG_MBEDTLS_CCM_C", True)
    require_mbedtls_curve25519()
    add_idf_sdkconfig_option("CONFIG_MBEDTLS_ECDH_C", True)
    add_idf_sdkconfig_option("CONFIG_MBEDTLS_ECP_DP_CURVE25519_ENABLED", True)

    connection = cg.new_Pvariable(config[CONF_CONNECTION_ID])

    name = cg.new_Pvariable(config[CONF_NAME_ID])
    cg.add(name.set_connection(connection))
    await cg.register_component(name, {})
    if CONF_NAME in config:
        cg.add(name.set_fixed(config[CONF_NAME]))

    # An output_power in the YAML is final
    if CORE.config[CONF_WIFI].get(CONF_OUTPUT_POWER) is None:
        await cg.register_component(cg.new_Pvariable(config[CONF_WIFI_POWER_ID]), {})

    var = cg.new_Pvariable(config[CONF_ID])
    cg.add(var.set_name(name))
    cg.add(var.set_connection(connection))
    await cg.register_component(var, config)
    await cg.register_parented(var, config[CONF_ESPNOW_ID])
    if CONF_BACKUP_KEY in config:
        cg.add(var.set_config_backup_key(config[CONF_BACKUP_KEY]))
    if CONF_LED_PIN in config:
        cg.add(var.set_led_pin(await cg.gpio_pin_expression(config[CONF_LED_PIN])))
    if config[CONF_MQTT_LOGIN_FROM_HOME_ASSISTANT]:
        cg.add(var.set_mqtt_login_from_home_assistant())
