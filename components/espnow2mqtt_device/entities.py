"""Which entities a config has, with their keys and names, and how much room their
description takes.
"""

from collections.abc import Iterator
from itertools import chain, count
import logging
import re
from typing import Any
import unicodedata
import zlib

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import (
    CONF_ACTION,
    CONF_ACTIONS,
    CONF_ASSUMED_STATE,
    CONF_ATTRIBUTE,
    CONF_DEVICE_ID,
    CONF_DEVICES,
    CONF_DISABLED_BY_DEFAULT,
    CONF_ENTITY_ID,
    CONF_ESPHOME,
    CONF_FREQUENCY,
    CONF_ICON,
    CONF_ID,
    CONF_INTERNAL,
    CONF_KEY,
    CONF_MODE,
    CONF_NAME,
    CONF_PLATFORM,
    CONF_SWITCHES,
    CONF_VARIABLES,
)
from esphome.core import CORE, ID
from esphome.cpp_generator import MockObjClass
from esphome.helpers import slugify
from esphome.types import ConfigType

from .const import (
    CHOICES,
    CONF_FLASH_LIGHTS,
    CONF_INFRARED,
    CONF_LIGHTS,
    CONF_LIVE_LOG,
    CONF_OPTIONAL,
    CONF_PRESENCE,
    CONF_RECEIVER,
    CONF_RELAY,
    CONF_REMOTE_RECEIVER_ID,
    CONF_REMOTE_TRANSMITTER_ID,
    CONF_TRANSMITTER,
    CONF_WATCH,
    DESCRIBED,
    DOMAIN,
    ENTITY_LISTS,
    FIXED_SIZES,
    HEADER_SIZE,
    HINTS,
    HINTS_SIZE,
    MAX_CHOICES,
    MAX_ENTITIES,
    MAX_KEY,
    MAX_OPTIONAL,
    MAX_STRING,
    MAX_WATCHED,
    OWN_ENTITIES,
    RESERVED_PREFIX,
    TAG_SCANNER,
    EsphomeInfrared,
    Infrared,
)
from .own_entities import OWN_ENTITY_LISTS

_LOGGER = logging.getLogger(__name__)


def _all_entities(value: Any) -> Iterator[ConfigType]:
    """Yield every entity of a configuration, also those in a sensor's."""
    if isinstance(value, list):
        for item in value:
            yield from _all_entities(item)
    elif isinstance(value, dict):
        id_ = value.get(CONF_ID)
        if (
            isinstance(id_, ID)
            and id_.is_declaration
            and isinstance(id_.type, MockObjClass)
            and id_.type.inherits_from(cg.EntityBase)
        ):
            yield value
        for item in value.values():
            yield from _all_entities(item)


def _is_shown(entity: ConfigType) -> bool:
    # ESPHome makes an entity without a name internal
    return CONF_NAME in entity and not entity.get(CONF_INTERNAL)


def _kind(entity: ConfigType) -> str | None:
    """Return the list that an entity belongs in, if there is one."""
    kinds = (
        name for name, kind in ENTITY_LISTS.items() if entity[CONF_ID].type.inherits_from(kind)
    )
    return next(kinds, None)


def _has_action(value: Any, *actions: str) -> bool:
    """Return if an automation in the configuration has one of our actions."""
    if isinstance(value, list):
        return any(_has_action(item, *actions) for item in value)
    return isinstance(value, dict) and any(
        name in [f"{DOMAIN}.{action}" for action in actions] or _has_action(item, *actions)
        for name, item in value.items()
    )


def _others(full_config: ConfigType) -> list[ConfigType]:
    return [
        entity
        for name, component in full_config.items()
        if name != DOMAIN
        for entity in _all_entities(component)
        if _is_shown(entity)
    ]


def _is_automatic(config: ConfigType) -> bool:
    return not _entities(config)


def _loses_letters(name: str, key: str) -> bool:
    """Return if a name is in another alphabet, so that its key doesn't say what it is."""
    # A single one is often part of a unit, such as µg
    lost = sum(
        char.isalpha() and not unicodedata.name(char, "").startswith("LATIN") for char in name
    )
    return lost > 1 or not key.strip("_") or (lost > 0 and not re.search("[a-z]", key))


