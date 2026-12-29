"""Builds the firmware of a device in ESPHome, on the connections that its own page uses.

ESPHome can be one of the apps of Home Assistant, which the Supervisor knows. For any other, such as
one in its own container, the options of this integration have the address.
"""

import asyncio
from collections.abc import Callable, Iterable, Mapping
from dataclasses import dataclass
import json
import logging
from pathlib import PurePosixPath
import re
from typing import Any

from aiohttp import (
    ClientError,
    ClientResponseError,
    ClientTimeout,
    WSMsgType,
    WSServerHandshakeError,
)
from homeassistant.const import CONF_PASSWORD, CONF_URL, CONF_USERNAME
from homeassistant.core import HomeAssistant, callback
from homeassistant.helpers.aiohttp_client import async_get_clientsession
from homeassistant.helpers.hassio import is_hassio
from homeassistant.util import slugify
from yarl import URL

from .firmware import FirmwareError, numbers
from .starter import MAX_HOST_NAME, NO_EXAMPLES, example_yaml, starter_yaml

_LOGGER = logging.getLogger(__name__)

# ESPHome among the apps of Home Assistant: its own, with its beta and dev versions, or a copy
APP = re.compile(r"(?:[0-9a-z]+_)?esphome(?:-beta|-dev)?")
COMPONENT = "espnow2mqtt_device"
EXAMPLES_URL = "https://raw.githubusercontent.com/shakogegia/espnow2mqtt"
EXAMPLE_TIMEOUT = 20  # seconds
OTA_FILE = "firmware.ota.bin"
ONLY_FILE = "firmware.bin"  # of an ESP8266, if ESPHome makes no other
FETCH_FILE = "espnow2mqtt.yaml"  # which doesn't exist
ANSWER_TIMEOUT = 30  # seconds
FETCH_TIMEOUT = 120  # it may get the whole repo
READ_TIMEOUT = ClientTimeout(total=60)  # it checks the whole YAML file
FILE_TIMEOUT = ClientTimeout(total=120)
HEARTBEAT = 30  # finds out during a build that ESPHome is gone
PORT = 6052
LAST_LINES = 25  # of a failed build, for the log

RELEASE = re.compile(r"v?(\d+\.\d+\.\d+)")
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
def _app(hass: HomeAssistant) -> tuple[str, str] | None:
    """Return the address and the name of ESPHome as an app of Home Assistant, or None."""
    if not is_hassio(hass):
        return None
    # Only here, because it is there only on Home Assistant OS
    from homeassistant.components.hassio import (  # noqa: PLC0415
        HassioNotReadyError,
        get_addons_info,
    )

    try:
        apps = get_addons_info(hass)
    except HassioNotReadyError:
        return None
    # The released one before its beta and dev versions
    for slug in sorted(apps, key=len):
        info = apps[slug]
        if not info or not APP.fullmatch(slug) or info.get("state") != "started":
            continue
        if not (port := info.get("ingress_port")):
            continue
        # It shares the network of the computer, and then takes Home Assistant only from there
        host = "127.0.0.1" if info.get("host_network") else info.get("ip_address")
        return f"http://{host}:{port}", slug
    return None


@callback
def esphome_url(hass: HomeAssistant, options: Mapping[str, Any]) -> str | None:
    """Return where ESPHome is, from the options or as an app of Home Assistant, or None."""
    if url := options.get(CONF_URL):
        return url
    app = _app(hass)
    return app[0] if app else None


@callback
def esphome_page(hass: HomeAssistant, options: Mapping[str, Any]) -> str | None:
    """Return where a browser finds ESPHome. For an app it is a path in Home Assistant."""
    if url := options.get(CONF_URL):
        return url
    app = _app(hass)
    return f"/app/{app[1]}" if app else None


def login_for(options: Mapping[str, Any], url: str) -> tuple[str, str]:
    """Return the user name and password from the options, which only their own address may get."""
    if options.get(CONF_URL) != url:
        return "", ""
    return options.get(CONF_USERNAME, ""), options.get(CONF_PASSWORD, "")


