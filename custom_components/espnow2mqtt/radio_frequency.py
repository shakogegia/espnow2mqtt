"""The radios of devices, for the integrations that know what a remote for 433 MHz sends.

radios.py says which there are.
"""

import asyncio
from typing import TYPE_CHECKING, Any, override

from homeassistant.components import mqtt, radio_frequency
from homeassistant.components.radio_frequency import (
    ModulationType,
    RadioFrequencyCommand,
    RadioFrequencyTransmitterEntity,
)
from homeassistant.const import EntityCategory
from homeassistant.core import HomeAssistant, callback
from homeassistant.helpers import device_registry as dr
from homeassistant.helpers.dispatcher import async_dispatcher_connect
from homeassistant.helpers.entity import Entity
from homeassistant.helpers.entity_platform import (
    AddConfigEntryEntitiesCallback,
    async_get_current_platform,
)

from .const import SIGNAL_CHANGED
from .errors import error
from .model import integer, json_object
from .radios import SIGNAL_RADIOS, Radio, Radios

if TYPE_CHECKING:
    from . import HubConfigEntry

PARALLEL_UPDATES = 0

MAX_BYTES = 1980  # of a signal, kMaxContent of the library
MAX_TIMES = 255  # that a device sends a signal, which is one byte
ANY_FREQUENCY = (0, 0xFFFFFFFF)  # of a radio that doesn't say which it has
# What the library calls the modulations
MODULATIONS = {ModulationType.OOK: "OOK"}


async def async_setup_entry(
    hass: HomeAssistant,
    entry: "HubConfigEntry",
    async_add_entities: AddConfigEntryEntitiesCallback,
) -> None:
    """Have an entity for each radio, now and later."""
    radios = entry.runtime_data.radios
    platform = async_get_current_platform()
    shown: dict[str, _RadioEntity] = {}
    one_at_a_time = asyncio.Lock()

    async def follow() -> None:
        async with one_at_a_time:
            found = radios.all()
            for unique_id, entity in list(shown.items()):
                if entity.radio != found.get(unique_id):
                    del shown[unique_id]
                    if entity.platform:  # not if a person has disabled it
                        await entity.async_remove()
            new = {
                unique_id: kind(hass, radios, radio)
                for unique_id, radio in found.items()
                if unique_id not in shown and (kind := KINDS.get(radio.config.get("schema")))
            }
            shown.update(new)
            await platform.async_add_entities(list(new.values()))

    @callback
    def on_change() -> None:
        entry.async_create_task(hass, follow())

    radios.has_platform = True
    entry.async_on_unload(async_dispatcher_connect(hass, SIGNAL_RADIOS, on_change))
    await follow()


class _RadioEntity(Entity):
    """What the transmitters and the receivers have in common."""

    _attr_has_entity_name = True

    def __init__(self, hass: HomeAssistant, radios: Radios, radio: Radio) -> None:
        """Take what the bridge says about it."""
        config = radio.config
        self.radio = radio
        self._radios = radios
        # The device is one of MQTT, so this can't describe it with a device_info
        self.device_entry = dr.async_get(hass).async_get(radio.device_id)
        self._attr_unique_id = config["unique_id"]
        self._attr_name = config.get("name")  # without one, it is called like the device
        self._attr_icon = config.get("icon")
        self._attr_entity_registry_enabled_default = config.get("enabled_by_default", True)
        if config.get("entity_category") in list(EntityCategory):
            self._attr_entity_category = EntityCategory(config["entity_category"])
        self._attr_available = radios.is_available(radio.mac)

    @property
    def supported_frequency_ranges(self) -> list[tuple[int, int]]:
        """Return from which frequency to which it works, in Hz."""
        ends = [integer(self.radio.config.get(f"{end}_frequency")) for end in ("min", "max")]
        return [ANY_FREQUENCY if None in ends else tuple(ends)]

    @override
    async def async_added_to_hass(self) -> None:
        for signal in (SIGNAL_CHANGED, SIGNAL_RADIOS):  # of its bridge, and of the device
            self.async_on_remove(async_dispatcher_connect(self.hass, signal, self._on_change))
        self._on_change()

    @callback
    def _on_change(self) -> None:
        before = self._attr_available
        self._attr_available = self._radios.is_available(self.radio.mac)
        if before != self._attr_available:
            self.async_write_ha_state()


class _Transmitter(_RadioEntity, RadioFrequencyTransmitterEntity):
    """Sends the signals of other integrations."""

    @override
    async def async_send_command(self, command: RadioFrequencyCommand) -> None:
        if not (modulation := MODULATIONS.get(command.modulation)):
            raise error("radio_modulation", modulation=str(command.modulation))
        timings = [timing for timing in command.get_raw_timings() if timing]
        if _size(timings) > MAX_BYTES:
            raise error("radio_too_long", count=str(len(timings)))
        self._radios.need_bridge(self.radio.mac)
        # The device repeats it by itself, because the pauses between have to be right
        times = min(command.repeat_count + 1, MAX_TIMES)
        payload = ",".join(map(str, (modulation, command.frequency, times, *timings)))
        await mqtt.async_publish(self.hass, self.radio.config["command_topic"], payload, qos=1)


def _size(timings: list[int]) -> int:
    """Return how many bytes a device gets for a signal, with 7 bits of a time in each."""
    numbers = sum(max(1, -(-abs(timing).bit_length() // 7)) for timing in timings)
    return numbers + 7  # the modulation, the repeats and the frequency


KINDS: dict[Any, type[_RadioEntity]] = {"transmitter": _Transmitter}

# Home Assistant 2026.10 has only transmitters
if hasattr(radio_frequency, "RadioFrequencyReceiverEntity"):

    class _Receiver(_RadioEntity, radio_frequency.RadioFrequencyReceiverEntity):
        """Gives what a device hears to other integrations."""

        @override
        async def async_added_to_hass(self) -> None:
            await super().async_added_to_hass()
            self.async_on_remove(
                await mqtt.async_subscribe(
                    self.hass, self.radio.config["state_topic"], self._on_signal, qos=1
                )
            )

        @callback
        def _on_signal(self, msg: mqtt.ReceiveMessage) -> None:
            heard = json_object(msg.payload)
            timings = heard.get("timings")
            # A retained one is from before, and nobody presses a button now
            if msg.retain or not isinstance(timings, list) or None in map(integer, timings):
                return
            modulation = {name: kind for kind, name in MODULATIONS.items()}.get(
                heard.get("modulation")
            )
            if modulation is None:
                return
            low, high = self.supported_frequency_ranges[0]
            self._handle_received_signal(
                radio_frequency.RadioFrequencyReceivedSignal(
                    timings=timings,
                    # A receiver for only one frequency doesn't say it each time
                    frequency=integer(heard.get("frequency")) or (low if low == high else None),
                    modulation=modulation,
                )
            )

    KINDS["receiver"] = _Receiver
