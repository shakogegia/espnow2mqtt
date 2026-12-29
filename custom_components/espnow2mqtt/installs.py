"""Puts new firmware on devices through their bridge.

The firmware is a file that somebody uploads, or one that ESPHome builds here. The hub reads what
the bridge says about the firmware of each device, and this waits for it between the steps.
"""

import asyncio
from collections import defaultdict
from collections.abc import Callable
from dataclasses import dataclass
from datetime import datetime
import logging
import re
from typing import TYPE_CHECKING, Any

from homeassistant.components import mqtt
from homeassistant.config_entries import ConfigEntry
from homeassistant.core import HomeAssistant, callback
from homeassistant.exceptions import HomeAssistantError
from homeassistant.loader import async_get_loaded_integration

from .const import DOMAIN, LIBRARY_KEY_PREFIX, WATCHERS
from .errors import error
from .esphome_builder import Build, ESPHomeBuilder
from .esphome_changes import ESPHomeChanges
from .firmware import FirmwareError, Updates, chip, versions
from .updates import FirmwareUpdates

if TYPE_CHECKING:
    from .model import Device, Update

_LOGGER = logging.getLogger(__name__)

# How the bridge says which build a device has
BUILD = re.compile(r"(?:.* \()?build (\d+)\)?", re.DOTALL)
CHIP = re.compile(r"ESP32(-[A-Z]\d+)?|ESP8266")

OFFER_TIMEOUT = 10  # seconds
START_TIMEOUT = 5  # seconds


@dataclass(frozen=True)
class Built:
    """A firmware that ESPHome built, and that is on the MQTT server."""

    at: float  # in the loop's time
    updates: Updates
    chip: str | None
    file: str
    versions: frozenset[str]


def build_of(text: str) -> int:
    """Return the build number in a version as the bridge writes it, or 0."""
    found = BUILD.fullmatch(text)
    return int(found[1]) if found else 0