def full_url(address: str) -> str:
    """Return the URL for what somebody typed, such as 192.0.2.10. Raises ValueError."""
    address = address.strip()
    has_scheme = "://" in address
    url = URL(address if has_scheme else f"http://{address}")
    if url.scheme not in ("http", "https") or not url.host or url.user or url.password:
        raise ValueError("Not an address of a page")
    if not has_scheme and url.explicit_port is None:
        url = url.with_port(PORT)
    # Copied while the page was open at one of its devices
    return str(url.with_path(url.path.split("/device/")[0])).rstrip("/")


def product_of(name: str) -> str:
    """Return the product of a device that has none in its YAML, as the component does it."""
    return name.replace("-", "_")


class ESPHome:
    """An ESPHome Device Builder. Every failure is a FirmwareError."""

    def __init__(
        self, hass: HomeAssistant, url: str, username: str = "", password: str = ""
    ) -> None:
        """Take the login only from the options, together with the address."""
        self.url = url
        self._session = async_get_clientsession(hass)
        self._login = {"username": username, "password": password} if username else None
        self._headers: dict[str, str] = {}
        self._connected = False

    async def async_connect(self) -> None:
        """See if ESPHome answers and has all that a build needs, and log in."""
        await self._async_ask()
        self._connected = True

    async def _async_ask(
        self, command: str | None = None, *, timeout: int = ANSWER_TIMEOUT, **args: str
    ) -> dict[str, Any]:
        """Send a command as ESPHome's page does. Without one, only log in."""
        try:
            async with (
                asyncio.timeout(timeout),
                self._session.ws_connect(f"{self.url}/ws", headers=self._headers) as client,
            ):

                async def ask(command: str, args: dict[str, str]) -> dict[str, Any]:
                    await client.send_json(
                        {"command": command, "message_id": command, "args": args}
                    )
                    while (answer := await client.receive_json()).get("message_id") != command:
                        pass
                    return answer

                if (await client.receive_json()).get("requires_auth", True):
                    if self._login is None:
                        raise FirmwareError("esphome_needs_login")
                    token = ((await ask("auth/login", self._login)).get("result") or {}).get(
                        "token"
                    )
                    if not token:
                        raise FirmwareError("esphome_login_refused")
                    # It stays valid for weeks, and each login makes a new one
                    self._headers = {"Authorization": f"Bearer {token}"}
                if command is None:
                    return {}
                answer = await ask(command, args)
        except (WSServerHandshakeError, TypeError, ValueError, AttributeError) as err:
            raise FirmwareError("esphome_too_old") from err
        except (ClientError, TimeoutError) as err:
            raise FirmwareError("esphome_away") from err
        result = answer.get("result")
        if answer.get("error_code") == "already_exists":
            raise FirmwareError("already_in_esphome")
        if not isinstance(result, dict):
            _LOGGER.warning("ESPHome refused %s: %s", command, answer.get("details"))
            raise FirmwareError("no_file_from_esphome")
        return result

    async def _async_get(self, path: str, **params: str) -> Any:
        async with self._session.get(
            f"{self.url}/{path}", params=params, headers=self._headers, timeout=READ_TIMEOUT
        ) as response:
            response.raise_for_status()
            return await response.json()

    async def async_devices(self) -> list[dict[str, Any]]:
        """Return what ESPHome says about each YAML file."""
        if not self._connected:
            await self.async_connect()
        try:
            return (await self._async_get("devices"))["configured"]
        except (ClientError, TimeoutError, ValueError, KeyError) as err:
            self._connected = False  # the login may have ended
            raise FirmwareError("esphome_away") from err

    async def async_config(self, file: str) -> dict[str, Any] | None:
        """Return what is in a YAML file, or None if ESPHome can't read it."""
        try:
            config = await self._async_get("json-config", configuration=file)
        except ClientError, TimeoutError, ValueError:
            return None
        return config if isinstance(config, dict) else None

    async def async_find(self, product: str, title: str) -> tuple[str, dict[str, Any] | None]:
        """Return the YAML file for a product, and what is in it unless ESPHome can't read it."""

        def rank(device: dict[str, Any]) -> tuple[bool, bool]:
            # Several files can have the same product
            return product_of(device["name"]) != product, device.get("friendly_name") != title

        for device in sorted(await self.async_devices(), key=rank):
            own = product_of(device["name"])
            used = device.get("loaded_integrations")  # empty before the first build
            if used and COMPONENT not in used:
                continue
            file = device["configuration"]
            if (config := await self.async_config(file)) is None:
                if own == product:
                    return file, None
                continue
            updates = (config.get(COMPONENT) or {}).get("updates") or {}
            if updates.get("product", own) == product and COMPONENT in config:
                return file, config
        raise FirmwareError("not_in_esphome", product=product)

    async def async_fetch(self, file: str, config: dict[str, Any]) -> None:
        """Let ESPHome get the newest code for a YAML file, which it does only once a day.

        Its copy is for all files with the same source. So checking another YAML, which says
        "refresh: 0s", renews it. That one is only sent, and no file changes.
        """
        sources = [
            {"source": part["source"], "components": [COMPONENT], "refresh": "0s"}
            for part in _sources(config)
            if part.get("refresh") != "0s"
        ]
        if not sources:
            return
        # For each name that ESPHome checks, it keeps a process in memory for 10 minutes. The folder
        # says where its copy is.
        name = str(PurePosixPath(file).with_name(FETCH_FILE))
        text = json.dumps({"esphome": {"name": "fetch"}, "external_components": sources})
        try:
            await self._async_ask(
                "editor/validate_yaml", timeout=FETCH_TIMEOUT, configuration=name, content=text
            )
        except FirmwareError:
            # The build shows if it matters
            _LOGGER.warning("ESPHome didn't get the newest code for %s", file)

    async def async_create(self, name: str, title: str, content: str) -> str:
        """Make a YAML file for a new device, and return its name. Never replaces one."""
        try:
            answer = await self._async_ask(
                "devices/create", name=name, friendly_name=title, file_content=content
            )
        except FirmwareError as err:
            if err.key == "no_file_from_esphome":
                raise FirmwareError("not_created_in_esphome") from err
            if err.key == "already_in_esphome":
                raise FirmwareError(err.key, file=f"{name}.yaml") from err
            raise
        return str(answer.get("configuration") or f"{name}.yaml")

    async def async_compile(self, file: str, on_line: Callable[[str], None]) -> bool:
        """Build, and return if that worked."""
        try:
            async with self._session.ws_connect(
                f"{self.url}/compile", headers=self._headers, heartbeat=HEARTBEAT
            ) as client:
                await client.send_json({"type": "spawn", "configuration": file})
                async for message in client:
                    if message.type is not WSMsgType.TEXT:
                        break
                    event = message.json()
                    if event.get("event") == "exit":
                        return event.get("code") == 0
                    if event.get("event") == "line":
                        on_line(event["data"])
        except (ClientError, TimeoutError, ValueError) as err:
            raise FirmwareError("esphome_away") from err
        raise FirmwareError("esphome_away")  # it stopped in between

    async def async_download(self, file: str) -> bytes:
        """Return the firmware of the last build."""

        async def ask(name: str) -> dict[str, Any]:
            return await self._async_ask("firmware/download_token", configuration=file, file=name)

        try:
            link = await ask(OTA_FILE)
        except FirmwareError as err:
            if err.key != "no_file_from_esphome":
                raise
            link = await ask(ONLY_FILE)
        try:
            async with self._session.get(
                f"{self.url}/api/firmware/download",
                params={"token": str(link.get("token"))},
                timeout=FILE_TIMEOUT,
            ) as response:
                response.raise_for_status()
                return await response.read()
        except ClientResponseError as err:
            raise FirmwareError("no_file_from_esphome") from err
        except (ClientError, TimeoutError) as err:
            raise FirmwareError("esphome_away") from err


