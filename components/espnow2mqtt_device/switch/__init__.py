from esphome.components import switch
from esphome.types import ConfigType

from ..const import espnow2mqtt_device_ns
from ..home_assistant import StateListener, control, control_schema

DEPENDENCIES = ["espnow2mqtt_device"]

HomeAssistantSwitch = espnow2mqtt_device_ns.class_(
    "HomeAssistantSwitch", switch.Switch, StateListener
)

# Everything that is on or off, and that homeassistant.turn_on can switch
DOMAINS = (
    *("automation", "fan", "group", "humidifier", "input_boolean"),
    *("light", "remote", "script", "siren", "switch"),
)

CONFIG_SCHEMA = switch.switch_schema(HomeAssistantSwitch).extend(control_schema(*DOMAINS))


async def to_code(config: ConfigType) -> None:
    await control(await switch.new_switch(config), config)
