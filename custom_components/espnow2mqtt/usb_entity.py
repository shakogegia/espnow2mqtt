"""What the entities of the bridges on USB cables have in common."""

from collections.abc import Callable
from typing import TYPE_CHECKING, override

from homeassistant.core import HomeAssistant, callback
from homeassistant.helpers.device_registry import CONNECTION_NETWORK_MAC, DeviceInfo, format_mac
from homeassistant.helpers.dispatcher import async_dispatcher_connect
from homeassistant.helpers.entity import Entity
from homeassistant.helpers.entity_platform import AddConfigEntryEntitiesCallback

from .const import SIGNAL_CHANGED
from .usb_bridge import UsbBridge
from .visit import PAGE

if TYPE_CHECKING:
    from . import HubConfigEntry
    from .hub import Hub


class UsbBridgeEntity(Entity):
    """An entity of one bridge."""

    _attr_has_entity_name = True

    def __init__(self, hub: "Hub", bridge: UsbBridge, title: str) -> None:
        """Take what the bridge said about itself."""
        self._hub = hub
        self._mac = bridge.mac
        # Its other entities are on a device of the MQTT integration, with the same address
        self._attr_device_info = DeviceInfo(
            connections={(CONNECTION_NETWORK_MAC, format_mac(bridge.mac))},
            name=title,
            manufacturer="espnow2mqtt",
            model=bridge.info["chip"],
            configuration_url=PAGE,
        )
        self._follow()

    @property
    def _bridge(self) -> UsbBridge | None:
        return self._hub.usb.async_get(self._mac)

    @callback
    def _follow(self) -> None:
        self._attr_available = self._bridge is not None

    @override
    async def async_added_to_hass(self) -> None:
        self.async_on_remove(
            async_dispatcher_connect(self.hass, SIGNAL_CHANGED, self._on_change)
        )

    @callback
    def _on_change(self) -> None:
        before = self._attr_available
        self._follow()
        if before != self._attr_available:
            self.async_write_ha_state()


@callback
def async_add_for_bridges(
    hass: HomeAssistant,
    entry: "HubConfigEntry",
    async_add_entities: AddConfigEntryEntitiesCallback,
    kind: Callable[["Hub", UsbBridge, str], UsbBridgeEntity],
) -> None:
    """Add an entity for each bridge that says where its updates are, now and later."""
    hub = entry.runtime_data
    added: dict[str, str] = {}  # the subentries by MAC address

    @callback
    def add_new() -> None:
        for bridge in hub.usb.async_all():
            subentry = hub.usb.async_get_subentry(bridge.mac)
            if subentry is None or subentry.subentry_id == added.get(bridge.mac):
                continue
            if not bridge.info.get("manifest"):
                continue  # somebody built it from YAML, and updates it in the same way
            added[bridge.mac] = subentry.subentry_id
            async_add_entities(
                [kind(hub, bridge, subentry.title)],
                update_before_add=True,
                config_subentry_id=subentry.subentry_id,
            )

    add_new()
    entry.async_on_unload(async_dispatcher_connect(hass, SIGNAL_CHANGED, add_new))