def _sources(config: dict[str, Any]) -> list[dict[str, Any]]:
    """Return where a YAML gets the component from, if that is a repo."""
    parts = config.get("external_components")
    return [
        part
        for part in (parts if isinstance(parts, list) else [])
        if isinstance(part, dict)
        and isinstance(source := part.get("source"), dict)
        and source.get("type") == "git"
        and ((names := part.get("components", "all")) == "all" or COMPONENT in names)
    ]


def _check_release(file: str, config: dict[str, Any], installed: str) -> None:
    """Refuse a YAML that always takes the release that the device has, or an older one."""
    for part in _sources(config):
        ref = str(part["source"].get("ref"))
        if (found := RELEASE.fullmatch(ref)) and numbers(found[1]) <= numbers(installed):
            raise FirmwareError("fixed_version", file=file, ref=ref)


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

    def __init__(
        self, hass: HomeAssistant, options: Mapping[str, Any], changed: Callable[[], None]
    ) -> None:
        """Call "changed" when the page has something new to show."""
        self._hass = hass
        self._options = options
        self._changed = changed
        self._esphome: ESPHome | None = None
        # Reading a YAML file is work for ESPHome. It has a queue only for its builds.
        self._reading = asyncio.Lock()

    @property
    def has_esphome(self) -> bool:
        """Return if there is an ESPHome that can build."""
        return esphome_url(self._hass, self._options) is not None

    def get_esphome(self) -> ESPHome:
        """Return the ESPHome that builds."""
        if (url := esphome_url(self._hass, self._options)) is None:
            raise FirmwareError("esphome_away")
        if self._esphome is None or self._esphome.url != url:
            self._esphome = ESPHome(self._hass, url, *login_for(self._options, url))
        return self._esphome

    @property
    def page(self) -> str | None:
        """Return where a browser finds ESPHome."""
        return esphome_page(self._hass, self._options)

    async def async_create(
        self, title: str, chip: str, key: str | None, example: str | None, version: str
    ) -> str:
        """Make the config of a new device in ESPHome, and return the name of its file.

        It can be an example of the repo, as it is in this version.
        """
        name = slugify(title, separator="-")[:MAX_HOST_NAME].strip("-")
        if name in ("", "unknown") or not title.isprintable():
            raise FirmwareError("no_device_name")
        esphome = self.get_esphome()
        if example and chip not in NO_EXAMPLES:
            text = await self._async_get_example(example, version)
            try:
                content = example_yaml(text, name, title, chip, key)
            except ValueError as err:
                raise FirmwareError("no_example") from err
        else:
            content = starter_yaml(name, title, chip, key)
        return await esphome.async_create(name, title, content)

    async def _async_get_example(self, example: str, version: str) -> str:
        # ESPHome gets the component from there, too
        url = f"{EXAMPLES_URL}/v{version}/examples/esphome/{example}.yaml"
        try:
            async with async_get_clientsession(self._hass).get(
                url, timeout=ClientTimeout(total=EXAMPLE_TIMEOUT), raise_for_status=True
            ) as answer:
                return await answer.text()
        except (ClientError, TimeoutError, ValueError) as err:
            raise FirmwareError("no_example") from err

    async def async_build(
        self,
        product: str,
        title: str,
        build: Build,
        check: Callable[[dict[str, Any]], None],
        *,
        fetch: bool = False,
        installed: str = "",
    ) -> bytes:
        """Return a new firmware for the devices of a product.

        "check" gets the updates of the YAML, to refuse one before the build, which can take
        minutes. "fetch" gets the newest code first. With "installed", which is the version of
        espnow2mqtt in the device, a YAML that can't get a newer one is refused, too.
        """
        esphome = self.get_esphome()
        async with self._reading:
            await esphome.async_connect()
            build.file, config = await esphome.async_find(product, title)
            self._changed()
            if config is not None:
                check((config.get(COMPONENT) or {}).get("updates") or {})
                if installed:
                    _check_release(build.file, config, installed)
                if fetch:
                    await esphome.async_fetch(build.file, config)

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

        if not await esphome.async_compile(build.file, on_line):
            _LOGGER.warning("ESPHome couldn't build %s:\n%s", build.file, _last_lines(lines))
            raise FirmwareError("build_failed", file=build.file)
        build.sending = True
        self._changed()
        return await esphome.async_download(build.file)
