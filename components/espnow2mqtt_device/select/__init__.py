import esphome.codegen as cg
from esphome.components import select
import esphome.config_validation as cv
from esphome.const import CONF_OPTIONS
from esphome.types import ConfigType

from ..const import espnow2mqtt_device_ns
from ..home_assistant import StateListener, control, control_schema, domain_of

DEPENDENCIES = ["espnow2mqtt_device"]

HomeAssistantSelect = espnow2mqtt_device_ns.class_(
    "HomeAssistantSelect", select.Select, StateListener
)

# ESPHome's own asks Home Assistant for the options. Here they are in the YAML, because each
# question to the bridge takes room in every packet
CONFIG_SCHEMA = (
    select.select_schema(HomeAssistantSelect)
    .extend(control_schema("input_select", "select"))
    .extend(
        {
            cv.Required(CONF_OPTIONS): cv.All(
                cv.ensure_list(cv.string_strict), cv.Length(min=1), cv.Unique()
            )
        }
    )
)


async def to_code(config: ConfigType) -> None:
    var = await select.new_select(config, options=config[CONF_OPTIONS])
    cg.add(var.set_action(f"{domain_of(config)}.select_option"))
    await control(var, config)
