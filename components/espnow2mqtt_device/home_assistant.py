"""What the entities that follow or control something in Home Assistant have in common.

They are the platform `espnow2mqtt_device` of `sensor`, `binary_sensor`, `text_sensor`, `switch`,
`number`, `select`, `button` and `text`, as ESPHome has the platform `homeassistant` for a device
on Wi-Fi.
"""

from typing import Any

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import CONF_ATTRIBUTE, CONF_DEVICE, CONF_ENTITY_ID, CONF_INTERNAL
from esphome.cpp_generator import MockObj
from esphome.types import ConfigType

from .const import Espnow2MqttDevice, espnow2mqtt_device_ns
from .values import _attribute, _dotted_name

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


def control_schema(*domains: str) -> cv.Schema:
    """Return the options of an entity that sets something in Home Assistant with an action."""

    def entity_id(value: Any) -> str:
        value = _dotted_name(value)
        if value.split(".")[0] not in domains:
            *others, last = domains
            raise cv.Invalid(
                f"'{value}' can't be used here. It takes {', '.join(others)} or {last}"
            )
        return value

    return cv.Schema(
        {
            cv.GenerateID(CONF_DEVICE): cv.use_id(Espnow2MqttDevice),
            cv.Required(CONF_ENTITY_ID): entity_id,
            cv.Optional(CONF_INTERNAL, default=True): cv.boolean,
        }
    )


def domain_of(config: ConfigType) -> str:
    return config[CONF_ENTITY_ID].split(".")[0]


async def control(var: MockObj, config: ConfigType, follows: bool = True) -> None:
    """Let the entity run actions, and show the state that Home Assistant has."""
    device = await cg.get_variable(config[CONF_DEVICE])
    cg.add(var.set_parent(device))
    cg.add(var.set_entity_id(config[CONF_ENTITY_ID]))
    if follows:
        cg.add(device.add_watch(config[CONF_ENTITY_ID], var))
