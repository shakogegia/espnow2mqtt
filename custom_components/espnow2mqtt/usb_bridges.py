"""The bridges on USB cables that the user has added. Each is a subentry of the config entry."""

from collections.abc import AsyncIterator, Callable, Iterator
from contextlib import asynccontextmanager, contextmanager
from functools import partial
import struct
from typing import Any

from homeassistant.config_entries import (
    SIGNAL_CONFIG_ENTRY_CHANGED,
    ConfigEntry,
    ConfigEntryChange,
    ConfigSubentry,
)
from homeassistant.const import CONF_PORT, EVENT_HOMEASSISTANT_STOP
from homeassistant.core import CALLBACK_TYPE, Event, HomeAssistant, callback
from homeassistant.helpers import device_registry as dr, entity_registry as er
from homeassistant.helpers.dispatcher import async_dispatcher_connect
from homeassistant.setup import async_setup_component

from .const import CONF_REPLACES, DOMAIN, SUBENTRY_USB_BRIDGE
from .esphome_bridge import HandoverError, leftover_entry
from .usb_bridge import CONNECTED, CONNECTING, UsbBridge
from .usb_link import Request
from .usb_update import check_button_id

NO_PIN = 255
USB_MANIFEST = "/manifest-usb"  # in the address of the firmware from the browser
SWITCHING = "switching"  # a state, while the bridge changes to Wi-Fi
# Seconds without a bridge until its "online" on the broker is taken for a leftover. A bridge
# reports its health every 60.
GONE_AFTER = 90.0


def usb_bridge_title(mac: str) -> str:
    """Return the name of a bridge as long as nobody gives it another one."""
    return f"USB bridge {mac[-6:]}"


# The names are those of the actions of a bridge on Wi-Fi
ACTIONS: dict[str, tuple[Request, Callable[[dict[str, Any]], bytes]]] = {
    "set_backup_key": (Request.SET_BACKUP_KEY, lambda values: values["key"].encode()),
    "set_name": (Request.SET_NAME, lambda values: values["name"].encode()),
    "set_led": (
        Request.SET_LED,
        lambda values: struct.pack(
            "<B?", NO_PIN if values["pin"] < 0 else values["pin"], values["inverted"]
        ),
    ),
    "set_color_led": (Request.SET_COLOR_LED, lambda values: bytes([values["pin"]])),
    "set_antenna": (
        Request.SET_ANTENNA,
        lambda values: bytes([len(values["low"]), *values["low"], *values["high"]]),
    ),
    "set_channel": (Request.SET_CHANNEL, lambda values: bytes([values["channel"]])),
    "scan_channels": (Request.SCAN_CHANNELS, lambda _: b""),
}


async def async_prepare_ports(hass: HomeAssistant) -> bool:
    """Load the integration that lists serial ports and installs what opens them."""
    return await async_setup_component(hass, "usb", {})


