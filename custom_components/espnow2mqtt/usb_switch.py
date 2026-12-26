"""Switches a bridge that is plugged into this computer from Wi-Fi to its USB cable.

The bridge downloads the other firmware by itself. If Home Assistant doesn't reach it over the
cable afterwards, it goes back to Wi-Fi after 5 minutes.
"""

import asyncio

from homeassistant.config_entries import ConfigEntry
from homeassistant.core import HomeAssistant, callback

from .handover import HandoverError, async_call_bridge, bridge_with_action, wifi_bridge
from .usb_bridge import async_find_bridge

ACTION = "use_usb_cable"

SWITCH_TIMEOUT = 240  # seconds, with the download. The bridge waits for longer
RETRY_AFTER = 2.0  # seconds


@callback
def bridge_to_switch(hass: HomeAssistant, mac_end: str) -> ConfigEntry:
    """Return ESPHome's entry of a bridge that can switch. Raises HandoverError."""
    if (entry := wifi_bridge(hass, mac_end)) is None:
        raise HandoverError("wifi_bridge")
    if bridge_with_action(hass, (entry.unique_id or "").replace(":", ""), ACTION) is None:
        raise HandoverError("wifi_bridge_old")
    return entry


async def async_switch(hass: HomeAssistant, entry: ConfigEntry, port: str) -> str:
    """Install the firmware for the cable, and return the MAC address. Raises HandoverError."""
    mac = (entry.unique_id or "").replace(":", "")
    await async_call_bridge(hass, entry, ACTION, {})
    try:
        async with asyncio.timeout(SWITCH_TIMEOUT):
            while True:
                try:
                    if (await async_find_bridge(hass, port))["mac"] == mac:
                        return mac
                except HandoverError:
                    pass  # it still downloads, or restarts
                await asyncio.sleep(RETRY_AFTER)
    except TimeoutError as err:
        raise HandoverError("not_switched") from err
