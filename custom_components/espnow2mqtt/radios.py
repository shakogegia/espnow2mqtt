"""Which radios the devices have, such as a transmitter for remotes of 433 MHz.

Home Assistant's MQTT integration has no radio, and it refuses a device with something that it
doesn't know. So the bridge lists the radios of a device in a message of their own, and
radio_frequency.py makes an entity of each, on the device that MQTT made.
"""

from collections.abc import Callable
import contextlib
from dataclasses import dataclass
import logging
import re
from typing import Any

from homeassistant.components import mqtt
from homeassistant.config_entries import ConfigEntry, ConfigEntryState, OperationNotAllowed
from homeassistant.core import CALLBACK_TYPE, Event, HomeAssistant, callback
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers import device_registry as dr, entity_registry as er
from homeassistant.helpers.dispatcher import async_dispatcher_send
from homeassistant.setup import async_setup_component

from .const import DOMAIN
from .model import json_object

RADIO_FREQUENCY = "radio_frequency"
SIGNAL_RADIOS = f"{DOMAIN}_radios"  # a radio came or went, or can be reached again

TOPIC = re.compile(rf"{DOMAIN}/([0-9a-f]{{12}})/(radio|reachable)")

_LOGGER = logging.getLogger(__name__)


@dataclass(frozen=True)
class Radio:
    """A transmitter or a receiver of a device."""

    mac: str
    device_id: str  # in the registry, where MQTT has put the device
    config: dict[str, Any]  # what the bridge says about it, in the words of MQTT discovery


