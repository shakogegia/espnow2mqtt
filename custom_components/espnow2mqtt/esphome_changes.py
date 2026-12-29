"""Finds out which devices don't have the latest changes of their YAML in ESPHome.

ESPHome knows if a file has changed since its last build. It never sees what the bridge installs,
so whether a device has that build is up to us: both have its number.
"""

from collections.abc import Mapping
from dataclasses import dataclass
from typing import Any

from homeassistant.core import HomeAssistant

from .esphome_builder import COMPONENT, ESPHome, ESPHomeBuilder, product_of
from .firmware import FirmwareError, Updates, find_updates

LOGIN_ERRORS = ("esphome_needs_login", "esphome_login_refused")


@dataclass
class _File:
    """A YAML file with its last build.

    The build is 0 if ESPHome has none, such as after an edit that made it start from scratch.
    """

    state: tuple[bool, str]  # what ESPHome says, which changes with each edit and each build
    title: str
    seen: int  # the newest build on a device when this was read
    product: str = ""
    public_key: str | None = ""  # None if only the name of the file says the product
    build: int = 0

    @property
    def is_edited(self) -> bool:
        return self.state[0]


class ESPHomeChanges:
    """Compares the devices with ESPHome, for as long as somebody looks at the page."""

    def __init__(self, hass: HomeAssistant, builder: ESPHomeBuilder) -> None:
        """Start without knowing a file."""
        self._hass = hass
        self._builder = builder
        self._files: dict[str, _File] = {}
        # The builds that nobody has to install, for a device with an older one
        self._same: dict[tuple[str, str, int], int] = {}
        # The products of files that were never built, as far as their names say
        self._unbuilt: set[str] = set()
        self._stopped = False
        self._answered = False  # the last time
        self.problem: str | None = None  # why it didn't, as the key of a text

    async def async_check(self, installed: Mapping[str, int]) -> None:
        """Ask ESPHome again. "installed" has the newest build on the devices of each product."""
        if self._stopped or not self._builder.has_esphome:
            return
        try:
            esphome = self._builder.get_esphome()
            files, unbuilt = {}, set()
            for device in await esphome.async_devices():
                uses = device.get("loaded_integrations")
                # Older versions of ESPHome don't say it
                edited = device.get("has_pending_changes")
                if not uses or (edited is None and COMPONENT in uses):
                    unbuilt.add(product_of(device["name"]))
                if edited is None or COMPONENT not in (uses or ()):
                    continue
                name = device["configuration"]
                state = bool(edited), str(device.get("expected_config_hash"))
                file = self._files.get(name)
                newest = installed.get(file.product, 0) if file else 0
                if file is None or file.state != state or newest > max(file.build, file.seen):
                    file = _File(state, device.get("friendly_name") or "", newest)
                    await self._async_read(esphome, device, file)
                    file.seen = installed.get(file.product, 0)
                    # Kept if ESPHome is gone before the last one, as each one is work for it
                    self._files[name] = file
                files[name] = file
            self._files, self._unbuilt = files, unbuilt
            self._answered = True
            self.problem = None
        except FirmwareError as err:
            self._answered = False
            self.problem = err.key
            # The next try would fail as well, and ESPHome locks out who tries too often
            self._stopped = err.key in LOGIN_ERRORS

    async def _async_read(self, esphome: ESPHome, device: dict[str, Any], file: _File) -> None:
        name, own = device["configuration"], product_of(device["name"])
        try:
            image = await esphome.async_download(name)
            # It looks through the whole file
            updates = await self._hass.async_add_executor_job(find_updates, image)
        except FirmwareError as err:
            if err.key == "esphome_away" or err.key in LOGIN_ERRORS:
                raise
        else:
            file.product = updates.product
            file.public_key = updates.public_key
            file.build = updates.build
            return
        # ESPHome deletes a build when an edit removes a component, for example. What is in the YAML
        # is more work for it, but says the same.
        config = await esphome.async_config(name)
        if config is None:
            file.product, file.public_key = own, None
        elif updates := (config.get(COMPONENT) or {}).get("updates"):
            file.product = updates.get("product") or own
            file.public_key = updates.get("public_key") or ""

    def has_nothing_new(self, updates: Updates, build: int) -> None:
        """Remember that a new build is the same as the one on a device, except for its number."""
        yaml = (updates.product, updates.public_key)
        self._same[*yaml, build] = updates.build
        # Neither has it for the devices that an earlier build had nothing for
        self._same.update({key: updates.build for key in self._same if key[:2] == yaml})

    def changed_file(self, product: str, public_key: str, build: int, title: str) -> str | None:
        """Return the YAML file that has more than this build of a device, or None."""
        files = self._files_of(product, public_key)
        build = self._same.get((product, public_key, build), build)
        for name, file in files.items():
            if file.build == build:
                return name if file.is_edited else None
        # Several files can have the same product
        for name, file in sorted(files.items(), key=lambda item: item[1].title != title):
            return name if file.build > build or (not file.build and file.is_edited) else None
        return None

    def file_of(self, product: str, public_key: str, build: int, title: str) -> str | None:
        """Return the YAML file that a device was built from, or None."""
        files = self._files_of(product, public_key)
        build = self._same.get((product, public_key, build), build)
        # Several files can have the same product
        return min(
            files,
            key=lambda name: (files[name].build != build, files[name].title != title),
            default=None,
        )

    def is_up_to_date(self, product: str, public_key: str, build: int) -> bool:
        """Return if ESPHome has just said that there is nothing newer than this build."""
        build = self._same.get((product, public_key, build), build)
        return self._answered and any(
            file.build == build and not file.is_edited
            for file in self._files_of(product, public_key).values()
        )

    def is_missing(self, product: str) -> bool:
        """Return if ESPHome surely has no YAML for a product, such as one from Arduino."""
        # One that ESPHome can't read can be of any product, and so can one that says none
        products = {file.product if file.public_key else "" for file in self._files.values()}
        return self._answered and not {"", product} & products and product not in self._unbuilt

    def _files_of(self, product: str, public_key: str) -> dict[str, _File]:
        return {
            name: file
            for name, file in self._files.items()
            if file.product == product and file.public_key in (public_key, None)
        }