class UsbBridges:
    """Follows the subentries, so that nothing else has to reload when one comes or goes."""

    def __init__(
        self,
        hass: HomeAssistant,
        entry: ConfigEntry,
        changed: Callable[[], None],
        found: Callable[[], None],
    ) -> None:
        """Call "changed" after everything that happens, and "found" when a bridge answers."""
        self._hass = hass
        self._entry = entry
        self._changed = changed
        self._found = found
        self._bridges: dict[str, UsbBridge] = {}  # by subentry
        self._borrowed: set[str] = set()  # subentries, with their port
        self._leaving: set[str] = set()  # subentries
        self._gone_since: dict[str, float] = {}  # subentries whose bridge isn't connected
        self._unsubscribe: list[CALLBACK_TYPE] = []

    async def async_start(self) -> None:
        """Open the ports."""
        self._unsubscribe = [
            async_dispatcher_connect(self._hass, SIGNAL_CONFIG_ENTRY_CHANGED, self._on_entry),
            # Home Assistant doesn't unload anything when it stops
            self._hass.bus.async_listen(EVENT_HOMEASSISTANT_STOP, self.async_stop),
        ]
        await self._async_follow()

    async def async_stop(self, _event: Event | None = None) -> None:
        """Close them."""
        while self._unsubscribe:
            self._unsubscribe.pop()()
        while self._bridges:
            _, bridge = self._bridges.popitem()
            await bridge.async_stop()

    @callback
    def async_get(self, mac: str | None) -> UsbBridge | None:
        """Return the bridge with this MAC address, if it answers."""
        return next((b for b in self._bridges.values() if b.is_there and b.mac == mac), None)

    @callback
    def async_get_subentry(self, mac: str) -> ConfigSubentry | None:
        """Return the subentry of the bridge with this MAC address."""
        return next((s for s in self._wanted() if s.unique_id == mac), None)

    @contextmanager
    def leaving(self, subentry: ConfigSubentry) -> Iterator[None]:
        """Show that the bridge changes to Wi-Fi. Raises HandoverError if it does so already."""
        if subentry.subentry_id in self._leaving:
            raise HandoverError("busy")
        self._leaving.add(subentry.subentry_id)
        self._changed()
        try:
            yield
        finally:
            self._leaving.discard(subentry.subentry_id)
            self._changed()

    @callback
    def async_remove(self, subentry: ConfigSubentry) -> None:
        """Forget a bridge that has no cable any more."""
        if subentry.subentry_id in self._entry.subentries:
            self._hass.config_entries.async_remove_subentry(self._entry, subentry.subentry_id)

    @asynccontextmanager
    async def async_borrow_port(self, subentry: ConfigSubentry) -> AsyncIterator[str]:
        """Let go of the port of a bridge for a while, for something else than its messages."""
        self._borrowed.add(subentry.subentry_id)
        try:
            await self._async_follow()
            yield subentry.data[CONF_PORT]
        finally:
            self._borrowed.discard(subentry.subentry_id)
            await self._async_follow()

    @callback
    def async_gone(self) -> list[str]:
        """Return the MAC addresses of the bridges that have not been connected for a while."""
        self._note_gone()
        now = self._hass.loop.time()
        return [
            subentry.unique_id
            for subentry in self._wanted()
            if subentry.unique_id
            and subentry.subentry_id not in self._leaving
            and now - self._gone_since.get(subentry.subentry_id, now) >= GONE_AFTER
        ]

    def _note_gone(self) -> None:
        now = self._hass.loop.time()
        wanted = {subentry.subentry_id for subentry in self._wanted()}
        for subentry_id in wanted:
            bridge = self._bridges.get(subentry_id)
            if bridge and bridge.state == CONNECTED:
                self._gone_since.pop(subentry_id, None)
            else:
                self._gone_since.setdefault(subentry_id, now)
        for subentry_id in self._gone_since.keys() - wanted:
            del self._gone_since[subentry_id]

    @callback
    def async_all(self) -> list[UsbBridge]:
        """Return the bridges that answer."""
        return [bridge for bridge in self._bridges.values() if bridge.is_there]

    @callback
    def snapshot(self) -> list[dict[str, Any]]:
        """Return what the page shows, also for a bridge that never gets to MQTT."""
        return [
            {
                "id": subentry.subentry_id,
                "entry_id": self._entry.entry_id,
                "mac": subentry.unique_id,
                "title": subentry.title,
                "port": subentry.data[CONF_PORT],
                # None while one port closes and the other opens
                "state": SWITCHING
                if subentry.subentry_id in self._leaving
                else bridge.state
                if bridge
                else CONNECTING,
                "detail": bridge.detail if bridge else "",
                "chip": bridge.info.get("chip") if bridge else None,
                "version": bridge.info.get("version") if bridge else None,
                # Not with the firmware that somebody has built with ESPHome
                "can_use_wifi": bool(bridge and USB_MANIFEST in bridge.info.get("manifest", "")),
            }
            for subentry in self._wanted()
            for bridge in [self._bridges.get(subentry.subentry_id)]
        ]

    def _wanted(self) -> list[ConfigSubentry]:
        return [
            subentry
            for subentry in self._entry.subentries.values()
            if subentry.subentry_type == SUBENTRY_USB_BRIDGE
        ]

    @callback
    def _on_entry(self, change: ConfigEntryChange, entry: ConfigEntry) -> None:
        if entry is self._entry and change is ConfigEntryChange.UPDATED:
            self._entry.async_create_task(self._hass, self._async_follow())

    @callback
    def _on_change(self) -> None:
        for subentry in self._wanted():
            bridge = self._bridges.get(subentry.subentry_id)
            if bridge and bridge.is_there and self.async_get_subentry(bridge.mac) is None:
                self._async_replace(subentry, bridge.mac)
            if bridge and bridge.state == CONNECTED and CONF_REPLACES in subentry.data:
                self._async_leave_wifi(subentry)
        self._note_gone()
        self._changed()

    @callback
    def _on_move(self, subentry_id: str, port: str) -> None:
        """Keep the new port of a bridge, so that it is the first one to open the next time."""
        if subentry := self._entry.subentries.get(subentry_id):
            data = {**subentry.data, CONF_PORT: port}
            self._hass.config_entries.async_update_subentry(self._entry, subentry, data=data)

    @callback
    def async_leftovers(self) -> list[tuple[str, ConfigEntry]]:
        """Return the bridges on cables that ESPHome's integration still has, by MAC address.

        Their firmware has no Wi-Fi, so ESPHome can't reach them any more. A bridge that this
        integration switched to the cable has none, but one that somebody flashed does.
        """
        return [
            (bridge.mac, old)
            for subentry in self._wanted()
            if CONF_REPLACES not in subentry.data
            and (bridge := self._bridges.get(subentry.subentry_id))
            and bridge.state == CONNECTED
            and (old := leftover_entry(self._hass, bridge.mac))
        ]

    @callback
    def _async_leave_wifi(self, subentry: ConfigSubentry) -> None:
        """Remove ESPHome's entry of a bridge that works on its cable now."""
        entries = self._hass.config_entries
        old = entries.async_get_entry(subentry.data[CONF_REPLACES])
        data = {CONF_PORT: subentry.data[CONF_PORT]}
        entries.async_update_subentry(self._entry, subentry, data=data)
        if old and (old.unique_id or "").replace(":", "") == subentry.unique_id:
            self._hass.async_create_task(entries.async_remove(old.entry_id))

    @callback
    def _async_replace(self, subentry: ConfigSubentry, mac: str) -> None:
        """Another bridge is on the port. Its name can stay the same, such as in a container."""
        old = subentry.unique_id or ""
        title = usb_bridge_title(mac) if subentry.title == usb_bridge_title(old) else subentry.title
        self._hass.config_entries.async_update_subentry(
            self._entry, subentry, unique_id=mac, title=title
        )
        # The entities of the old bridge, and its device unless MQTT has it too
        entities = er.async_get(self._hass)
        if button := entities.async_get_entity_id("button", DOMAIN, check_button_id(old)):
            entities.async_remove(button)
        if update := entities.async_get_entity_id("update", DOMAIN, old):
            device_id = entities.entities[update].device_id
            entities.async_remove(update)
            if device_id:
                dr.async_get(self._hass).async_update_device(
                    device_id,
                    remove_config_entry_id=self._entry.entry_id,
                    remove_config_subentry_id=subentry.subentry_id,
                )

    async def _async_follow(self) -> None:
        wanted = {
            s.subentry_id: (s.data[CONF_PORT], s.unique_id or "")
            for s in self._wanted()
            if s.subentry_id not in self._borrowed
        }
        old = [
            i
            for i, bridge in self._bridges.items()
            if i not in wanted or wanted[i][0] != bridge.port
        ]
        new = [i for i in wanted if i not in self._bridges or i in old]
        gone = [self._bridges.pop(i) for i in old]
        for bridge in gone:
            await bridge.async_stop()
        if new:
            await async_prepare_ports(self._hass)
        for subentry_id in new:
            # Not started twice, and not after async_stop
            if subentry_id not in self._bridges and self._unsubscribe:
                port, mac = wanted[subentry_id]
                bridge = UsbBridge(
                    self._hass,
                    port,
                    self._on_change,
                    self._found,
                    mac=mac,
                    moved=partial(self._on_move, subentry_id),
                )
                self._bridges[subentry_id] = bridge
                bridge.async_start()
        self._note_gone()
        if old or new:
            self._changed()


async def async_ask(bridge: UsbBridge, name: str, values: dict[str, Any]) -> None:
    """Run what is an action of a bridge on Wi-Fi. Raises HandoverError."""
    if name not in ACTIONS:
        raise HandoverError("own_login")
    request, encode = ACTIONS[name]
    await bridge.async_ask(request, encode(values))
