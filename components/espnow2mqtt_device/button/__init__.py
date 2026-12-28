import esphome.codegen as cg
from esphome.components import button
from esphome.types import ConfigType

from ..const import espnow2mqtt_device_ns
from ..home_assistant import control, control_schema, domain_of

DEPENDENCIES = ["espnow2mqtt_device"]

HomeAssistantButton = espnow2mqtt_device_ns.class_("HomeAssistantButton", button.Button)

# What Home Assistant does once, without a state to show
ACTIONS = {"button": "press", "input_button": "press", "scene": "turn_on", "script": "turn_on"}

CONFIG_SCHEMA = button.button_schema(HomeAssistantButton).extend(control_schema(*ACTIONS))


async def to_code(config: ConfigType) -> None:
    var = await button.new_button(config)
    domain = domain_of(config)
    cg.add(var.set_action(f"{domain}.{ACTIONS[domain]}"))
    await control(var, config, follows=False)
