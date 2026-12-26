"""New versions of the ready sensor, which people install from the website.

The website has a file for each chip, and what the project signed about it. They go to the MQTT
server as they are, and from there on it is an update like any other: the bridge offers it, and the
device checks the signature. So Home Assistant can only pass them on.
"""

import asyncio
import base64
import binascii
from collections.abc import Callable, Iterable
from datetime import datetime, timedelta
import hashlib
import logging

from homeassistant.core import CALLBACK_TYPE, HomeAssistant, callback
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers.event import async_call_later, async_track_time_interval

from . import firmware
from .const import DOCS
from .firmware import CHIPS, FirmwareError
from .updates import FirmwareUpdates
from .usb_update import async_download_firmware, async_find_build

MANIFEST = f"{DOCS}/firmware/sensor/manifest.json"
PREFIX = "espnow2mqtt_sensor_"  # and the chip, as in firmware/sensor-esp32.yaml

EVERY = timedelta(hours=6)  # as for the bridges
SOON = 30  # seconds, for the messages of all devices to arrive first

_FAMILIES = {name.lower().replace("-", ""): name for name in CHIPS.values()}

_LOGGER = logging.getLogger(__name__)


def is_ready(product: str) -> bool:
    """Return if this is the product of a sensor from the website."""
    return product.startswith(PREFIX)


class ReadyFirmware:
    """Offers the newest version to the ready sensors."""

    def __init__(
        self,
        hass: HomeAssistant,
        updates: FirmwareUpdates,
        builds: Callable[[], Iterable[tuple[str, int, bool]]],
    ) -> None:
        """Take what returns the devices: product, newest build on offer, and if they install one."""
        self._hass = hass
        self._updates = updates
        self._builds = builds
        self._seen: set[str] = set()
        self._timer: CALLBACK_TYPE | None = None
        self._interval: CALLBACK_TYPE | None = None
        self._lock = asyncio.Lock()

    @callback
    def async_start(self) -> None:
        """Look for a new version from time to time."""
        self._interval = async_track_time_interval(self._hass, self.async_check, EVERY)

    @callback
    def async_stop(self) -> None:
        """Don't look any more."""
        for stop in (self._timer, self._interval):
            if stop:
                stop()
        self._timer = self._interval = None

    @callback
    def async_seen(self, product: str) -> None:
        """Look soon, if this is the first sensor of its kind."""
        if not is_ready(product) or product in self._seen:
            return
        self._seen.add(product)
        if self._timer is None and self._interval:
            self._timer = async_call_later(self._hass, SOON, self._async_first_check)

    async def _async_first_check(self, now: datetime) -> None:
        self._timer = None
        await self.async_check()

    async def async_check(self, now: datetime | None = None) -> None:
        """Put the newest version on the MQTT server, for each kind of sensor that has an older one."""
        async with self._lock:
            oldest: dict[str, int] = {}
            for product, build, _ in self._builds():
                if is_ready(product):
                    oldest[product] = min(build, oldest.get(product, build))
            for product, build in oldest.items():
                if self._installs(product):
                    continue
                try:
                    await self._async_offer(product, build)
                except (FirmwareError, HomeAssistantError) as err:
                    # Home Assistant may have no internet, and then it tries again later
                    _LOGGER.info("Can't get an update for %s: %s", product, err)

    def _installs(self, product: str) -> bool:
        """Return if the bridge still needs the version that is there."""
        return any(installs for found, _, installs in self._builds() if found == product)

    async def _async_offer(self, product: str, known: int) -> None:
        family = _FAMILIES.get(product.removeprefix(PREFIX), "")
        _, url, ota = await async_find_build(self._hass, MANIFEST, family)
        try:
            manifest = base64.b64decode(ota["signed"], validate=True)
        except (KeyError, TypeError, binascii.Error):
            return  # a release from before these updates
        build, digest = firmware.read_manifest(manifest) or (0, b"")
        if build <= known:
            return
        image = await async_download_firmware(self._hass, url)
        updates = firmware.find_updates(image)
        if hashlib.sha256(image).digest() != digest or updates.product != product:
            raise FirmwareError("other_product", product=updates.product, wanted=product)
        if self._installs(product):
            return  # somebody started an update during the download
        await self._updates.async_publish_signed(manifest, image, updates)
        _LOGGER.info("Offers version %s to the sensors with %s", updates.version, family)
