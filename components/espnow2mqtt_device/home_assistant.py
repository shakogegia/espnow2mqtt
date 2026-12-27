"""What the entities that follow a state of Home Assistant have in common.

They are the platform `espnow2mqtt_device` of `sensor`, `binary_sensor` and `text_sensor`, as
ESPHome has the platform `homeassistant` for a device on Wi-Fi.
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import CONF_ATTRIBUTE, CONF_DEVICE, CONF_ENTITY_ID, CONF_INTERNAL
from esphome.cpp_generator import MockObj
from esphome.types import ConfigType

from . import Espnow2MqttDevice, _attribute, _dotted_name, espnow2mqtt_device_ns

StateListener = espnow2mqtt_device_ns.class_("StateListener")

# Like ESPHome's own, it stays on the device unless the YAML says `internal: false`
STATE_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_DEVICE): cv.use_id(Espnow2MqttDevice),
        cv.Required(CONF_ENTITY_ID): _dotted_name,
        cv.Optional(CONF_ATTRIBUTE): _attribute,
        cv.Optional(CONF_INTERNAL, default=True): cv.boolean,
    }
)


def path_of(config: ConfigType) -> str:
    """Return what the device asks the bridge for, such as light.desk#brightness."""
    if CONF_ATTRIBUTE in config:
        return f"{config[CONF_ENTITY_ID]}#{config[CONF_ATTRIBUTE]}"
    return config[CONF_ENTITY_ID]


async def follow_state(var: MockObj, config: ConfigType) -> None:
    device = await cg.get_variable(config[CONF_DEVICE])
    cg.add(device.add_watch(path_of(config), var))
