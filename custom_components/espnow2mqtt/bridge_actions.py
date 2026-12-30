"""What somebody does with a bridge: pairing, its LED, its antenna, its channel and its firmware.

A bridge on a USB cable gets it over the cable, and another one over Wi-Fi, through the actions
that ESPHome's integration has for it.
"""

import asyncio
from collections.abc import Callable
import logging
from typing import TYPE_CHECKING, Any

from homeassistant.components import mqtt
from homeassistant.components.update import (
    ATTR_IN_PROGRESS,
    ATTR_INSTALLED_VERSION,
    ATTR_LATEST_VERSION,
)
from homeassistant.core import HomeAssistant
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers.entity_component import async_update_entity

from .channels import (
    EVERYWHERE,
    Experience,
    MoreChannels,
    experience,
    loads_from,
    more_channels,
    suggest,
)
from .const import DOMAIN, PERMIT_JOIN_SECONDS
from .errors import error, need_mqtt
from .esphome_bridge import HandoverError, async_call_bridge, name_with_action, update_of_bridge
from .handover import ACTION as LOGIN_ACTION, PLAIN_ACTION as OLD_LOGIN_ACTION, async_give_login
from .model import Bridge, Contact, Device, Pairing, integer
from .mqtt_login import stored_login
from .usb_bridge import UsbBridge
from .usb_bridges import UsbBridges, async_ask
from .usb_update import Release, async_install, async_newest_version, usb_update_entity

if TYPE_CHECKING:
    from .update import BridgeUpdate

_LOGGER = logging.getLogger(__name__)

ANTENNA_ACTION = "set_antenna"
CHANNEL_ACTION = "set_channel"
SCAN_ACTION = "scan_channels"
LED_ACTION = "set_led"
COLOR_LED_ACTION = "set_color_led"
NAME_ACTION = "set_name"

# How long the bridge has to stay reachable with another antenna. It tries one for 60 seconds.
ANTENNA_TEST = 10
# Seconds between two looks for updates, for somebody who opens the page again and again
LOOK_EVERY = 600


