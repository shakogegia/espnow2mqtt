"""Clears what ESPHome said on MQTT about a board that has left Wi-Fi.

ESPHome's MQTT client keeps a message with the board's IP address on the broker. ESPHome's
integration offers the board because of it, also when it is a bridge on a USB cable or an ESP-NOW
device by now, and again after each restart of Home Assistant. For a bridge on Wi-Fi that it has already, the
message can only bring back an old IP address.
"""

from collections.abc import Callable
from datetime import datetime
import re

from homeassistant.components import mqtt
from homeassistant.config_entries import SOURCE_MQTT
from homeassistant.core import HomeAssistant, callback
from homeassistant.helpers.device_registry import format_mac
from homeassistant.util import dt as dt_util
from homeassistant.util.json import json_loads_object

from .esphome_bridge import ESPHOME

TOPIC = "esphome/discover/+"
MAC = re.compile(r"[0-9a-f]{12}")


class Leftovers:
    """The boards that ESPHome's integration hears about on MQTT."""

    def __init__(self, hass: HomeAssistant) -> None:
        """Start with nothing."""
        self._hass = hass
        # The MAC address and when it came, by topic, which has the name of the board
        self._found: dict[str, tuple[str, datetime]] = {}

    @callback
    def async_on_message(self, msg: mqtt.ReceiveMessage) -> None:
        """Remember a board that was on Wi-Fi when it sent this."""
        self._found.pop(msg.topic, None)
        try:
            data = json_loads_object(msg.payload)
        except ValueError:
            return
        mac = data.get("mac")
        # An ESP-NOW device can have Ethernet, and then ESPHome does reach it
        if data.get("network") == "wifi" and isinstance(mac, str) and MAC.fullmatch(mac):
            self._found[msg.topic] = (mac, dt_util.utcnow())

    async def async_clear(self, is_useless: Callable[[str, datetime], bool]) -> None:
        """Clear the messages that have no use any more. A board can have more than one."""
        for topic, (mac, since) in list(self._found.items()):
            if not is_useless(mac, since):
                continue
            del self._found[topic]
            await mqtt.async_publish(self._hass, topic, "", 1, retain=True)
            flows = self._hass.config_entries.flow
            for flow in flows.async_progress_by_handler(ESPHOME):
                context = flow["context"]
                if (context.get("source"), context.get("unique_id")) == (
                    SOURCE_MQTT,
                    format_mac(mac),
                ):
                    flows.async_abort(flow["flow_id"])