def _full_name(entity: ConfigType, full_config: ConfigType) -> str:
    """Return the name with that of its sub-device, as describe() makes it."""
    name = entity.get(CONF_NAME) or ""
    if CONF_DEVICE_ID not in entity:
        return name
    devices = {device[CONF_ID].id: device for device in full_config[CONF_ESPHOME][CONF_DEVICES]}
    return f"{devices[entity[CONF_DEVICE_ID].id][CONF_NAME]} {name}".strip()


def _without_prefix(key: str) -> str:
    return re.sub(f"^({RESERVED_PREFIX})+", "", key)


def _automatic_key(entity: ConfigType, name: str, taken: set[str]) -> str:
    # An id that ESPHome made up changes with the order in the file
    id_ = entity[CONF_ID]
    text = id_.id.lower() if id_.is_manual else slugify(name)
    key = _without_prefix(re.sub(r"[^a-z0-9_]", "", text))[:MAX_KEY]
    if name and not id_.is_manual and _loses_letters(name, key):
        # Several names could end as the same key, and its number would depend on their order
        end = f"{zlib.crc32(name.encode()):08x}"
        start = _without_prefix(key[: MAX_KEY - len(end) - 1].strip("_"))
        key = f"{start}_{end}".removeprefix("_")
    key = key or "main"
    others = (f"{key[: MAX_KEY - 3]}_{number}" for number in count(2))
    return next(free for free in chain([key], others) if free not in taken)


def _as_infrared(entity: ConfigType) -> ConfigType | None:
    """Return what ESPHome's own infrared entity sends or hears with, as an entry of 'infrared'.

    ESPHome made the entity for its API. The one of this component uses the same transmitter or
    receiver, and the bridge knows it.
    """
    if not entity[CONF_ID].type.inherits_from(EsphomeInfrared) or entity.get(CONF_FREQUENCY):
        return None  # With a frequency, it is a radio
    if CONF_REMOTE_TRANSMITTER_ID in entity:
        return {CONF_TRANSMITTER: entity[CONF_REMOTE_TRANSMITTER_ID]}
    if CONF_REMOTE_RECEIVER_ID in entity:
        return {CONF_RECEIVER: entity[CONF_REMOTE_RECEIVER_ID]}
    return None  # Another platform than ir_rf_proxy


def _own_keys(config: ConfigType, full_config: ConfigType) -> set[str]:
    """Return the keys of what the device adds to the entities of the user."""
    keys = {TAG_SCANNER} if _has_action(full_config, "tag_scanned") else set()
    return keys | ({CONF_LIVE_LOG} if config[CONF_LIVE_LOG] else set())


def _with_all_entities(config: ConfigType, full_config: ConfigType) -> ConfigType:
    """Fill the lists with everything that has a name, because the user made none."""
    lists: ConfigType = {name: [] for name in (*ENTITY_LISTS, CONF_INFRARED)}
    keys = _own_keys(config, full_config) | {action[CONF_ACTION] for action in config[CONF_ACTIONS]}
    for entity in _others(full_config):
        name = _full_name(entity, full_config)
        if kind := _kind(entity):
            key = _automatic_key(entity, name, keys)
            keys.add(key)
            lists[kind].append({CONF_ID: entity[CONF_ID], CONF_KEY: key})
        elif remote := _as_infrared(entity):
            key = _automatic_key(entity, name, keys)
            keys.add(key)
            own = ID(f"{entity[CONF_ID].id}_through_the_bridge", is_declaration=True, type=Infrared)
            # A longer name is cut on the way, as that of every entity
            name = (name or _title(entity)).encode()[:MAX_STRING].decode(errors="ignore")
            icon = entity.get(CONF_ICON, "")
            lists[CONF_INFRARED].append(
                {CONF_ID: own, CONF_NAME: name, CONF_KEY: key, CONF_ICON: icon, **remote}
            )
    return _check_entities({**config, **lists}, automatic=True)


