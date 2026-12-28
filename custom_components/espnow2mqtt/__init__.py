"""The ESP-NOW page for an espnow2mqtt bridge.

The bridge's devices and entities come from Home Assistant's MQTT integration. This
integration listens to the same messages and shows them on one page. It adds only the entities
that MQTT can't have: two for the updates of a bridge on a USB cable, and the radios of devices.
"""

from homeassistant.components import mqtt
from homeassistant.config_entries import ConfigEntry
from homeassistant.const import Platform
from homeassistant.core import HomeAssistant
from homeassistant.exceptions import ConfigEntryNotReady
from homeassistant.helpers import config_validation as cv
from homeassistant.helpers.dispatcher import async_dispatcher_send
from homeassistant.helpers.typing import ConfigType

from . import panel, websocket
from .approvals import async_forget_who_reads, stored_decisions, stored_keys
from .const import DOMAIN, SIGNAL_CHANGED
from .direct_control import stored_paused_links
from .hub import Hub, stored_activity, stored_contacts
from .radios import RADIO_FREQUENCY
from .upload import FirmwareUploadView
from .visit import async_add_links

PLATFORMS = [Platform.BUTTON, Platform.UPDATE]

type HubConfigEntry = ConfigEntry[Hub]

CONFIG_SCHEMA = cv.config_entry_only_config_schema(DOMAIN)


async def async_setup(hass: HomeAssistant, config: ConfigType) -> bool:
    """Set up what stays when the config entry reloads."""
    await panel.async_serve_files(hass)
    websocket.async_register_commands(hass)
    hass.http.register_view(FirmwareUploadView)
    return True


async def async_setup_entry(hass: HomeAssistant, entry: HubConfigEntry) -> bool:
    """Follow the bridge and add the page to the sidebar."""
    if not await mqtt.async_wait_for_mqtt_client(hass):
        raise ConfigEntryNotReady(translation_domain=DOMAIN, translation_key="mqtt_missing")
    hub = Hub(hass, entry)
    await hub.async_start()
    entry.async_on_unload(hub.async_stop)
    entry.runtime_data = hub
    await hass.config_entries.async_forward_entry_setups(entry, PLATFORMS)
    await panel.async_add(hass)
    entry.async_on_unload(async_add_links(hass))
    # The entry counts as loaded only after this function
    entry.async_on_state_change(lambda: async_dispatcher_send(hass, SIGNAL_CHANGED))
    return True


async def async_unload_entry(hass: HomeAssistant, entry: HubConfigEntry) -> bool:
    """Remove the page."""
    radio = [RADIO_FREQUENCY] if entry.runtime_data.radios.has_platform else []
    if not await hass.config_entries.async_unload_platforms(entry, [*PLATFORMS, *radio]):
        return False
    await entry.runtime_data.async_save()
    panel.async_remove(hass)
    return True


async def async_remove_entry(hass: HomeAssistant, entry: HubConfigEntry) -> None:
    """Delete what the integration saved. The bridge keeps its devices."""
    await stored_contacts(hass).async_remove()
    await stored_activity(hass).async_remove()
    await stored_paused_links(hass).async_remove()
    await stored_decisions(hass).async_remove()
    await async_forget_who_reads(hass)
    await stored_keys(hass).async_remove()