class BridgeActions:
    """Asks a bridge to do what the page offers for it."""

    def __init__(
        self,
        hass: HomeAssistant,
        bridges: dict[str, Bridge],
        bridge_ids: dict[str, tuple[str, str]],
        devices: dict[str, Device],
        contacts: dict[str, Contact],
        usb_bridges: UsbBridges,
        online_bridge: Callable[[str], Bridge],
        changed: Callable[[], None],
    ) -> None:
        """Take what the hub knows.

        "bridges" are by their name, and "bridge_ids" has the MAC address and the title of each.
        "devices" and "contacts" are by the MAC address of the device. "online_bridge" returns
        the bridge with a name if it is online, or raises an error for the person. Call "changed"
        when the page has something new to show.
        """
        self._hass = hass
        self._bridges = bridges
        self._bridge_ids = bridge_ids
        self._devices = devices
        self._contacts = contacts
        self._usb_bridges = usb_bridges
        self._online_bridge = online_bridge
        self._changed = changed
        # By the MAC address of the bridge, those that its devices had trouble with
        self._failed_channels: dict[str, set[int]] = {}
        self.usb_updates: dict[str, BridgeUpdate] = {}  # by the MAC address of the bridge
        # By the name of the bridge, from when on the page looks for its updates again
        self._look_again: dict[str, float] = {}

    def has_action(self, mac: str | None, action: str) -> bool:
        """Return if somebody can ask the bridge with this MAC address to do that, on a cable or over Wi-Fi."""
        return (
            self._usb_bridges.async_get(mac) is not None
            or name_with_action(self._hass, mac, action) is not None
        )

    def update_entity(self, mac: str | None, *, on_usb: bool) -> str | None:
        """Return the entity for the bridge's firmware. A bridge that moved can have both."""
        usb, wifi = usb_update_entity(self._hass, mac), update_of_bridge(self._hass, mac)
        return usb or wifi if on_usb else wifi or usb

    async def async_pair(self, bridge_name: str, code: str) -> None:
        """Let one device pair. The code goes first, because the bridge drops it afterwards."""
        bridge = self._online_bridge(bridge_name)
        await mqtt.async_publish(self._hass, f"{DOMAIN}/{bridge.name}/set/pairing_code", code, 1)
        await mqtt.async_publish(self._hass, f"{DOMAIN}/{bridge.name}/set/permit_join", "ON", 1)
        if bridge.pairing.status == "open":
            # With the code that a device turned out to need. The two minutes start again
            ends_at = self._hass.loop.time() + PERMIT_JOIN_SECONDS
            bridge.pairing = Pairing("open", ends_at=ends_at)
            self._changed()

    async def async_stop_pairing(self, bridge_name: str) -> None:
        """Stop pairing."""
        bridge = self._online_bridge(bridge_name)
        await mqtt.async_publish(self._hass, f"{DOMAIN}/{bridge.name}/set/permit_join", "OFF", 1)

    async def async_set_long_range(self, bridge_name: str, on: bool) -> None:
        """Let the bridge also hear devices in Long Range mode, or not. It restarts for that."""
        bridge = self._online_bridge(bridge_name)
        payload = "ON" if on else "OFF"
        await mqtt.async_publish(self._hass, f"{DOMAIN}/{bridge.name}/set/long_range", payload, 1)

    async def async_set_led(
        self, bridge_name: str, pin: int | None, *, inverted: bool, color: bool
    ) -> None:
        """Tell the bridge which pin its LED is on. It blinks the LED before it answers."""
        bridge = self._online_bridge(bridge_name)
        if color and pin is not None:
            await self._async_ask_bridge(bridge, COLOR_LED_ACTION, {"pin": pin})
        else:
            values = {"pin": -1 if pin is None else pin, "inverted": inverted}
            await self._async_ask_bridge(bridge, LED_ACTION, values)

    async def async_set_antenna(self, bridge_name: str, low: list[int], high: list[int]) -> None:
        """Switch the bridge to another antenna, and keep it only if the bridge is still there."""
        bridge = self._online_bridge(bridge_name)
        values = {"low": low, "high": high}
        await self._async_ask_bridge(bridge, ANTENNA_ACTION, values)
        await asyncio.sleep(ANTENNA_TEST)
        try:
            # The second time tells the bridge to keep it
            await self._async_ask_bridge(bridge, ANTENNA_ACTION, values)
        except HomeAssistantError as err:
            if err.translation_key == "bridge_refused":
                raise
            raise error("antenna_lost") from err

    async def async_take_over(self, new_name: str, old_name: str) -> None:
        """Give a bridge without devices the name of a dead one. It restarts and restores its backup."""
        new = self._online_bridge(new_name)
        if old_name not in self._bridges:
            raise error("unknown_bridge", name=old_name)
        if self._bridges[old_name].online:
            raise error("old_bridge_online")
        # The bridge refuses it if it has a device
        await self._async_ask_bridge(new, NAME_ACTION, {"name": old_name})

    async def async_connect_bridge(self, name: str) -> None:
        """Give a bridge the MQTT login again that somebody typed, if it only can't reach the broker."""
        need_mqtt(self._hass)
        if name not in self._bridges:
            raise error("unknown_bridge", name=name)
        if (login := stored_login(self._hass)) is None:
            raise error("mqtt_login_missing")
        await self._async_ask_bridge(self._bridges[name], LOGIN_ACTION, login)

    def more_channels(self, bridge: Bridge) -> MoreChannels:
        """Tell if somebody can choose the channels 12 and 13 for a bridge."""
        highest = integer(bridge.health.get("max_channel"))
        return more_channels(self._hass.config.country, highest)

    async def async_set_channel(self, bridge_name: str, channel: int) -> None:
        """Move a bridge without Wi-Fi to another channel. Its devices look for it and follow."""
        bridge = self._online_bridge(bridge_name)
        mac, old = self._channel_of(bridge)
        if channel > EVERYWHERE and channel != old:
            more = self.more_channels(bridge)
            if more is not MoreChannels.ALLOWED:
                raise error(f"channel_{more}", channel=str(channel))
        if old and old != channel:
            self._judge_channel(mac, old, bridge)
        await self._async_ask_bridge(bridge, CHANNEL_ACTION, {"channel": channel})
        if old != channel:
            for contact in self._contacts_of(bridge):
                contact.loss = None  # that was on the old one
            self._changed()

    async def async_suggest_channel(self, bridge_name: str) -> dict[str, Any]:
        """Let a bridge without Wi-Fi listen for some seconds, and return which channel is good."""
        bridge = self._online_bridge(bridge_name)
        answer = await self._async_ask_bridge(bridge, SCAN_ACTION, {}, has_answer=True)
        mac, current = self._channel_of(bridge)
        if current is None:
            raise error("bridge_unreachable")
        usb = self._usb(bridge)
        loads = usb.channels if usb else loads_from(answer)
        suggestion = suggest(
            current,
            loads,
            self._judge_channel(mac, current, bridge),
            has_devices=bool(self._contacts_of(bridge)),
            failed=self._failed_channels.get(mac, ()),
        )
        return {
            "channel": suggestion and suggestion.channel,
            "reason": suggestion and suggestion.reason,
            "current": current,
            "networks": {load.channel: load.networks for load in loads},
        }

    def _channel_of(self, bridge: Bridge) -> tuple[str | None, int | None]:
        """Return the MAC address of a bridge, and the channel that it uses."""
        mac, _ = self._bridge_ids.get(bridge.name, (None, None))
        usb = self._usb_bridges.async_get(mac)
        return mac, usb.info["channel"] if usb else integer(bridge.health.get("channel"))

    def _judge_channel(self, mac: str, channel: int, bridge: Bridge) -> Experience:
        """Return how the devices get along with the channel, and remember it if it is bad."""
        devices = experience(self._contacts_of(bridge))
        failed = self._failed_channels.setdefault(mac, set())
        if devices is Experience.WORKS:
            failed.discard(channel)
        elif devices is not Experience.UNKNOWN:
            failed.add(channel)
        return devices

    def _contacts_of(self, bridge: Bridge) -> list[Contact]:
        return [
            self._contacts.get(device.mac, Contact())
            for device in self._devices.values()
            if device.bridge == bridge.name
        ]

    def _usb(self, bridge: Bridge) -> UsbBridge | None:
        mac, _ = self._bridge_ids.get(bridge.name, (None, None))
        return self._usb_bridges.async_get(mac)

    async def async_install_on_bridge(
        self, mac: str, release: Release, progress: Callable[[float], None]
    ) -> None:
        """Update the firmware of a bridge on a USB cable."""
        if (bridge := self._usb_bridges.async_get(mac)) is None:
            raise error("usb_unreachable")
        try:
            await async_install(self._hass, bridge, release, progress)
        except HandoverError as err:
            if err.detail:
                raise error("bridge_refused", reason=err.detail) from err
            raise error("usb_unreachable") from err

    async def async_look_for_updates(self) -> None:
        """Look for new firmware of the bridges, because somebody opened the page.

        A bridge looks by itself, but only every 6 hours.
        """
        for bridge in list(self._bridges.values()):
            now = self._hass.loop.time()
            if not bridge.online or now < self._look_again.get(bridge.name, 0):
                continue
            self._look_again[bridge.name] = now + LOOK_EVERY
            try:
                await self._async_look(bridge)
            except HomeAssistantError as err:
                # Nobody asked for it, and the bridge looks again by itself
                _LOGGER.debug("Can't look for an update of %s: %s", bridge.name, err)
                self._look_again.pop(bridge.name, None)

    async def _async_look(self, bridge: Bridge) -> None:
        mac, _ = self._bridge_ids.get(bridge.name, (None, None))
        on_usb = self._usb(bridge) is not None
        entity_id = self.update_entity(mac, on_usb=on_usb)
        state = self._hass.states.get(entity_id) if entity_id else None
        # Somebody who disabled the entity, or built the bridge in ESPHome, wants no updates from here
        if state is None or state.attributes.get(ATTR_IN_PROGRESS):
            return
        if on_usb:
            await self.async_check_bridge_update(mac)
            return
        # The website is faster to ask than the bridge, which only has to look if there is something
        newest = await async_newest_version(self._hass)
        known = (
            state.attributes.get(ATTR_INSTALLED_VERSION),
            state.attributes.get(ATTR_LATEST_VERSION),
        )
        if newest not in known:
            await async_update_entity(self._hass, entity_id)

    async def async_check_bridge_update(self, mac: str) -> None:
        """Look for new firmware of a bridge on a USB cable now, and not only every 6 hours."""
        if self._usb_bridges.async_get(mac) is None:
            raise error("usb_unreachable")
        if (update := self.usb_updates.get(mac)) is None:
            raise error("no_update_entity")
        try:
            await update.async_look()
        except HandoverError as err:
            raise error("bridge_refused", reason=err.detail) from err
        update.async_write_ha_state()

    async def _async_ask_bridge(
        self, bridge: Bridge, action: str, values: dict[str, Any], *, has_answer: bool = False
    ) -> dict[str, Any]:
        mac, _ = self._bridge_ids.get(bridge.name, (None, None))
        usb = self._usb_bridges.async_get(mac)
        name = name_with_action(self._hass, mac, action)
        if usb is None and name is None:
            if action == LOGIN_ACTION and name_with_action(self._hass, mac, OLD_LOGIN_ACTION):
                # Its firmware takes the login only as it is, where everything in Home Assistant can read it
                raise error("bridge_needs_update")
            raise error("bridge_unreachable")
        try:
            if usb:
                await async_ask(usb, action, values)
            elif action == LOGIN_ACTION:
                await async_give_login(self._hass, name, values)
            else:
                return await async_call_bridge(
                    self._hass, name, action, values, has_answer=has_answer
                )
        except HandoverError as err:
            if err.key == "refused":
                raise error("bridge_refused", reason=err.detail) from err
            raise error("usb_unreachable" if usb else "bridge_unreachable") from err
        return {}