# The entities of the platform espnow2mqtt_device that follow a state of Home Assistant
STATE_PLATFORMS = ("sensor", "binary_sensor", "text_sensor", "switch", "number", "select", "text")
TIME_PATH = "bridge.time"  # kTimePath


def _watched_paths(config: ConfigType, full_config: ConfigType) -> list[str]:
    """Return what the device asks the bridge for, each path once."""
    watched = list(config[CONF_WATCH])
    for domain in STATE_PLATFORMS:
        watched += [e for e in full_config.get(domain, []) if e.get(CONF_PLATFORM) == DOMAIN]
    paths = [
        f"{watch[CONF_ENTITY_ID]}#{watch[CONF_ATTRIBUTE]}"
        if CONF_ATTRIBUTE in watch
        else watch[CONF_ENTITY_ID]
        for watch in watched
    ]
    if any(clock.get(CONF_PLATFORM) == DOMAIN for clock in full_config.get("time", [])):
        paths.append(TIME_PATH)
    return list(dict.fromkeys(paths))


def _check_watched(config: ConfigType, full_config: ConfigType) -> None:
    paths = _watched_paths(config, full_config)
    if (size := sum(1 + len(path) for path in paths)) > MAX_WATCHED:
        raise cv.Invalid(
            f"The device reads {len(paths)} states of Home Assistant, and their names take {size} "
            f"bytes. It names all of them in one packet, which has room for {MAX_WATCHED}. Read "
            "fewer states, or let Home Assistant put several into one template sensor"
        )


def _title(entity: ConfigType) -> str:
    return entity[CONF_NAME] or CORE.friendly_name or CORE.name


def _warn_about_the_rest(config: ConfigType, full_config: ConfigType) -> None:
    """Say which entities the user may miss in Home Assistant."""
    listed = {entity[CONF_ID].id for _, _, entity in _entities(config)}
    others = [e for e in _others(full_config) if e[CONF_ID].id not in listed]
    missing = [f"'{_title(e)}' to '{kind}'" for e in others if (kind := _kind(e))]
    # ESPHome's own infrared is in the list when its transmitter or receiver is
    used = {
        entity[part].id
        for entity in config[CONF_INFRARED]
        for part in (CONF_TRANSMITTER, CONF_RECEIVER)
        if part in entity
    }
    for entity in others:
        for part, id_ in (_as_infrared(entity) or {}).items():
            if id_.id not in used:
                missing.append(f"the {part} of '{_title(entity)}' to '{CONF_INFRARED}'")
    if missing:
        _LOGGER.warning(
            "Home Assistant gets only the entities in the lists of espnow2mqtt_device. "
            "To show the others, add %s. If you don't need them there, give them 'internal: true'",
            ", ".join(missing),
        )
    if unknown := [f"'{_title(e)}'" for e in others if _kind(e) is None and not _as_infrared(e)]:
        _LOGGER.warning(
            "espnow2mqtt_device can't show this kind of entity in Home Assistant: %s",
            ", ".join(unknown),
        )
    presses = any(e.get(CONF_PLATFORM) == DOMAIN for e in full_config.get("button", []))
    acts = _has_action(full_config, "call", "tag_scanned") or presses
    reads = any(path != TIME_PATH for path in _watched_paths(config, full_config))
    does_more = config[CONF_RELAY] or reads or config[CONF_ACTIONS] or acts
    if not listed and not others and not does_more:
        _LOGGER.warning(
            "Nothing on this device has a 'name', so Home Assistant only shows how well it is connected. "
            "Give a 'name' to each sensor, switch or the like that you want to see there"
        )


def _entities(config: ConfigType) -> list[tuple[str, int, ConfigType]]:
    return [
        (name, index, entity)
        for name in (*ENTITY_LISTS, *OWN_ENTITY_LISTS)
        for index, entity in enumerate(config[name])
    ]


def _too_many(count: int, actions: list, automatic: bool, own: str = "") -> str:
    """Say that the device has more entities than a bridge keeps, and what helps.

    `own` names what the device adds by itself.
    """
    what = "entities and actions" if actions else "entities"
    over = count - MAX_ENTITIES
    advice = (
        f"Give 'internal: true' to {over} that you don't need in Home Assistant"
        if automatic
        else f"Take {over} out of the lists"
    )
    return (
        f"A device can have {MAX_ENTITIES} {what}, not {count}. {own}{advice}. "
        "A device that needs all of them has to stay on its network"
    )


