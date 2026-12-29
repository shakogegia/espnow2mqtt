"""Signs new firmware for the devices and puts it on the MQTT server.

The bridge finds it there and sends it to a device. The private key stays in the config entry,
like the backup key, and with it in Home Assistant's own backups.
"""

import asyncio
from collections.abc import Callable
from itertools import batched

from cryptography.hazmat.primitives.asymmetric import ec
from homeassistant.components import mqtt
from homeassistant.config_entries import ConfigEntry
from homeassistant.core import HomeAssistant, callback

from . import firmware
from .firmware import FirmwareError, Updates

CONF_FIRMWARE_KEY = "firmware_key"

READ_TIMEOUT = 20  # seconds
AT_ONCE = 50  # messages


class FirmwareUpdates:
    """The one key for all devices, and what it signs."""

    def __init__(self, hass: HomeAssistant, entry: ConfigEntry, changed: Callable[[], None]):
        """Call "changed" when the page has something new to show."""
        self._hass = hass
        self._entry = entry
        self._changed = changed
        self._key = _load(entry.data.get(CONF_FIRMWARE_KEY))
        self._lock = asyncio.Lock()

    @property
    def public_key(self) -> str | None:
        """The key for the devices, or None as long as nobody has asked for one."""
        return firmware.public_text(self._key) if self._key else None

    @property
    def private_key(self) -> str | None:
        """The text of the key file, for a copy outside Home Assistant."""
        return self._entry.data.get(CONF_FIRMWARE_KEY)

    async def async_create_key(self) -> None:
        """Make a key, unless there is one. The devices trust only the one that they know."""
        if self._key is None:
            pem = await self._hass.async_add_executor_job(firmware.make_key)
            if self._key is None:  # nobody set one in between
                self._store(pem.decode())

    @callback
    def async_set_key(self, pem: str) -> None:
        """Use a key that somebody has already, such as that of tools/ota.py."""
        firmware.load_key(pem.encode())
        self._store(pem.strip() + "\n")

    def _store(self, pem: str) -> None:
        self._hass.config_entries.async_update_entry(
            self._entry, data={**self._entry.data, CONF_FIRMWARE_KEY: pem}
        )
        self._key = _load(pem)
        self._changed()

    async def async_check(self, image: bytes) -> Updates:
        """Return what the firmware says about itself. Refuses one that ends the updates."""
        # It looks through the whole file
        updates = await self._hass.async_add_executor_job(firmware.find_updates, image)
        if self._key is None:
            raise FirmwareError("no_firmware_key")
        if updates.public_key != self.public_key:
            raise FirmwareError("other_firmware_key")
        return updates

    async def async_publish(self, image: bytes, updates: Updates) -> None:
        """Put a firmware on the MQTT server, instead of an earlier one of the product."""
        # Hashing, signing and cutting a firmware takes too long for the event loop
        manifest, blocks = await self._hass.async_add_executor_job(_sign, image, updates, self._key)
        base = f"{firmware.TOPIC}/{updates.product}"
        async with self._lock:
            before = await self._async_kept(base)
            await self._hass.async_add_executor_job(
                firmware.check_published, before.get(base, b""), image, updates
            )
            not_kept = FirmwareError(
                "firmware_not_kept", size=str(firmware.BLOCK), count=str(len(blocks) + 1)
            )
            # A device sees a new manifest only when all of its blocks are there
            await self._async_keep(blocks)
            kept = await self._async_kept(base)
            if any(kept.get(topic) != block for topic, block in blocks.items()):
                useless = firmware.useless_topics(before, base, manifest, blocks)
                await self._async_keep(dict.fromkeys(useless, b""))
                raise not_kept
            await self._async_keep({base: manifest})
            await self._async_keep(
                {topic: b"" for topic in before if topic != base and topic not in blocks}
            )
            if await self._async_kept(base) != {base: manifest, **blocks}:
                raise not_kept

    async def _async_keep(self, messages: dict[str, bytes]) -> None:
        """Return once the server has them. An empty one deletes the topic."""
        for some in batched(messages.items(), AT_ONCE):
            await asyncio.gather(
                *(
                    mqtt.async_publish(self._hass, topic, payload, 1, retain=True)
                    for topic, payload in some
                )
            )

    async def _async_kept(self, base: str) -> dict[str, bytes]:
        """Return all that the server keeps for a product."""
        kept: dict[str, bytes] = {}
        end = f"{base}/end"
        subscribed, complete = asyncio.Event(), asyncio.Event()

        @callback
        def receive(msg: mqtt.ReceiveMessage) -> None:
            if msg.topic == end:
                complete.set()
            elif msg.retain:
                kept[msg.topic] = bytes(msg.payload)

        # With QoS 1, Mosquitto drops what comes after 1000 waiting messages
        qos = 0
        unsubscribe = await mqtt.async_subscribe(
            self._hass, f"{base}/#", receive, qos=qos, encoding=None
        )
        stop_waiting = mqtt.async_on_subscribe_done(self._hass, f"{base}/#", qos, subscribed.set)
        try:
            async with asyncio.timeout(READ_TIMEOUT):
                await subscribed.wait()
                # The server sends this one back after everything that it keeps
                await mqtt.async_publish(self._hass, end, b"end", 1)
                await complete.wait()
        except TimeoutError as err:
            raise FirmwareError("firmware_not_readable", topic=f"{base}/#") from err
        finally:
            stop_waiting()
            unsubscribe()
        return kept


def _sign(
    image: bytes, updates: Updates, key: ec.EllipticCurvePrivateKey
) -> tuple[bytes, dict[str, bytes]]:
    return firmware.make_manifest(image, updates, key), firmware.make_blocks(image, updates)


def _load(pem: str | None) -> ec.EllipticCurvePrivateKey | None:
    return firmware.load_key(pem.encode()) if pem else None
