"""Finds and installs new firmware for a bridge on a USB cable, which can't download it itself."""

import asyncio
from collections.abc import Callable
from dataclasses import dataclass
import hashlib
import struct
from urllib.parse import urljoin

import aiohttp
from homeassistant.components.update import DOMAIN as UPDATE_DOMAIN
from homeassistant.core import HomeAssistant, callback
from homeassistant.helpers import entity_registry as er
from homeassistant.helpers.aiohttp_client import async_get_clientsession
from homeassistant.util.json import json_loads_object

from .const import DOCS, DOMAIN
from .esphome_bridge import HandoverError
from .usb_bridge import UsbBridge
from .usb_link import Request

WIFI_MANIFEST = f"{DOCS}/firmware/bridge/manifest.json"  # as in bridge-installer.yaml
CHUNK = 4096  # bytes, which the bridge writes at once
MAX_SIZE = 8 * 1024 * 1024  # bytes
MANIFEST_TIMEOUT = 30  # seconds
DOWNLOAD_TIMEOUT = 300  # seconds
RESTART_TIMEOUT = 60  # seconds
POLL = 0.25  # seconds


@dataclass(frozen=True)
class Release:
    """The newest firmware for one kind of bridge."""

    version: str
    url: str
    md5: str
    notes_url: str | None


@callback
def usb_update_entity(hass: HomeAssistant, mac: str | None) -> str | None:
    """Return the entity for the updates of a bridge on a USB cable."""
    return er.async_get(hass).async_get_entity_id(UPDATE_DOMAIN, DOMAIN, mac) if mac else None


def check_button_id(mac: str) -> str:
    """Return the unique ID of the button that looks for updates of a bridge on a USB cable."""
    return f"{mac}-check-for-updates"


async def async_newest_version(hass: HomeAssistant) -> str:
    """Return the version on the website for bridges with Wi-Fi. Raises HandoverError."""
    text = await _async_download(hass, WIFI_MANIFEST, MANIFEST_TIMEOUT)
    try:
        return str(json_loads_object(text)["version"])
    except (KeyError, ValueError) as err:
        raise HandoverError("update_failed", f"There is no manifest at {WIFI_MANIFEST}") from err


async def async_find_release(hass: HomeAssistant, manifest: str, chip: str) -> Release:
    """Return what a manifest of ESP Web Tools has for a chip. Raises HandoverError."""
    text = await _async_download(hass, manifest, MANIFEST_TIMEOUT)
    try:
        data = json_loads_object(text)
        # The first one, as ESPHome does it on a bridge with Wi-Fi
        build = next((build for build in data["builds"] if build["chipFamily"] == chip), None)
        if build is None:
            raise HandoverError("update_failed", f"There is no firmware for {chip}")
        ota = build["ota"]
        return Release(
            str(data["version"]), urljoin(manifest, ota["path"]), ota["md5"], ota.get("release_url")
        )
    except (KeyError, TypeError, ValueError) as err:
        raise HandoverError("update_failed", f"There is no manifest at {manifest}") from err


async def _async_download(hass: HomeAssistant, url: str, timeout: int) -> bytes:
    # The bridge says where, so at least nobody on the way can change it
    if not url.startswith("https://"):
        raise HandoverError("update_failed", f"{url} doesn't start with https://")
    try:
        async with (
            asyncio.timeout(timeout),
            async_get_clientsession(hass).get(url) as answer,
        ):
            answer.raise_for_status()
            data = bytearray()
            async for part in answer.content.iter_chunked(65536):
                data += part
                if len(data) > MAX_SIZE:
                    raise HandoverError("update_failed", f"{url} is too big")
            return bytes(data)
    except (aiohttp.ClientError, TimeoutError) as err:
        reason = str(err) or "It takes too long"
        raise HandoverError("update_failed", f"Can't download {url}: {reason}") from err


def _md5(firmware: bytes) -> str:
    return hashlib.md5(firmware, usedforsecurity=False).hexdigest()


async def async_send(
    hass: HomeAssistant,
    bridge: UsbBridge,
    release: Release,
    progress: Callable[[float], None],
    *,
    is_for_wifi: bool = False,
) -> None:
    """Download the firmware and send it to the bridge, which then restarts. Raises HandoverError."""
    firmware = await _async_download(hass, release.url, DOWNLOAD_TIMEOUT)
    if await hass.async_add_executor_job(_md5, firmware) != release.md5:
        raise HandoverError("update_failed", "The download is damaged")

    if is_for_wifi:
        await bridge.async_ask(Request.LEAVE_USB, b"")
    start = struct.pack("<I", len(firmware)) + release.md5.encode()
    await bridge.async_ask(Request.START_UPDATE, start)
    for offset in range(0, len(firmware), CHUNK):
        progress(100 * offset / len(firmware))
        part = struct.pack("<I", offset) + firmware[offset : offset + CHUNK]
        await bridge.async_ask(Request.WRITE_UPDATE, part)
    progress(100)
    await bridge.async_ask(Request.FINISH_UPDATE, b"")


async def async_install(
    hass: HomeAssistant,
    bridge: UsbBridge,
    release: Release,
    progress: Callable[[float], None],
) -> None:
    """Install an update, and wait until the bridge answers with it. Raises HandoverError."""
    old = bridge.info
    await async_send(hass, bridge, release, progress)
    try:
        async with asyncio.timeout(RESTART_TIMEOUT):
            while not bridge.is_there or bridge.info is old:
                await asyncio.sleep(POLL)
    except TimeoutError as err:
        raise HandoverError("no_answer") from err
    if bridge.info["version"] == old["version"] != release.version:
        reason = "The new firmware did not work, so the bridge went back to the old one"
        raise HandoverError("update_failed", reason)
