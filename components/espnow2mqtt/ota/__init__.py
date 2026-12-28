from typing import Any

import esphome.codegen as cg
from esphome.components.ota import BASE_OTA_SCHEMA, OTAComponent, ota_to_code
import esphome.config_validation as cv
from esphome.const import CONF_ID
from esphome.core import coroutine_with_priority
from esphome.coroutine import CoroPriority
import esphome.final_validate as fv
from esphome.types import ConfigType

from .. import CONF_CONNECTION, USB, UsbConnection, espnow2mqtt_ns

DEPENDENCIES = ["espnow2mqtt"]

CONF_MANIFEST = "manifest"
CONF_USB_CONNECTION_ID = "usb_connection_id"

UsbUpdate = espnow2mqtt_ns.class_("UsbUpdate", OTAComponent)


def _manifest(value: Any) -> str:
    value = cv.url(value)
    if not value.startswith("https://"):
        raise cv.Invalid(
            "The address must start with https://, so that nobody on the way can change the firmware"
        )
    return value


CONFIG_SCHEMA = (
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(UsbUpdate),
            cv.GenerateID(CONF_USB_CONNECTION_ID): cv.use_id(UsbConnection),
            cv.Required(CONF_MANIFEST): _manifest,
        }
    )
    .extend(BASE_OTA_SCHEMA)
    .extend(cv.COMPONENT_SCHEMA)
)


def _final_validate(config: ConfigType) -> ConfigType:
    if fv.full_config.get()["espnow2mqtt"][CONF_CONNECTION] != USB:
        raise cv.Invalid(f"This is for a bridge with '{CONF_CONNECTION}: {USB}'")
    return config


FINAL_VALIDATE_SCHEMA = _final_validate


@coroutine_with_priority(CoroPriority.OTA_UPDATES)
async def to_code(config: ConfigType) -> None:
    var = cg.new_Pvariable(config[CONF_ID])
    await ota_to_code(var, config)
    await cg.register_component(var, config)
    cg.add(var.set_manifest(config[CONF_MANIFEST]))
    connection = await cg.get_variable(config[CONF_USB_CONNECTION_ID])
    cg.add(connection.set_update(var))
