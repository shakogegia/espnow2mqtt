from esphome.components import binary_sensor
from esphome.types import ConfigType

from ..const import espnow2mqtt_device_ns
from ..home_assistant import STATE_SCHEMA, StateListener, follow_state

DEPENDENCIES = ["espnow2mqtt_device"]

HomeAssistantBinarySensor = espnow2mqtt_device_ns.class_(
    "HomeAssistantBinarySensor", binary_sensor.BinarySensor, StateListener
)

CONFIG_SCHEMA = binary_sensor.binary_sensor_schema(HomeAssistantBinarySensor).extend(STATE_SCHEMA)


async def to_code(config: ConfigType) -> None:
    await follow_state(await binary_sensor.new_binary_sensor(config), config)
