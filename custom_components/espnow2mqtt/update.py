"""The updates of the bridges on USB cables.

A bridge on Wi-Fi has its entity in ESPHome's integration.
"""

from datetime import timedelta
import logging
from typing import TYPE_CHECKING, Any, override

from homeassistant.components.update import (
    UpdateDeviceClass,
    UpdateEntity,
    UpdateEntityFeature,
)
from homeassistant.core import HomeAssistant, callback
from homeassistant.helpers.device_registry import CONNECTION_NETWORK_MAC, DeviceInfo, format_mac
from homeassistant.helpers.dispatcher import async_dispatcher_connect
from homeassistant.helpers.entity_platform import AddConfigEntryEntitiesCallback

from .const import SIGNAL_CHANGED
from .handover import HandoverError
from .usb_bridge import UsbBridge
from .usb_update import Release, async_find_release
from .visit import PAGE

if TYPE_CHECKING:
    from . import HubConfigEntry
    from .hub import Hub

_LOGGER = logging.getLogger(__name__)

SCAN_INTERVAL = timedelta(hours=6)  # as a bridge on Wi-Fi
PARALLEL_UPDATES = 0


async def async_setup_entry(
    hass: HomeAssistant,
    entry: "HubConfigEntry",
    async_add_entities: AddConfigEntryEntitiesCallback,
) -> None:
    """Add an entity for each bridge that says where its updates are."""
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
                [BridgeUpdate(hub, bridge, subentry.title)],
                update_before_add=True,
                config_subentry_id=subentry.subentry_id,
            )

    add_new()
    entry.async_on_unload(async_dispatcher_connect(hass, SIGNAL_CHANGED, add_new))


class BridgeUpdate(UpdateEntity):
    """The firmware of one bridge."""

    _attr_has_entity_name = True
    _attr_device_class = UpdateDeviceClass.FIRMWARE
    _attr_supported_features = UpdateEntityFeature.INSTALL | UpdateEntityFeature.PROGRESS
    _attr_should_poll = True

    def __init__(self, hub: "Hub", bridge: UsbBridge, title: str) -> None:
        """Take what the bridge said about itself."""
        self._hub = hub
        self._mac = bridge.mac
        self._release: Release | None = None
        self._attr_unique_id = bridge.mac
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

    @override
    async def async_added_to_hass(self) -> None:
        self.async_on_remove(
            async_dispatcher_connect(self.hass, SIGNAL_CHANGED, self._on_change)
        )

    @callback
    def _follow(self) -> None:
        bridge = self._bridge
        # It has to restart for an update, which is no reason to worry
        self._attr_available = bridge is not None or bool(self._attr_in_progress)
        if bridge:
            self._attr_installed_version = bridge.info["version"]

    @callback
    def _on_change(self) -> None:
        before = (self._attr_available, self._attr_installed_version)
        self._follow()
        if before != (self._attr_available, self._attr_installed_version):
            self.async_write_ha_state()

    @override
    async def async_update(self) -> None:
        if (bridge := self._bridge) is None:
            return
        try:
            self._release = await async_find_release(
                self.hass, bridge.info["manifest"], bridge.info["chip"]
            )
        except HandoverError as err:
            # Home Assistant may have no internet, and then it tries again later
            _LOGGER.info("Can't look for an update of the bridge: %s", err)
            return
        self._attr_latest_version = self._release.version
        self._attr_release_url = self._release.notes_url

    @override
    async def async_install(self, version: str | None, backup: bool, **kwargs: Any) -> None:
        self._show_progress(0)
        # The website may have a newer one by now. If not even that works, the download says why
        await self.async_update()
        try:
            await self._hub.async_install_on_bridge(self._mac, self._release, self._show_progress)
        finally:
            self._attr_in_progress = False
            self._attr_update_percentage = None
            self._follow()
            self.async_write_ha_state()

    @callback
    def _show_progress(self, percentage: float) -> None:
        self._attr_in_progress = True
        if self._attr_update_percentage != round(percentage):
            self._attr_update_percentage = round(percentage)
            self.async_write_ha_state()
