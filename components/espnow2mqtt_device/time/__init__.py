import esphome.codegen as cg
from esphome.components import time as time_
import esphome.config_validation as cv
from esphome.const import CONF_DEVICE, CONF_ID
from esphome.types import ConfigType

from ..const import Espnow2MqttDevice, espnow2mqtt_device_ns

DEPENDENCIES = ["espnow2mqtt_device"]

BridgeTime = espnow2mqtt_device_ns.class_("BridgeTime", time_.RealTimeClock)

CONFIG_SCHEMA = time_.TIME_SCHEMA.extend(
    {
        cv.GenerateID(): cv.declare_id(BridgeTime),
        cv.GenerateID(CONF_DEVICE): cv.use_id(Espnow2MqttDevice),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config: ConfigType) -> None:
    var = cg.new_Pvariable(config[CONF_ID])
    await time_.register_time(var, config)
    await cg.register_component(var, config)
    device = await cg.get_variable(config[CONF_DEVICE])
    cg.add(device.set_time(var))
    cg.add_define("USE_ESPNOW2MQTT_TIME")
