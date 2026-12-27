"""Keeps the entities of a device that was on Wi-Fi with ESPHome before, or on another board.

Home Assistant then has it twice, and automations, dashboards and the history look at the old one.
What was on Wi-Fi before is the same board, so it has the same MAC address. For another board, a
person says which one it replaces.
"""

import asyncio
from collections import Counter
from collections.abc import Iterable
from dataclasses import dataclass
from typing import Any

from homeassistant.components import automation, script
from homeassistant.config_entries import SOURCE_IGNORE, ConfigEntry
from homeassistant.core import HomeAssistant, callback
from homeassistant.helpers import device_registry as dr, entity_registry as er

from .handover import ESPHOME

# What people can set on an entity, apart from its ID and its options
SETTINGS = ("aliases", "area_id", "device_class", "hidden_by", "icon", "labels", "name")


REMOVE_TIMEOUT = 10  # seconds, until the entities of a forgotten device are gone


@dataclass(frozen=True)
class Before:
    """What Home Assistant still has of the old device."""

    entry: ConfigEntry | None  # of ESPHome's integration, if it was there
    device: dr.DeviceEntry
    pairs: list[tuple[er.RegistryEntry, er.RegistryEntry]]  # the old entity and the new one
    gone: list[er.RegistryEntry]  # the old ones that the device doesn't have any more
    users: list[str]  # automations and scripts that use the old device itself

    def snapshot(self, hass: HomeAssistant) -> dict[str, Any]:
        """Return what the page shows."""
        return {
            "name": self.device.name_by_user
            or self.device.name
            or (self.entry.title if self.entry else ""),
            "kept": [old.entity_id for old, _ in self.pairs],
            "gone": [old.name or old.original_name or old.entity_id for old in self.gone],
            "users": sorted(
                state.name if (state := hass.states.get(user)) else user for user in self.users
            ),
        }


@callback
def async_find_before(hass: HomeAssistant, mac: str, device_id: str | None) -> Before | None:
    """Return what there is of the device with this MAC address, unless ESPHome still reaches it."""
    address = dr.format_mac(mac)
    entry = hass.config_entries.async_entry_for_domain_unique_id(ESPHOME, address)
    if device_id is None or entry is None or entry.source == SOURCE_IGNORE:
        return None
    if getattr(getattr(entry, "runtime_data", None), "available", False):
        return None
    devices = dr.async_entries_for_config_entry(dr.async_get(hass), entry.entry_id)
    connection = (dr.CONNECTION_NETWORK_MAC, address)
    device = next((d for d in devices if connection in getattr(d, "connections", ())), None)
    if device is None:
        return None
    olds = er.async_entries_for_config_entry(er.async_get(hass), entry.entry_id)
    return _compare(hass, entry, device, devices, olds, device_id)


@callback
def async_find_replaced(hass: HomeAssistant, old_id: str, device_id: str) -> Before:
    """Return what a device can take over from another one, both by their IDs in the registry."""
    device = dr.async_get(hass).async_get(old_id)
    olds = er.async_entries_for_device(er.async_get(hass), old_id, include_disabled_entities=True)
    return _compare(hass, None, device, [device], olds, device_id)


def _compare(
    hass: HomeAssistant,
    entry: ConfigEntry | None,
    device: dr.DeviceEntry,
    devices: list[dr.DeviceEntry],
    olds: list[er.RegistryEntry],
    device_id: str,
) -> Before:
    new = _by_name(
        er.async_entries_for_device(
            er.async_get(hass), device_id, include_disabled_entities=True
        ),
        dr.async_get(hass).async_get(device_id),
    )
    old = _by_name(olds, device)
    pairs = [(entity, new[name]) for name, entity in old.items() if name in new]
    kept = {entity.entity_id for entity, _ in pairs}
    return Before(
        entry,
        device,
        pairs,
        [entity for entity in olds if entity.entity_id not in kept],
        [
            user
            for d in devices
            for find in (automation.automations_with_device, script.scripts_with_device)
            for user in find(hass, d.id)
        ],
    )


def _by_name(
    entities: Iterable[er.RegistryEntry], device: dr.DeviceEntry
) -> dict[tuple[str, str], er.RegistryEntry]:
    """Return the entities by their kind and their own name, without those that share it."""

    def name_of(entity: er.RegistryEntry) -> tuple[str, str]:
        # One without a name is the main one, and is called like the device
        return entity.domain, (entity.original_name or device.name or "").casefold()

    entities = list(entities)
    count = Counter(map(name_of, entities))
    return {name: entity for entity in entities if count[name := name_of(entity)] == 1}


async def async_wait_until_gone(hass: HomeAssistant, before: Before) -> None:
    """Wait until MQTT has removed a forgotten device, and remove what it leaves behind."""
    entities = er.async_get(hass)

    def rest() -> list[er.RegistryEntry]:
        return er.async_entries_for_device(
            entities, before.device.id, include_disabled_entities=True
        )

    old_ids = [old.entity_id for old, _ in before.pairs]
    try:
        async with asyncio.timeout(REMOVE_TIMEOUT):
            # An ID is free only after its state is gone, too
            while rest() or any(map(hass.states.get, old_ids)):
                await asyncio.sleep(0.05)
    except TimeoutError:
        for old in rest():
            entities.async_remove(old.entity_id)


async def async_keep_entities(hass: HomeAssistant, before: Before, device_id: str) -> None:
    """Remove the old device, and give its entity IDs and settings to the new one."""
    if before.entry:
        await hass.config_entries.async_remove(before.entry.entry_id)
    else:
        await async_wait_until_gone(hass, before)
    entities = er.async_get(hass)
    for old, new in before.pairs:
        if new.entity_id in entities.entities:  # or it went meanwhile
            _async_keep(entities, old, new)
    devices = dr.async_get(hass)
    if device := devices.async_get(device_id):
        devices.async_update_device(
            device_id,
            # Somebody may have chosen a new name right after the pairing
            name_by_user=device.name_by_user or before.device.name_by_user,
            area_id=device.area_id or before.device.area_id,
            labels=device.labels | before.device.labels,
        )


@callback
def _async_keep(
    entities: er.EntityRegistry, old: er.RegistryEntry, new: er.RegistryEntry
) -> None:
    settings = {key: value for key in SETTINGS if (value := getattr(old, key))}
    if old.disabled_by is er.RegistryEntryDisabler.USER:
        settings["disabled_by"] = old.disabled_by
    entities.async_update_entity(new.entity_id, new_entity_id=old.entity_id, **settings)
    for domain, options in old.options.items():
        # The others are from the integration, and not from a person
        chosen = {key: v for key, v in options.items() if not key.startswith("suggested_")}
        if chosen and not domain.endswith(".private"):
            both = {**new.options.get(domain, {}), **chosen}
            entities.async_update_entity_options(old.entity_id, domain, both)
