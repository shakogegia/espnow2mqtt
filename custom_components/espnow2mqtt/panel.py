"""Puts the page into the sidebar and serves its files."""

import hashlib
from pathlib import Path

from homeassistant.components import frontend, panel_custom
from homeassistant.components.http import StaticPathConfig
from homeassistant.core import HomeAssistant, callback
from homeassistant.util.hass_dict import HassKey

from .const import DOMAIN

FILES = Path(__file__).parent / "frontend"
SCRIPT = "espnow2mqtt-panel.js"

_URL: HassKey[str] = HassKey(f"{DOMAIN}_url")


def _fingerprint() -> str:
    digest = hashlib.sha256()
    for file in sorted(FILES.iterdir()):
        digest.update(file.read_bytes())
    return digest.hexdigest()[:12]


async def async_serve_files(hass: HomeAssistant) -> None:
    """Serve the page under a URL that changes with it, so that browsers can cache it."""
    fingerprint = await hass.async_add_executor_job(_fingerprint)
    url = f"/{DOMAIN}_static/{fingerprint}"
    await hass.http.async_register_static_paths([StaticPathConfig(url, str(FILES), True)])
    hass.data[_URL] = url


async def async_add(hass: HomeAssistant) -> None:
    """Add the page to the sidebar.

    Not as the config panel of the integration, because Home Assistant would then open it in place
    of the options.
    """
    await panel_custom.async_register_panel(
        hass,
        frontend_url_path=DOMAIN,
        webcomponent_name="espnow2mqtt-panel",
        sidebar_title="ESP-NOW",
        sidebar_icon="mdi:access-point",
        module_url=f"{hass.data[_URL]}/{SCRIPT}",
        require_admin=True,
    )


@callback
def async_remove(hass: HomeAssistant) -> None:
    """Remove the page."""
    frontend.async_remove_panel(hass, DOMAIN)
