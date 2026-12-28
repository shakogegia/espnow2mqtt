from esphome.components import text_sensor
from esphome.types import ConfigType

from ..const import espnow2mqtt_device_ns
from ..home_assistant import STATE_SCHEMA, StateListener, follow_state

DEPENDENCIES = ["espnow2mqtt_device"]

HomeAssistantTextSensor = espnow2mqtt_device_ns.class_(
    "HomeAssistantTextSensor", text_sensor.TextSensor, StateListener
)

CONFIG_SCHEMA = text_sensor.text_sensor_schema(HomeAssistantTextSensor).extend(STATE_SCHEMA)


async def to_code(config: ConfigType) -> None:
    await follow_state(await text_sensor.new_text_sensor(config), config)
