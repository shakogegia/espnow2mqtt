"""Switches a bridge from its USB cable to Wi-Fi.

The firmware for Wi-Fi goes over the cable, and then the name and the password of the Wi-Fi do too.
If the bridge doesn't get to MQTT with them, it goes back to its cable after 5 minutes. Nothing here
keeps the password or puts it into the log.
"""

import asyncio
from collections.abc import Callable, Mapping
from dataclasses import dataclass
from typing import Any

from homeassistant.components import mqtt, zeroconf
from homeassistant.config_entries import SOURCE_ZEROCONF, ConfigSubentry
from homeassistant.core import HomeAssistant, callback
from homeassistant.helpers.device_registry import format_mac
from homeassistant.helpers.service_info.zeroconf import ZeroconfServiceInfo

from .const import DOMAIN
from .esphome_bridge import ESPHOME, HandoverError
from .handover import async_hand_over
from .improv import MAX_NAME, MAX_PASSWORD, async_improv
from .mqtt_login import async_store_login
from .usb_bridge import UsbBridge
from .usb_bridges import USB_MANIFEST, UsbBridges
from .usb_update import async_find_release, async_send

WIFI_MANIFEST = "/manifest"  # and the rest is the same as for USB
TOO_OLD = "The bridge's firmware is too old for this"  # as it says in usb_connection.cpp
SERVICE = "_esphomelib._tcp.local."
# What only somebody in ESPHome's integration can change
ASKS_THE_OWNER = ("esphome_ignores", "esphome_asks")

START_TIMEOUT = 60  # seconds, until the bridge answers with the other firmware
RETRY_AFTER = 1.0  # seconds
FIND_TIMEOUT = 45  # seconds


@dataclass(frozen=True)
class Wifi:
    """The network that the bridge joins."""

    name: str
    password: str

    def __repr__(self) -> str:
        """Leave out the password, for whatever puts this into a log."""
        return "Wifi()"

    @property
    def is_valid(self) -> bool:
        """Return if there can be such a network."""
        return (
            0 < len(self.name.encode()) <= MAX_NAME and len(self.password.encode()) <= MAX_PASSWORD
        )


async def async_use_wifi(
    hass: HomeAssistant,
    bridges: UsbBridges,
    subentry: ConfigSubentry,
    wifi: Wifi,
    login: Mapping[str, Any],
    is_online: Callable[[], bool],
    progress: Callable[[float], None],
) -> None:
    """Switch the bridge, and remove its subentry. Raises HandoverError, and can then run again.

    The login is what somebody typed for the MQTT server. It is kept if the bridge connects with it.
    """
    mac = subentry.unique_id
    if not hass.config_entries.async_loaded_entries(mqtt.DOMAIN):
        raise HandoverError("mqtt_missing")  # or it could never get to MQTT
    with bridges.leaving(subentry):
        if bridge := bridges.async_get(mac):
            await _async_install(hass, bridge, progress)
        # Otherwise maybe an earlier try has got so far already
        async with bridges.async_borrow_port(subentry) as port:
            name = await _async_join(hass, port, mac, wifi)
        try:
            await _async_add(hass, mac, name, login)
        except HandoverError:
            # It has kept its login from an earlier time with Wi-Fi, and doesn't go back
            if not is_online():
                raise
    _forget_discovery(hass, mac)
    bridges.async_remove(subentry)


async def _async_install(
    hass: HomeAssistant, bridge: UsbBridge, progress: Callable[[float], None]
) -> None:
    manifest = bridge.info.get("manifest", "")
    if USB_MANIFEST not in manifest:
        raise HandoverError("own_firmware")
    try:
        release = await async_find_release(
            hass, manifest.replace(USB_MANIFEST, WIFI_MANIFEST), bridge.info["chip"]
        )
        await async_send(hass, bridge, release, progress, is_for_wifi=True)
    except HandoverError as err:
        if err.detail == TOO_OLD:
            raise HandoverError("too_old") from err
        if err.detail:
            raise HandoverError("refused", err.detail) from err
        raise HandoverError("no_cable") from err


async def _async_join(hass: HomeAssistant, port: str, mac: str, wifi: Wifi) -> str:
    """Give the Wi-Fi to the bridge, and return its name in the network."""
    try:
        async with asyncio.timeout(START_TIMEOUT) as limit:
            while True:
                try:
                    async with async_improv(hass, port) as improv:
                        found = await improv.async_find_bridge()
                        if found and mac.endswith(found):
                            limit.reschedule(None)
                            await improv.async_join(wifi.name, wifi.password)
                            return f"espnow2mqtt-{found}"
                except OSError:
                    pass  # the port goes away while the board restarts
                await asyncio.sleep(RETRY_AFTER)
    except TimeoutError as err:
        raise HandoverError("no_cable") from err


async def async_find_in_network(hass: HomeAssistant, name: str) -> ZeroconfServiceInfo | None:
    """Return what the bridge says about itself in the network."""
    # Only here, because Home Assistant's zeroconf integration installs it
    from homeassistant.components.zeroconf.discovery import info_from_service  # noqa: PLC0415
    from zeroconf.asyncio import AsyncServiceInfo  # noqa: PLC0415

    network = await zeroconf.async_get_instance(hass)
    service = AsyncServiceInfo(SERVICE, f"{name}.{SERVICE}")
    if not await service.async_request(network, FIND_TIMEOUT * 1000):
        return None
    return info_from_service(service)


async def _async_add(hass: HomeAssistant, mac: str, name: str, login: Mapping[str, Any]) -> None:
    """Add the bridge to ESPHome, and give it the MQTT login."""
    if (found := await async_find_in_network(hass, name)) is None:
        raise HandoverError("not_found")
    entries = hass.config_entries
    known = entries.async_entry_for_domain_unique_id(ESPHOME, format_mac(mac))
    try:
        await async_hand_over(hass, format_mac(mac), found, login)
    except HandoverError as err:
        _forget_discovery(hass, mac)
        added = entries.async_entry_for_domain_unique_id(ESPHOME, format_mac(mac))
        if added and not known:
            await entries.async_remove(added.entry_id)
        if err.key in ASKS_THE_OWNER:
            raise
        raise HandoverError("no_mqtt" if err.detail else "not_added", err.detail) from err
    async_store_login(hass, login)


@callback
def _forget_discovery(hass: HomeAssistant, mac: str) -> None:
    """Remove the offer to set up a new bridge, which Home Assistant makes when it finds this one."""
    flows = hass.config_entries.flow
    for flow in flows.async_progress_by_handler(DOMAIN, include_uninitialized=True):
        context = flow["context"]
        if (context["source"], context.get("unique_id")) == (SOURCE_ZEROCONF, format_mac(mac)):
            flows.async_abort(flow["flow_id"])
