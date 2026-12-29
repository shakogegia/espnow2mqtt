"""The updates of the bridges on USB cables.

A bridge on Wi-Fi has its entity in ESPHome's integration.
"""

from datetime import datetime, timedelta
import logging
from typing import TYPE_CHECKING, Any, override

from homeassistant.components.update import (
    UpdateDeviceClass,
    UpdateEntity,
    UpdateEntityFeature,
)
from homeassistant.core import CALLBACK_TYPE, HomeAssistant, callback
from homeassistant.helpers.entity_platform import AddConfigEntryEntitiesCallback
from homeassistant.helpers.event import async_call_later

from .esphome_bridge import HandoverError
from .usb_bridge import UsbBridge
from .usb_entity import UsbBridgeEntity, async_add_for_bridges
from .usb_update import Release, async_find_release

if TYPE_CHECKING:
    from . import HubConfigEntry
    from .hub import Hub

_LOGGER = logging.getLogger(__name__)

SCAN_INTERVAL = timedelta(hours=6)  # as a bridge on Wi-Fi
# Home Assistant can start before its internet does. Each try after that waits twice as long.
RETRY_AFTER = 60  # seconds
MAX_RETRY = 3600  # seconds
PARALLEL_UPDATES = 0


async def async_setup_entry(
    hass: HomeAssistant,
    entry: "HubConfigEntry",
    async_add_entities: AddConfigEntryEntitiesCallback,
) -> None:
    """Add an entity for each bridge that says where its updates are."""
    async_add_for_bridges(hass, entry, async_add_entities, BridgeUpdate)


class BridgeUpdate(UsbBridgeEntity, UpdateEntity):
    """The firmware of one bridge."""

    _attr_device_class = UpdateDeviceClass.FIRMWARE
    _attr_supported_features = UpdateEntityFeature.INSTALL | UpdateEntityFeature.PROGRESS
    _attr_should_poll = True

    def __init__(self, hub: "Hub", bridge: UsbBridge, title: str) -> None:
        """Take what the bridge said about itself."""
        self._release: Release | None = None
        self._retry_after = RETRY_AFTER
        self._cancel_retry: CALLBACK_TYPE | None = None
        self._attr_unique_id = bridge.mac
        super().__init__(hub, bridge, title)

    @override
    async def async_added_to_hass(self) -> None:
        await super().async_added_to_hass()
        self._hub.bridge_actions.usb_updates[self._mac] = self

    @override
    async def async_will_remove_from_hass(self) -> None:
        self._stop_retry()
        if self._hub.bridge_actions.usb_updates.get(self._mac) is self:
            del self._hub.bridge_actions.usb_updates[self._mac]

    @callback
    @override
    def _follow(self) -> None:
        super()._follow()
        # It has to restart for an update, which is no reason to worry
        self._attr_available = self._attr_available or bool(self._attr_in_progress)
        if bridge := self._bridge:
            self._attr_installed_version = bridge.info["version"]

    @callback
    @override
    def _on_change(self) -> None:
        before = (self._attr_available, self._attr_installed_version)
        self._follow()
        if before != (self._attr_available, self._attr_installed_version):
            self.async_write_ha_state()
            if self._bridge and self._release is None:
                # It was away when it was time to look
                self.async_schedule_update_ha_state(force_refresh=True)

    @override
    async def async_update(self) -> None:
        try:
            await self.async_look()
        except HandoverError as err:
            # Once, and not again for each try
            level = logging.INFO if self._retry_after > RETRY_AFTER else logging.WARNING
            _LOGGER.log(level, "Can't look for an update of the bridge: %s", err)
            self._stop_retry()
            self._cancel_retry = async_call_later(self.hass, self._retry_after, self._retry)
            self._retry_after = min(2 * self._retry_after, MAX_RETRY)

    async def async_look(self) -> None:
        """Look for the newest version. Raises HandoverError."""
        if (bridge := self._bridge) is None:
            return  # it looks when the bridge is back
        self._release = await async_find_release(
            self.hass, bridge.info["manifest"], bridge.info["chip"]
        )
        self._stop_retry()
        self._retry_after = RETRY_AFTER
        self._attr_latest_version = self._release.version
        self._attr_release_url = self._release.notes_url

    @callback
    def _retry(self, _now: datetime) -> None:
        self._cancel_retry = None
        self.async_schedule_update_ha_state(force_refresh=True)

    @callback
    def _stop_retry(self) -> None:
        if self._cancel_retry:
            self._cancel_retry()
            self._cancel_retry = None

    @override
    async def async_install(self, version: str | None, backup: bool, **kwargs: Any) -> None:
        self._show_progress(0)
        # The website may have a newer one by now. If not even that works, the download says why
        await self.async_update()
        try:
            await self._hub.bridge_actions.async_install_on_bridge(
                self._mac, self._release, self._show_progress
            )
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