class Radios:
    """The radios of all devices."""

    def __init__(
        self,
        hass: HomeAssistant,
        entry: ConfigEntry,
        need_bridge: Callable[[str], object],
        changed: Callable[[], None],
    ) -> None:
        """Start with nothing. need_bridge raises if the bridge of a device can't take anything."""
        self._hass = hass
        self._entry = entry
        self.need_bridge = need_bridge
        self._changed = changed
        self._configs: dict[str, dict[str, dict[str, Any]]] = {}  # by the device and the key
        self._forgotten: set[str] = set()  # the devices that MQTT is removing
        self._gone: set[str] = set()  # the devices that don't answer their bridge
        self._loads = False
        self.has_platform = False

    async def async_subscribe(self) -> CALLBACK_TYPE:
        """Follow the radios until the returned function is called."""
        unsubscribe = [
            *[
                await mqtt.async_subscribe(
                    self._hass, f"{DOMAIN}/+/{topic}", self._on_message, qos=1
                )
                for topic in ("radio", "reachable")
            ],
            # Home Assistant hears of a device and of its radios in any order
            self._hass.bus.async_listen(dr.EVENT_DEVICE_REGISTRY_UPDATED, self._on_registry),
            self._hass.bus.async_listen(er.EVENT_ENTITY_REGISTRY_UPDATED, self._on_entities),
            self._entry.async_on_state_change(self._load),
        ]

        @callback
        def stop() -> None:
            for one in unsubscribe:
                one()

        return stop

    @callback
    def configs(self, mac: str) -> dict[str, dict[str, Any]]:
        """Return what the bridge says about the radios of a device, by their keys."""
        return self._configs.get(mac, {})

    @callback
    def all(self) -> dict[str, Radio]:
        """Return the radios of all devices that MQTT has made, by their unique IDs."""
        return {
            config["unique_id"]: Radio(mac, device.id, config)
            for mac, configs in self._configs.items()
            if mac not in self._forgotten and (device := self._device(mac))
            for config in configs.values()
        }

    @callback
    def is_available(self, mac: str) -> bool:
        """Return if a device and its bridge are both there."""
        try:
            self.need_bridge(mac)
        except HomeAssistantError:
            return False
        return mac not in self._gone

    @callback
    def async_welcome(self, mac: str) -> None:
        """Show the radios of a device that its bridge announces, also if it was forgotten."""
        if mac in self._forgotten:
            self._forgotten.remove(mac)
            async_dispatcher_send(self._hass, SIGNAL_RADIOS)

    @callback
    def async_forget(self, mac: str) -> None:
        """Remove the radios of a device that its bridge has forgotten."""
        self._forgotten.add(mac)
        self._remove_others(mac, set())

    @callback
    def _on_message(self, msg: mqtt.ReceiveMessage) -> None:
        if not (found := TOPIC.fullmatch(msg.topic)):
            return
        mac, what = found.groups()
        if what == "reachable":
            before = mac in self._gone
            (self._gone.add if msg.payload == "offline" else self._gone.discard)(mac)
            if before == (mac in self._gone) or mac not in self._configs:
                return
        else:
            self._configs[mac] = {
                key: config
                for key, config in json_object(msg.payload).items()
                if isinstance(config, dict)
                and config.get("platform") == RADIO_FREQUENCY
                and isinstance(config.get("unique_id"), str)
            }
            if not self._configs[mac]:
                del self._configs[mac]
            self._remove_others(mac, {c["unique_id"] for c in self.configs(mac).values()})
            self._load()
            self._changed()
        async_dispatcher_send(self._hass, SIGNAL_RADIOS)

    @callback
    def _on_registry(self, event: Event[dr.EventDeviceRegistryUpdatedData]) -> None:
        if event.data["action"] == "remove":
            # Its radios are not of MQTT, so they would stay. Those that the bridge still has
            # come back with the device.
            for domain, identifier in event.data["device"]["identifiers"]:
                mac = identifier.removeprefix(f"{DOMAIN}_")
                if domain == mqtt.DOMAIN and mac not in self._configs:
                    self._remove_others(mac, set())
        if self._configs:
            async_dispatcher_send(self._hass, SIGNAL_RADIOS)

    @callback
    def _on_entities(self, event: Event[er.EventEntityRegistryUpdatedData]) -> None:
        """Remove the radios of a device that has nothing else left.

        MQTT removes its device together with the last entity, unless something else is still on
        it. So the radios go first, and the device stays the business of MQTT.
        """
        if event.data["action"] != "remove":
            return
        entities = er.async_get(self._hass)
        radios = [
            entity
            for entity in er.async_entries_for_config_entry(entities, self._entry.entry_id)
            if entity.domain == RADIO_FREQUENCY and entity.device_id
        ]
        for device_id in {radio.device_id for radio in radios}:
            on_device = er.async_entries_for_device(
                entities, device_id, include_disabled_entities=True
            )
            if all(entity in radios for entity in on_device):
                for radio in on_device:
                    entities.async_remove(radio.entity_id)

    def _remove_others(self, mac: str, stay: set[str]) -> None:
        """Remove what Home Assistant has of the radios of a device, apart from these."""
        entities = er.async_get(self._hass)
        for entity in er.async_entries_for_config_entry(entities, self._entry.entry_id):
            if (
                entity.domain == RADIO_FREQUENCY
                and entity.unique_id.startswith(f"{DOMAIN}_{mac}_")
                and entity.unique_id not in stay
            ):
                entities.async_remove(entity.entity_id)

    def _device(self, mac: str) -> dr.DeviceEntry | None:
        # The devices of a bridge belong to Home Assistant's MQTT integration
        if not (entries := self._hass.config_entries.async_entries(mqtt.DOMAIN)):
            return None
        return dr.async_get(self._hass).async_get_device_by_identifier(
            (mqtt.DOMAIN, f"{DOMAIN}_{mac}"), entries[0].entry_id
        )

    @callback
    def _load(self) -> None:
        """Make entities as soon as there is a radio. Most homes have none."""
        if self._configs and not self._loads and self._entry.state is ConfigEntryState.LOADED:
            self._loads = True
            self._hass.async_create_task(self._async_load())

    async def _async_load(self) -> None:
        # This installs what radio_frequency.py imports
        if not await async_setup_component(self._hass, RADIO_FREQUENCY, {}):
            _LOGGER.error("Home Assistant can't start its integration for radios")
            return
        with contextlib.suppress(OperationNotAllowed):  # it was unloaded meanwhile
            await self._hass.config_entries.async_forward_entry_setups(
                self._entry, [RADIO_FREQUENCY]
            )
