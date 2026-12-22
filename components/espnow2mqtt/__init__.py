from pathlib import Path

import esphome.codegen as cg
from esphome.components.esp32 import add_idf_sdkconfig_option
from esphome.components.espnow import ESPNowComponent
import esphome.config_validation as cv
from esphome.const import (
    CONF_BIRTH_MESSAGE,
    CONF_DEVICES,
    CONF_ID,
    CONF_KEY,
    CONF_MAC_ADDRESS,
    CONF_MQTT,
    CONF_PAYLOAD,
    CONF_POWER_SAVE_MODE,
    CONF_RETAIN,
    CONF_SHUTDOWN_MESSAGE,
    CONF_TOPIC,
    CONF_WIFI,
    CONF_WILL_MESSAGE,
)
from esphome.core import HexInt
import esphome.final_validate as fv
from esphome.types import ConfigType

DEPENDENCIES = ["espnow", "mqtt", "wifi"]

CONF_ESPNOW_ID = "espnow_id"

LIBRARY = Path(__file__).resolve().parents[2] / "lib" / "espnow2mqtt"

# Matches kAvailabilityTopic in the library, which every discovery message names
AVAILABILITY_TOPIC = "espnow2mqtt/bridge/availability"

espnow2mqtt_ns = cg.esphome_ns.namespace("espnow2mqtt")
Espnow2MqttComponent = espnow2mqtt_ns.class_("Espnow2MqttComponent", cg.Component)


def _unique_macs(devices: list[ConfigType]) -> list[ConfigType]:
    seen = set()
    for index, device in enumerate(devices):
        mac = str(device[CONF_MAC_ADDRESS])
        if mac in seen:
            raise cv.Invalid(f"Device {mac} is listed twice", path=[index])
        seen.add(mac)
    return devices


DEVICE_SCHEMA = cv.Schema(
    {
        cv.Required(CONF_MAC_ADDRESS): cv.mac_address,
        cv.Required(CONF_KEY): cv.bind_key(name="Device key"),
    }
)

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(Espnow2MqttComponent),
            cv.GenerateID(CONF_ESPNOW_ID): cv.use_id(ESPNowComponent),
            # Until pairing exists (roadmap step 4). It will replace this list.
            cv.Optional(CONF_DEVICES, default=[]): cv.All(
                cv.ensure_list(DEVICE_SCHEMA), _unique_macs
            ),
        }
    ).extend(cv.COMPONENT_SCHEMA),
    cv.only_on_esp32,
)


def _final_validate(config: ConfigType) -> ConfigType:
    full_config = fv.full_config.get()

    # A clean disconnect cancels the last will, so a planned reboot needs the shutdown message
    for key, payload in (
        (CONF_BIRTH_MESSAGE, "online"),
        (CONF_WILL_MESSAGE, "offline"),
        (CONF_SHUTDOWN_MESSAGE, "offline"),
    ):
        message = full_config[CONF_MQTT].get(key) or {}
        if (
            message.get(CONF_TOPIC) != AVAILABILITY_TOPIC
            or message.get(CONF_PAYLOAD) != payload
            or not message.get(CONF_RETAIN)
        ):
            raise cv.Invalid(
                f"espnow2mqtt needs this under 'mqtt', or Home Assistant shows its devices "
                f"with the wrong availability: {key}: "
                f"{{topic: {AVAILABILITY_TOPIC}, payload: {payload}, retain: true}}"
            )

    if (mode := full_config[CONF_WIFI][CONF_POWER_SAVE_MODE]) != "NONE":
        raise cv.Invalid(
            f"espnow2mqtt needs 'power_save_mode: none' under 'wifi', but it is {str(mode).lower()}. "
            "Wi-Fi power save turns the radio off between beacons, which drops ESP-NOW packets."
        )
    return config


FINAL_VALIDATE_SCHEMA = _final_validate


async def to_code(config: ConfigType) -> None:
    cg.add_library("espnow2mqtt", None, LIBRARY.as_uri())
    add_idf_sdkconfig_option("CONFIG_MBEDTLS_CCM_C", True)

    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await cg.register_parented(var, config[CONF_ESPNOW_ID])

    for device in config[CONF_DEVICES]:
        mac = [HexInt(byte) for byte in device[CONF_MAC_ADDRESS].parts]
        key = [HexInt(byte) for byte in bytes.fromhex(device[CONF_KEY])]
        cg.add(var.add_device(mac, key))
