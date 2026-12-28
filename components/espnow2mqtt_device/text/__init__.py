import esphome.codegen as cg
from esphome.components import text
from esphome.types import ConfigType

from ..const import espnow2mqtt_device_ns
from ..home_assistant import StateListener, control, control_schema, domain_of

DEPENDENCIES = ["espnow2mqtt_device"]

HomeAssistantText = espnow2mqtt_device_ns.class_("HomeAssistantText", text.Text, StateListener)

MAX_LENGTH = 150  # the text, the action and the entity go into one packet

CONFIG_SCHEMA = text.text_schema(HomeAssistantText, mode="TEXT").extend(
    control_schema("input_text", "text")
)


async def to_code(config: ConfigType) -> None:
    var = await text.new_text(config, max_length=MAX_LENGTH)
    cg.add(var.set_action(f"{domain_of(config)}.set_value"))
    await control(var, config)
