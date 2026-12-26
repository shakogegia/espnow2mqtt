"""Builds the firmware of a device in ESPHome's own app, which Home Assistant knows already.

ESPHome's integration keeps the connection to it and can start a build. The app gives the file only
on the connection that its own page uses.
"""

import asyncio
from collections.abc import Callable, Iterable
from dataclasses import dataclass
import logging
import re
from typing import Any

from aiohttp import ClientError
from homeassistant.core import HomeAssistant, callback
from homeassistant.helpers.aiohttp_client import async_get_clientsession

from .firmware import FirmwareError

_LOGGER = logging.getLogger(__name__)

MANAGER = "esphome_dashboard_manager"  # in hass.data
COMPONENT = "espnow2mqtt_device"
OTA_FILE = "firmware.ota.bin"
ONLY_FILE = "firmware.bin"  # of an ESP8266, if ESPHome makes no other
ANSWER_TIMEOUT = 30  # seconds
FILE_TIMEOUT = 120
LAST_LINES = 25  # of a failed build, for the log

STEP = re.compile(r"\[(\d+)/(\d+)\]")
COLOR = re.compile(r"(?:\\033|\x1b)\[[\d;]*m")


@dataclass
class Build:
    """What the page shows of a build."""

    file: str = ""  # known once it is found
    percent: int | None = None
    sending: bool = False
    error: str = ""

    @property
    def running(self) -> bool:
        """Return if there is still something to wait for."""
        return not self.error

    def snapshot(self) -> dict[str, Any]:
        """Return it, ready for JSON."""
        return {**vars(self), "running": self.running}


@callback
def async_get_esphome(hass: HomeAssistant) -> Any | None:
    """Return the ESPHome app that Home Assistant found, or None."""
    # While ESPHome's integration starts, something else is there
    get = getattr(hass.data.get(MANAGER), "async_get", None)
    return get() if get else None


def _product_of(name: str) -> str:
    """Return the product of a device that has none in its YAML, as the component does it."""
    return name.replace("-", "_")


async def _async_find(esphome: Any, product: str, title: str) -> tuple[str, dict[str, Any] | None]:
    """Return the YAML file for a product, and its "updates" unless ESPHome can't read the file."""

    def rank(device: dict[str, Any]) -> tuple[bool, bool]:
        # Several files can have the same product
        return _product_of(device["name"]) != product, device.get("friendly_name") != title

    for device in sorted((esphome.data or {}).values(), key=rank):
        own = _product_of(device["name"])
        used = device.get("loaded_integrations")  # empty before the first build
        if used and COMPONENT not in used:
            continue
        file = device["configuration"]
        try:
            config = await esphome.api.get_config(file)
        except (ClientError, TimeoutError, ValueError):
            config = None
        if not isinstance(config, dict):
            if own == product:
                return file, None
            continue
        updates = (config.get(COMPONENT) or {}).get("updates") or {}
        if updates.get("product", own) == product and COMPONENT in config:
            return file, updates
    raise FirmwareError("not_in_esphome", product=product)


async def _async_ask(
    hass: HomeAssistant, url: str, command: str | None = None, **args: str
) -> dict[str, Any]:
    """Send a command as ESPHome's page does. Without one, only see if that would work."""
    session = async_get_clientsession(hass)
    try:
        async with session.ws_connect(f"{url}/ws") as client:
            hello = await client.receive_json(timeout=ANSWER_TIMEOUT)
            if hello.get("requires_auth", True):
                raise FirmwareError("esphome_needs_login")
            if command is None:
                return {}
            await client.send_json({"command": command, "message_id": "1", "args": args})
            while (answer := await client.receive_json(timeout=ANSWER_TIMEOUT)).get(
                "message_id"
            ) != "1":
                pass
    except (ClientError, TimeoutError, TypeError, ValueError, AttributeError) as err:
        raise FirmwareError("esphome_too_old") from err
    result = answer.get("result")
    if not isinstance(result, dict):
        _LOGGER.warning("ESPHome refused %s: %s", command, answer.get("details"))
        raise FirmwareError("no_file_from_esphome")
    return result


async def _async_download(hass: HomeAssistant, url: str, file: str) -> bytes:
    async def ask(name: str) -> dict[str, Any]:
        return await _async_ask(
            hass, url, "firmware/download_token", configuration=file, file=name
        )

    try:
        link = await ask(OTA_FILE)
    except FirmwareError as err:
        if err.key != "no_file_from_esphome":
            raise
        link = await ask(ONLY_FILE)
    session = async_get_clientsession(hass)
    try:
        async with session.get(
            f"{url}/api/firmware/download",
            params={"token": str(link.get("token"))},
            timeout=FILE_TIMEOUT,
        ) as response:
            response.raise_for_status()
            return await response.read()
    except (ClientError, TimeoutError) as err:
        raise FirmwareError("no_file_from_esphome") from err


def percent_of(line: str, most: int) -> tuple[int, int] | None:
    """Return the percent in a line of the build, and the number of steps.

    The start code of the chip is a small build of its own in between, so a line with fewer steps
    than "most" says nothing.
    """
    if (step := STEP.match(line)) is None:
        return None
    done, total = int(step[1]), int(step[2])
    return (100 * done // total, total) if total and total >= most else None


def _last_lines(lines: Iterable[str]) -> str:
    text = (COLOR.sub("", line).rstrip() for line in lines)
    return "\n".join([line for line in text if line][-LAST_LINES:])


class ESPHomeBuilder:
    """Lets ESPHome build, for one device or for many at once."""

    def __init__(self, hass: HomeAssistant, changed: Callable[[], None]) -> None:
        """Call "changed" when the page has something new to show."""
        self._hass = hass
        self._changed = changed
        # Reading a YAML file is work for ESPHome. It has a queue only for its builds.
        self._reading = asyncio.Lock()

    async def async_build(
        self, product: str, title: str, build: Build, check: Callable[[dict[str, Any]], None]
    ) -> bytes:
        """Return a new firmware for the devices of a product.

        "check" gets the updates of the YAML, to refuse one before the build, which can take
        minutes.
        """
        if (esphome := async_get_esphome(self._hass)) is None:
            raise FirmwareError("esphome_away")
        async with self._reading:
            await esphome.async_refresh()  # nothing else may have asked for its list
            if not esphome.last_update_success:
                raise FirmwareError("esphome_away")
            await _async_ask(self._hass, esphome.url)
            build.file, updates = await _async_find(esphome, product, title)
        self._changed()
        if updates is not None:
            check(updates)

        lines: list[str] = []
        most = 0

        def on_line(line: str) -> None:
            nonlocal most
            lines.append(line)
            if (found := percent_of(line, most)) is None:
                return
            percent, most = found
            if percent != build.percent:
                build.percent = percent
                self._changed()

        try:
            built = await esphome.api.compile(build.file, on_line)
        except (ClientError, TimeoutError, ValueError) as err:
            raise FirmwareError("esphome_away") from err
        if not built:
            _LOGGER.warning("ESPHome couldn't build %s:\n%s", build.file, _last_lines(lines))
            raise FirmwareError("build_failed", file=build.file)
        build.sending = True
        self._changed()
        return await _async_download(self._hass, esphome.url, build.file)
