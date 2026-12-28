"""The file that "Download diagnostics" makes, for bug reports."""

from typing import Any

from homeassistant.components.diagnostics import async_redact_data
from homeassistant.core import HomeAssistant

from . import HubConfigEntry

# Radio addresses, what people call their rooms and devices, and where ESPHome runs
TO_REDACT = {
    *(
        "mac",
        "name",
        "device_id",
        "entity_id",
        "message",
        "detail",
        "port",
        "requests",
        "decisions",
    ),
    *(
        "route",
        "relay",
        "first_relay",
        "key",
        "links",
        "title",
        "bridge",
        "device",
        "update_entity",
    ),
    "hidden",  # links again, next to an automation
    *("product", "firmware_key", "missing", "before", "esphome_page"),
    *("file", "esphome_file", "changed_file", "error"),  # of a build in ESPHome
}


async def async_get_config_entry_diagnostics(
    hass: HomeAssistant, entry: HubConfigEntry
) -> dict[str, Any]:
    """Return what the page shows, without addresses and names."""
    return async_redact_data(entry.runtime_data.snapshot(), TO_REDACT)
