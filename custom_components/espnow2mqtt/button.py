"""Looks for an update of a bridge on a USB cable.

A bridge on Wi-Fi from the browser has the same button in ESPHome's integration.
"""

from typing import TYPE_CHECKING, override

from homeassistant.components.button import ButtonEntity
from homeassistant.const import EntityCategory
from homeassistant.core import HomeAssistant
from homeassistant.helpers.entity_platform import AddConfigEntryEntitiesCallback

from .usb_bridge import UsbBridge
from .usb_entity import UsbBridgeEntity, async_add_for_bridges
from .usb_update import check_button_id

if TYPE_CHECKING:
    from . import HubConfigEntry
    from .hub import Hub

PARALLEL_UPDATES = 0


async def async_setup_entry(
    hass: HomeAssistant,
    entry: "HubConfigEntry",
    async_add_entities: AddConfigEntryEntitiesCallback,
) -> None:
    """Add a button for each bridge that says where its updates are."""
    async_add_for_bridges(hass, entry, async_add_entities, CheckButton)


class CheckButton(UsbBridgeEntity, ButtonEntity):
    """Looks at once, and says what is wrong if it can't."""

    _attr_entity_category = EntityCategory.CONFIG
    _attr_translation_key = "check_for_updates"
    _attr_should_poll = False

    def __init__(self, hub: "Hub", bridge: UsbBridge, title: str) -> None:
        """Take what the bridge said about itself."""
        super().__init__(hub, bridge, title)
        self._attr_unique_id = check_button_id(bridge.mac)

    @override
    async def async_press(self) -> None:
        await self._hub.bridge_actions.async_check_bridge_update(self._mac)
