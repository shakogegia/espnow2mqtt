"""The keys of entities, and the YAML that every entity of a list has."""

from typing import Any

import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_KEY
from esphome.cpp_generator import MockObj
from esphome.types import ConfigType

from .const import CONF_OPTIONAL, KEY_PATTERN, MAX_STRING, READING_LISTS, RESERVED_PREFIX


def _key(value: Any) -> str:
    value = cv.string_strict(value)
    if not KEY_PATTERN.fullmatch(value) or value.startswith(RESERVED_PREFIX):
        raise cv.Invalid(
            f"'{value}' can't be a key. Use 1 to 32 characters from a-z, 0-9 and _, "
            f"and don't start with {RESERVED_PREFIX}"
        )
    return value


def _add_key(config: ConfigType) -> ConfigType:
    if CONF_KEY in config:
        return config
    try:
        return {**config, CONF_KEY: _key(config[CONF_ID].id.lower())}
    except cv.Invalid as err:
        raise cv.Invalid(f"{err}. Give this entity another one with 'key:'") from err


def _entity_schema(name: str, entity_class: MockObj) -> cv.Schema:
    return cv.maybe_simple_value(
        {
            cv.Required(CONF_ID): cv.use_id(entity_class),
            cv.Optional(CONF_KEY): _key,
            **({cv.Optional(CONF_OPTIONAL): cv.boolean} if name in READING_LISTS else {}),
        },
        _add_key,
        key=CONF_ID,
    )


def _short_text(value: Any) -> str:
    value = cv.string_strict(value)
    if not 0 < len(value.encode()) <= MAX_STRING:
        raise cv.Invalid(f"This text must have 1 to {MAX_STRING} bytes")
    return value