class Installs:
    """The builds in ESPHome, and the firmware that is on its way to a device."""

    def __init__(
        self,
        hass: HomeAssistant,
        entry: ConfigEntry,
        firmware: FirmwareUpdates,
        updates: dict[str, Update],
        online_device: Callable[[str], Device],
        changed: Callable[[], None],
    ) -> None:
        """Take what the hub knows.

        "updates" is what the bridges say about the firmware of each device, by its MAC address.
        "online_device" returns a device whose bridge is online, or raises an error for the
        person. Call "changed" when the page has something new to show.
        """
        self._hass = hass
        self._entry = entry
        self._firmware = firmware
        self._updates = updates
        self._online_device = online_device
        self._changed = changed
        self.builder = ESPHomeBuilder(hass, entry.options, changed)
        self.changes = ESPHomeChanges(hass, self.builder)
        # What the bridge has to say about the firmware of a device before the next step
        self._awaited: dict[str, tuple[Callable[[Update], bool], asyncio.Future[None]]] = {}
        self._builds: dict[str, Build] = {}
        self._asks_esphome = False
        # The last build of each product, for its other devices
        self._built: dict[str, Built] = {}
        self._building: defaultdict[str, asyncio.Lock] = defaultdict(asyncio.Lock)

    # What the page shows

    def snapshot(self) -> dict[str, Any]:
        """Return what the page shows of ESPHome."""
        problem = self.changes.problem
        return {
            "has_esphome": self.builder.has_esphome,
            "esphome_page": self.builder.page,
            # Why nobody knows what has changed in ESPHome
            "esphome_problem": str(error(problem)) if problem else None,
        }

    def device_snapshot(self, device: Device, update: Update | None) -> dict[str, Any]:
        """Return what the page shows of the build of a device and of its YAML file."""
        return {
            "build": build.snapshot() if (build := self._builds.get(device.mac)) else None,
            **self._esphome_state(device, update),
        }

    def _esphome_state(self, device: Device, update: Update | None) -> dict[str, Any]:
        """Return the YAML file of a device, and if it has changes that the device doesn't have."""
        key = self._firmware.public_key
        build = update and build_of(update.installed)
        if not (key and build and update.product):
            return {
                "esphome_file": None,
                "changed_file": None,
                "up_to_date": False,
                "not_in_esphome": False,
            }
        changes = self.changes
        return {
            "esphome_file": changes.file_of(update.product, key, build, device.name),
            "changed_file": changes.changed_file(update.product, key, build, device.name),
            "up_to_date": changes.is_up_to_date(update.product, key, build),
            "not_in_esphome": changes.is_missing(update.product),
        }

    # What the hub tells

    @callback
    def async_on_update(self, mac: str) -> None:
        """See if the bridge has said what a step waits for."""
        if mac in self._awaited and mac in self._updates:
            is_it, said = self._awaited[mac]
            if not said.done() and is_it(self._updates[mac]):
                said.set_result(None)

    @callback
    def async_forget(self, mac: str) -> None:
        """Drop the build of a device that is gone."""
        self._builds.pop(mac, None)

    # What the page does

    async def async_install(self, mac: str) -> None:
        """Let the bridge send the newest firmware to a device."""
        self._online_device(mac)
        await mqtt.async_publish(
            self._hass, f"{DOMAIN}/{mac}/set/{LIBRARY_KEY_PREFIX}update", "INSTALL", 1
        )

    async def async_update(self, mac: str, image: bytes) -> None:
        """Sign a firmware for a device, and let the bridge send it."""
        device = self._online_device(mac)
        if (build := self._builds.get(mac)) and not build.running:
            del self._builds[mac]  # what went wrong there doesn't matter any more
        try:
            updates = await self._firmware.async_check(image)
            self._check_firmware(device, updates, chip(image))
            await self._firmware.async_publish(image, updates)
        except FirmwareError as err:
            raise error(err.key, **err.placeholders) from err
        await self._async_install_build(mac, updates.build)

    async def _async_install_build(self, mac: str, build: int) -> None:
        """Install a firmware that is on the MQTT server."""
        # The bridge reads it, too, and ignores the user before that
        if not await self._async_await(mac, lambda u: build_of(u.latest) == build, OFFER_TIMEOUT):
            raise error("firmware_not_offered")
        offered = self._updates.get(mac)
        await self.async_install(mac)
        # Until it starts, the page would ask a person to install it. A problem can be an old one.
        await self._async_await(
            mac, lambda u: u.in_progress or (u is not offered and bool(u.problem)), START_TIMEOUT
        )

    async def _async_await(self, mac: str, is_it: Callable[[Update], bool], seconds: float) -> bool:
        """Wait until the bridge says something about the firmware of a device. Returns if it did."""
        said = self._hass.loop.create_future()
        self._awaited[mac] = is_it, said
        self.async_on_update(mac)
        try:
            async with asyncio.timeout(seconds):
                await said
        except TimeoutError:
            return False
        finally:
            self._awaited.pop(mac, None)
        return True

    @callback
    def async_build(self, mac: str, version: str | None = None) -> None:
        """Let ESPHome build new firmware for a device, and install it. The page shows how it goes.

        With the version of espnow2mqtt that the device should get, ESPHome gets the newest code
        first. The same version again is not installed then, unless the YAML has changes.
        """
        device = self._online_device(mac)
        now = self._takes_firmware(device)
        if self._firmware.public_key is None:
            raise error("no_firmware_key")
        if (build := self._builds.get(mac)) and build.running:
            raise error("build_running")
        self._builds[mac] = build = Build()
        self._changed()
        self._entry.async_create_background_task(
            self._hass,
            self._async_build(device, now.product, build, version),
            f"ESP-NOW build for {mac}",
        )

    async def _async_build(
        self, device: Device, product: str, build: Build, version: str | None
    ) -> None:
        asked_at = self._hass.loop.time()
        update = self._updates[device.mac]
        installed = ""

        def check(updates: dict[str, Any]) -> None:
            if not updates.get("public_key"):
                raise FirmwareError("firmware_without_updates")
            if updates["public_key"] != self._firmware.public_key:
                raise FirmwareError("other_firmware_key")

        def check_versions(file: str, found: frozenset[str], updates: Updates) -> None:
            if installed in found and version not in found:
                # Otherwise this build counts as a change that the device doesn't have
                self.changes.has_nothing_new(updates, build_of(update.installed))
                raise FirmwareError("same_version", file=file, version=installed)

        try:
            if version:
                # The YAML can have changes that the page doesn't show yet
                await self._async_compare_with_esphome()
                if not self._esphome_state(device, update)["changed_file"]:
                    installed = device.library
            # One build is enough for all devices of a product
            async with self._building[product]:
                built = self._built.get(product)
                if built is None or built.at < asked_at:
                    image = await self.builder.async_build(
                        product,
                        device.name,
                        build,
                        check,
                        fetch=version is not None,
                        installed=installed,
                    )
                    # It looks through the whole file
                    found = await self._hass.async_add_executor_job(versions, image)
                    updates = await self._firmware.async_check(image)
                    check_versions(build.file, found, updates)
                    await self.async_update(device.mac, image)
                    self._built[product] = Built(
                        self._hass.loop.time(),
                        updates,
                        chip(image),
                        build.file,
                        found,
                    )
                else:
                    check_versions(built.file, built.versions, built.updates)
                    self._check_firmware(device, built.updates, built.chip)
                    await self._async_install_build(device.mac, built.updates.build)
            self._builds.pop(device.mac, None)
        except FirmwareError as err:
            build.error = str(error(err.key, **err.placeholders))
        except HomeAssistantError as err:
            build.error = str(err)
        except Exception:
            _LOGGER.exception("Building the firmware of %s failed", device.mac)
            build.error = str(error("build_failed", file=build.file or product))
        self._changed()

    async def async_create_in_esphome(self, title: str, chip: str, example: str | None) -> str:
        """Make the config of a new device in ESPHome, and return the name of its file."""
        version = str(async_get_loaded_integration(self._hass, DOMAIN).version)
        try:
            return await self.builder.async_create(
                title, chip, self._firmware.public_key, example, version
            )
        except FirmwareError as err:
            raise error(err.key, **err.placeholders) from err

    @callback
    def async_look_at_esphome(self, now: datetime | None = None) -> None:
        """See what has changed in ESPHome, if somebody has the page open."""
        if not self._hass.data.get(WATCHERS) or self._asks_esphome:
            return
        self._asks_esphome = True
        self._entry.async_create_background_task(
            self._hass, self._async_ask_esphome(), "ESP-NOW changes in ESPHome"
        )

    async def _async_ask_esphome(self) -> None:
        try:
            await self._async_compare_with_esphome()
        finally:
            self._asks_esphome = False

    async def _async_compare_with_esphome(self) -> None:
        installed: dict[str, int] = {}
        for update in self._updates.values():
            if update.product:
                build = build_of(update.installed)
                installed[update.product] = max(build, installed.get(update.product, 0))
        if installed and self._firmware.public_key:
            await self.changes.async_check(installed)
            self._changed()

    def _takes_firmware(self, device: Device) -> Update:
        now = self._updates.get(device.mac)
        if now is None:
            raise error("updates_off")
        if not now.product:
            raise error("update_bridge_first")
        if now.in_progress:
            raise error("update_running")
        return now

    def _check_firmware(self, device: Device, updates: Updates, built_for: str | None) -> None:
        """Refuse a firmware that doesn't fit the device or isn't newer."""
        now = self._takes_firmware(device)
        if updates.product != now.product:
            raise error("other_product", product=updates.product, wanted=now.product)
        if built_for and CHIP.fullmatch(device.model) and built_for != device.model:
            raise error("other_chip", chip=built_for, wanted=device.model)
        if (installed := build_of(now.installed)) >= updates.build:
            raise error("old_build", build=str(updates.build), installed=str(installed))
