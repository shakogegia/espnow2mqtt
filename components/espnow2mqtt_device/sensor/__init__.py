import esphome.codegen as cg
from esphome.components import sensor
from esphome.types import ConfigType

from .. import espnow2mqtt_device_ns
from ..home_assistant import STATE_SCHEMA, StateListener, follow_state

DEPENDENCIES = ["espnow2mqtt_device"]

HomeAssistantSensor = espnow2mqtt_device_ns.class_(
    "HomeAssistantSensor", sensor.Sensor, StateListener
)

CONFIG_SCHEMA = sensor.sensor_schema(HomeAssistantSensor, accuracy_decimals=1).extend(STATE_SCHEMA)


async def to_code(config: ConfigType) -> None:
    await follow_state(await sensor.new_sensor(config), config)
