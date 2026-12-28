import esphome.codegen as cg
from esphome.components import number
import esphome.config_validation as cv
from esphome.const import CONF_INTERNAL, CONF_MAX_VALUE, CONF_MIN_VALUE, CONF_STEP
from esphome.types import ConfigType

from ..const import espnow2mqtt_device_ns
from ..home_assistant import StateListener, control, control_schema, domain_of

DEPENDENCIES = ["espnow2mqtt_device"]

HomeAssistantNumber = espnow2mqtt_device_ns.class_(
    "HomeAssistantNumber", number.Number, StateListener
)


RANGE = (CONF_MIN_VALUE, CONF_MAX_VALUE, CONF_STEP)


def _range(config: ConfigType) -> ConfigType:
    if config.get(CONF_MIN_VALUE, float("-inf")) > config.get(CONF_MAX_VALUE, float("inf")):
        raise cv.Invalid("min_value must not be greater than max_value")
    if not config[CONF_INTERNAL] and not all(name in config for name in RANGE):
        raise cv.Invalid(
            "With 'internal: false', Home Assistant shows this number too, and needs its "
            "'min_value', 'max_value' and 'step' for that"
        )
    return config


# Home Assistant knows the range and refuses what is outside of it. The device only needs one to show a slider
CONFIG_SCHEMA = cv.All(
    number.number_schema(HomeAssistantNumber)
    .extend(control_schema("input_number", "number"))
    .extend(
        {
            cv.Optional(CONF_MIN_VALUE): cv.float_,
            cv.Optional(CONF_MAX_VALUE): cv.float_,
            cv.Optional(CONF_STEP): cv.positive_float,
        }
    ),
    _range,
)


async def to_code(config: ConfigType) -> None:
    var = await number.new_number(
        config,
        min_value=config.get(CONF_MIN_VALUE, float("nan")),
        max_value=config.get(CONF_MAX_VALUE, float("nan")),
        step=config.get(CONF_STEP, float("nan")),
    )
    cg.add(var.set_action(f"{domain_of(config)}.set_value"))
    await control(var, config)