def _check_entities(config: ConfigType, automatic: bool = False) -> ConfigType:
    entities = _entities(config)
    # An action takes the place of an entity, though Home Assistant shows none for it
    actions = config[CONF_ACTIONS]
    if (count := len(entities) + len(actions)) > MAX_ENTITIES:
        raise cv.Invalid(_too_many(count, actions, automatic))
    if sum(entity.get(CONF_OPTIONAL, False) for _, _, entity in entities) > MAX_OPTIONAL:
        raise cv.Invalid(f"A device can have {MAX_OPTIONAL} optional entities")
    if len(config[CONF_PRESENCE]) > 1:
        raise cv.Invalid("A device can only be in one place", path=[CONF_PRESENCE, 1])
    seen: set[str] = set()
    for name, index, entity in entities:
        if (key := entity[CONF_KEY]) in seen:
            raise cv.Invalid(f"Two entities have the key '{key}'", path=[name, index])
        seen.add(key)
    for index, action in enumerate(actions):
        if (key := action[CONF_ACTION]) in seen:
            raise cv.Invalid(
                f"'{key}' is the key of an entity or the name of another action already",
                path=[CONF_ACTIONS, index, CONF_ACTION],
            )
        seen.add(key)
    return config


def _wire_size(text: Any) -> int:
    """Return how many bytes a text takes, with its length in front of it."""
    cut = str(text or "").encode()[:MAX_STRING].decode(errors="ignore")
    return 1 + len(cut.encode())


def _description_size(config: ConfigType, full_config: ConfigType) -> int:
    """Return how many bytes the device needs at least to describe itself, as encode() does it.

    What a light and the like can do is missing, because only the device knows that.
    """
    configs = {entity[CONF_ID].id: entity for entity in _all_entities(full_config)}
    size = HEADER_SIZE + _wire_size(CORE.friendly_name or CORE.name)
    for key in _own_keys(config, full_config):
        size += 3 + _wire_size(key) + _wire_size(OWN_ENTITIES[key])
    hints = 0
    for name, _, listed in _entities(config):
        if listed.get(CONF_OPTIONAL):
            continue
        entity = {**configs.get(listed[CONF_ID].id, {}), **listed}
        size += 3 + _wire_size(entity[CONF_KEY]) + _wire_size(_full_name(entity, full_config))
        size += sum(_wire_size(entity[field]) for field in DESCRIBED if entity.get(field))
        size += FIXED_SIZES.get(name, 0)
        size += sum(_wire_size(choice) for choice in entity.get(CHOICES.get(name), ()))
        hints += bool(
            entity.get(CONF_DISABLED_BY_DEFAULT)
            or str(entity.get(CONF_MODE)) in HINTS.get(name, ())
            or (name == CONF_SWITCHES and entity.get(CONF_ASSUMED_STATE))
            or (name == CONF_LIGHTS and config[CONF_FLASH_LIGHTS])
        )
    for action in config[CONF_ACTIONS]:
        # The name of an action is its key
        size += 3 + 2 * _wire_size(action[CONF_ACTION]) + 1
        size += sum(_wire_size(f"{name}:{kind}") for name, kind in action[CONF_VARIABLES].items())
    return size + (HINTS_SIZE + 2 * hints if hints else 0)


def _check_choices(config: ConfigType, full_config: ConfigType) -> None:
    configs = {entity[CONF_ID].id: entity for entity in _all_entities(full_config)}
    for name, index, listed in _entities(config):
        entity = {**configs.get(listed[CONF_ID].id, {}), **listed}
        if (count := len(entity.get(CHOICES.get(name), ()))) > MAX_CHOICES:
            raise cv.Invalid(
                f"'{_title(entity)}' has {count} options, but a device can send only {MAX_CHOICES}. "
                "Use fewer, or give it 'internal: true' if you don't need it in Home Assistant",
                path=[name, index],
            )
