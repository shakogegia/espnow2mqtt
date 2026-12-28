"""What single values in the YAML may be."""

import base64
import binascii
import logging
from typing import Any

import esphome.config_validation as cv
from esphome.core import CORE
from esphome.types import ConfigType

from .const import (
    CONF_ACCEPT_RISK,
    CONF_UPDATES,
    KEY_PATTERN,
    MAX_PAIRING_CODE,
    MAX_VERSION,
    NAME_PATTERN,
    PUBLIC_KEY_SIZE,
    SAFE_PAIRING_CODE,
)

_LOGGER = logging.getLogger(__name__)


def _pairing_code(value: Any) -> str:
    value = cv.string_strict(value)
    if not 0 < len(value.encode()) <= MAX_PAIRING_CODE:
        raise cv.Invalid(f"The pairing code must have 1 to {MAX_PAIRING_CODE} bytes")
    if len(value) < SAFE_PAIRING_CODE:
        _LOGGER.warning(
            "The pairing code is short, so an attacker could guess it. Use %d random digits or more",
            SAFE_PAIRING_CODE,
        )
    return value


def _dotted_name(value: Any) -> str:
    value = cv.string_strict(value)
    parts = value.split(".")
    if len(parts) != 2 or not all(NAME_PATTERN.fullmatch(part) for part in parts):
        raise cv.Invalid(f"'{value}' must look like light.desk, in lowercase")
    return value


def _attribute(value: Any) -> str:
    value = cv.string_strict(value)
    if not NAME_PATTERN.fullmatch(value) or value == "state":
        raise cv.Invalid(
            f"'{value}' can't be watched. An attribute has only a-z, 0-9 and _, "
            "and the state itself needs no attribute"
        )
    return value


def _product(value: Any) -> str:
    value = cv.string_strict(value)
    if not KEY_PATTERN.fullmatch(value):
        raise cv.Invalid(
            f"'{value}' can't be a product. Use 1 to 32 characters from a-z, 0-9 and _"
        )
    return value


def _version(value: Any) -> str:
    value = cv.string_strict(value)  # YAML reads 1.10 as the number 1.1
    if len(value.encode()) > MAX_VERSION:
        raise cv.Invalid(f"The version can have at most {MAX_VERSION} bytes")
    return value


def _public_key(value: Any) -> str:
    value = cv.string_strict(value)
    try:
        key = base64.b64decode(value, validate=True)
    except binascii.Error:
        key = b""
    if len(key) != PUBLIC_KEY_SIZE or key[0] != 4 or base64.b64encode(key).decode() != value:
        raise cv.Invalid(
            "This is not a public key. The device's page under ESP-NOW in Home Assistant has "
            "yours, or: tools/ota.py key"
        )
    return value


RISK = (
    "An ESP8266 can't go back to its old firmware. If the new one doesn't work, or the power fails "
    "while it is installed, the device stays dead until you connect it to a computer over USB"
)


def _accept_risk(updates: ConfigType) -> ConfigType:
    """Refuse updates on a chip without a way back, until the user has read what can happen."""
    if CORE.is_esp8266 and not updates[CONF_ACCEPT_RISK]:
        raise cv.Invalid(
            f"{RISK}. To use updates over ESP-NOW anyway, add '{CONF_ACCEPT_RISK}: true' below "
            f"'{CONF_UPDATES}'. More on https://shakogegia.github.io/espnow2mqtt/updates#esp8266"
        )
    return updates
