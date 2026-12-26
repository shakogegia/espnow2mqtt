"""Links from the pages of the bridges and devices in Home Assistant to the ESP-NOW page.

MQTT discovery makes those devices. The links are not in its messages, because the page exists
only as long as this integration is there.
"""

from homeassistant.components import mqtt
from homeassistant.core import CALLBACK_TYPE, Event, HomeAssistant, callback
from homeassistant.helpers import device_registry as dr

from .const import DOMAIN
from .hub import BRIDGE_ID, DEVICE_ID

PAGE = f"homeassistant://{DOMAIN}"


def _link(device: dr.DeviceEntry) -> str | None:
    """Return the address of the page for one of our devices."""
    for domain, identifier in device.identifiers:
        if domain != mqtt.DOMAIN:
            continue
        if BRIDGE_ID.fullmatch(identifier):
            return PAGE
        if found := DEVICE_ID.fullmatch(identifier):
            return f"{PAGE}/device/{found[1]}"
    return None


@callback
def async_add_links(hass: HomeAssistant) -> CALLBACK_TYPE:
    """Add the links, also to the devices that come later. The result removes them again."""
    registry = dr.async_get(hass)

    def known() -> list[dr.DeviceEntry]:
        return [
            device
            for entry in hass.config_entries.async_entries(mqtt.DOMAIN)
            for device in dr.async_entries_for_config_entry(registry, entry.entry_id)
        ]

    @callback
    def add(device: dr.DeviceEntry) -> None:
        if device.configuration_url is None and (link := _link(device)):
            registry.async_update_device(device.id, configuration_url=link)

    @callback
    def on_registry(event: Event[dr.EventDeviceRegistryUpdatedData]) -> None:
        if event.data["action"] == "create" and (
            device := registry.async_get(event.data["device_id"])
        ):
            add(device)

    for device in known():
        add(device)
    unsubscribe = hass.bus.async_listen(dr.EVENT_DEVICE_REGISTRY_UPDATED, on_registry)

    @callback
    def remove() -> None:
        unsubscribe()
        for device in known():
            if device.configuration_url and device.configuration_url == _link(device):
                registry.async_update_device(device.id, configuration_url=None)

    return remove
