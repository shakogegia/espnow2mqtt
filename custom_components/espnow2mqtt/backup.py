"""Keeps the backup key of the bridges, and gives it to each of them.

A bridge with a backup key keeps its device keys on the broker, encrypted. A new bridge that
gets the same key finds them there, so nobody has to pair the devices again. The key stays in
the config entry, and with it in Home Assistant's own backups.
"""

import asyncio
import base64
import binascii
from collections.abc import Callable, Collection
import logging
import secrets
from typing import Any

from homeassistant.config_entries import ConfigEntry
from homeassistant.const import EVENT_SERVICE_REGISTERED
from homeassistant.core import CALLBACK_TYPE, Event, HomeAssistant, callback

from .esphome_bridge import (
    CONNECT_TIMEOUT,
    ESPHOME,
    MODEL,
    HandoverError,
    async_send_secret,
    mac_of,
    name_with_action,
    names_with_action,
)
from .sealed import BACKUP_KEY
from .usb_bridge import UsbBridge
from .usb_bridges import UsbBridges, async_ask

_LOGGER = logging.getLogger(__name__)

ACTION = "set_backup_key"  # of a bridge on a cable, and all that a bridge on Wi-Fi before version 0.48.0 has
SEALED_ACTION = "set_backup_key_sealed"
TOO_OLD = "This bridge takes another key only from version 0.48.0 on. Update it"
CONF_BACKUP_KEY = "backup_key"
KEY_SIZE = 32  # bytes


def valid_key(value: Any) -> str:
    """Return the key without the space around it that a copy can bring. Raises ValueError."""
    key = str(value).strip()
    try:
        raw = base64.b64decode(key, validate=True)
    except binascii.Error as err:
        raise ValueError("not base64") from err
    # The bridge takes only the usual form of the 32 bytes
    if len(raw) != KEY_SIZE or base64.b64encode(raw).decode() != key:
        raise ValueError(f"not {KEY_SIZE} bytes")
    return key


class BackupKey:
    """The one key for all bridges."""

    def __init__(
        self,
        hass: HomeAssistant,
        entry: ConfigEntry,
        usb: UsbBridges,
        macs: Callable[[], Collection[str]],
        changed: Callable[[], None],
    ) -> None:
        """Call "changed" when the page has something new to show.

        "macs" returns the addresses of the bridges on MQTT.
        """
        self._hass = hass
        self._entry = entry
        self._usb = usb
        self._macs = macs
        self._changed = changed
        self._errors: dict[str, str] = {}  # a bridge's MAC address to what it said
        # By how the bridge's actions in ESPHome start, or by the port
        self._tasks: dict[str, asyncio.Task[None]] = {}
        self._unsubscribe: CALLBACK_TYPE | None = None

    @property
    def key(self) -> str | None:
        """The key, or None as long as no bridge has asked for one."""
        return self._entry.data.get(CONF_BACKUP_KEY)

    def error(self, mac: str | None) -> str | None:
        """Return why the bridge doesn't use the key."""
        return self._errors.get(mac or "")

    @callback
    def async_start(self) -> None:
        """Send the key to the bridges that are here, and to those that come."""
        self._unsubscribe = self._hass.bus.async_listen(EVENT_SERVICE_REGISTERED, self._on_service)
        self.async_send()

    @callback
    def async_stop(self) -> None:
        """Stop sending."""
        if self._unsubscribe:
            self._unsubscribe()
            self._unsubscribe = None
        self._cancel()

    @callback
    def async_set(self, key: str) -> None:
        """Use another key, one that valid_key accepts, such as that of an earlier bridge."""
        self._cancel()
        self._errors.clear()
        self._store(key)
        for mac in self._macs():
            if self._takes_no_sealed_key(mac):
                self._errors[mac] = TOO_OLD
        self.async_send()
        self._changed()

    def _takes_no_sealed_key(self, mac: str) -> bool:
        """Return if the bridge takes a key only as it is, where everything in Home Assistant can read it."""
        has = name_with_action(self._hass, mac, ACTION) is not None
        return has and name_with_action(self._hass, mac, SEALED_ACTION) is None

    @callback
    def async_send(self) -> None:
        """Send the key to every bridge. One that has it already does nothing."""
        on_wifi = names_with_action(self._hass, SEALED_ACTION)
        for bridge in [*on_wifi, *self._usb.async_all()]:
            place = bridge.port if isinstance(bridge, UsbBridge) else bridge
            if self.key is None:
                self._store(base64.b64encode(secrets.token_bytes(KEY_SIZE)).decode())
                self._changed()
            if place not in self._tasks:
                task = self._entry.async_create_background_task(
                    self._hass, self._async_send_to(bridge), "espnow2mqtt backup key"
                )
                if not task.done():
                    self._tasks[place] = task
                    task.add_done_callback(lambda done, place=place: self._forget_task(place, done))

    @callback
    def _on_service(self, event: Event[Any]) -> None:
        # ESPHome names it after the bridge
        if event.data["domain"] == ESPHOME and event.data["service"].endswith(f"_{SEALED_ACTION}"):
            self.async_send()

    def _store(self, key: str) -> None:
        self._hass.config_entries.async_update_entry(
            self._entry, data={**self._entry.data, CONF_BACKUP_KEY: key}
        )

    def _cancel(self) -> None:
        for task in self._tasks.values():
            task.cancel()
        self._tasks.clear()

    def _forget_task(self, place: str, task: asyncio.Task[None]) -> None:
        # After a cancel, there can be a new one
        if self._tasks.get(place) is task:
            del self._tasks[place]

    def _is_ours(self, name: str, mac: str) -> bool:
        """Return if the key is for this bridge in ESPHome's integration.

        Something with its own YAML can have any name, so it counts only if it is a bridge on MQTT.
        """
        return name == f"{MODEL}_{mac[-6:]}" or mac in self._macs()

    async def _async_send_to(self, bridge: str | UsbBridge) -> None:
        mac = bridge.mac if isinstance(bridge, UsbBridge) else None
        try:
            if isinstance(bridge, UsbBridge):
                await async_ask(bridge, ACTION, {"key": self.key})
            else:
                mac = await async_send_secret(
                    self._hass,
                    bridge,
                    SEALED_ACTION,
                    BACKUP_KEY,
                    (self.key or "").encode(),
                    wait=CONNECT_TIMEOUT,
                    is_wanted=lambda mac: self._is_ours(bridge, mac),
                )
        except HandoverError as err:
            if not isinstance(bridge, UsbBridge):
                mac = mac_of(self._hass, bridge)
            if err.key != "refused" or mac is None:
                # It isn't there now, or it isn't a bridge of this broker. It gets the key when it is.
                title = bridge.port if isinstance(bridge, UsbBridge) else bridge
                _LOGGER.debug("Can't send the backup key to %s: %s", title, err.key)
                return
            self._errors[mac] = err.detail
        else:
            self._errors.pop(mac, None)
        self._changed()
