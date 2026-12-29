"""A bridge on Wi-Fi as ESPHome's integration shows it to the rest of Home Assistant.

That is an entry, an entity, and an action in Home Assistant for each action of the bridge, such as
esphome.espnow2mqtt_040506_set_led. The tests see what a bridge got: for a sealed secret, what the
bridge reads in it, opened here with other code than the integration seals it with.
"""

import base64
from collections.abc import Callable
from dataclasses import dataclass, field
import hashlib
import hmac
from typing import Any

from cryptography.exceptions import InvalidTag
from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey, X25519PublicKey
from cryptography.hazmat.primitives.ciphers.aead import AESCCM
from homeassistant.core import HomeAssistant, ServiceCall, SupportsResponse
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers import device_registry as dr, entity_registry as er
from pytest_homeassistant_custom_component.common import (
    MockConfigEntry,
    MockModule,
    mock_integration,
    mock_platform,
)

MARK = b"e2m-sealed-1:"
SEALED = {"connect_mqtt_sealed": "mqtt-login", "set_backup_key_sealed": "backup-key"}
ACTIONS = ("seal_key", "connect_mqtt", *SEALED, "set_backup_key")
UNREADABLE = "The bridge can't read this secret"
WITH_ANSWER = ("seal_key", "scan_channels")


def mock_esphome(hass: HomeAssistant) -> None:
    """Stand in for the code of ESPHome's integration, which Home Assistant asks when an entry goes.

    The real one needs the packages of the voice assistant.
    """

    async def done(hass: HomeAssistant, entry: MockConfigEntry) -> bool:
        return True

    mock_integration(hass, MockModule("esphome", async_setup_entry=done, async_unload_entry=done))
    mock_platform(hass, "esphome.config_flow", None)


def open_sealed(receiver: X25519PrivateKey, purpose: str, sealed: str) -> bytes:
    """Return the secret, as the bridge opens it. Raises InvalidTag."""
    raw = base64.b64decode(sealed, validate=True)
    sender, rest = raw[:32], raw[32:]
    shared = receiver.exchange(X25519PublicKey.from_public_bytes(sender))
    message = MARK + receiver.public_key().public_bytes_raw() + sender
    key = hmac.new(shared, message, hashlib.sha256).digest()[:16]
    return AESCCM(key, tag_length=8).decrypt(bytes(13), rest, MARK + purpose.encode())


def read_login(secret: bytes) -> dict[str, Any]:
    """Return the server and the login in a secret."""
    port, rest = int.from_bytes(secret[:2], "little"), secret[2:]
    texts = []
    for _ in range(3):
        size = int.from_bytes(rest[:2], "little")
        texts.append(rest[2 : 2 + size].decode())
        rest = rest[2 + size :]
    assert not rest
    return dict(zip(("host", "port", "username", "password"), (texts[0], port, *texts[1:])))


def timed_out() -> HomeAssistantError:
    """Return what ESPHome's integration raises when the bridge doesn't answer."""
    return HomeAssistantError(
        translation_domain="esphome",
        translation_key="action_call_timeout",
        translation_placeholders={"call_name": "", "device_name": ""},
    )


def lost() -> HomeAssistantError:
    """Return what ESPHome's integration raises when its connection to the bridge is gone."""
    error = refusal("Not connected")
    error.__cause__ = ConnectionError("Not connected")
    return error


def refusal(reason: str) -> HomeAssistantError:
    """Return what ESPHome's integration raises when the bridge says no."""
    return HomeAssistantError(
        translation_domain="esphome",
        translation_key="action_call_failed",
        translation_placeholders={"call_name": "", "device_name": "", "error": reason},
    )


@dataclass
class Bridge:
    """What the test decides about the bridge, and what the bridge got."""

    hass: HomeAssistant
    mac: str = "b10203040506"
    name: str = ""  # in its YAML. That of the firmware from the browser ends like its address.
    actions: tuple[str, ...] = ACTIONS
    project: str | None = "shakogegia.espnow2mqtt"
    connected: bool = True
    # Each for one call, and then yes: if it worked and the bridge's words, or what ESPHome raises
    answers: list[tuple[bool, str] | Exception] = field(default_factory=list)
    has_update: bool = True  # an entity for its firmware, as the firmware from the browser has
    on_call: Callable[[], None] | None = None  # what a call that works sets off
    key_error: str = ""  # what it says to every backup key
    data: dict[str, Any] = field(default_factory=dict)  # what an action with an answer says
    calls: list[tuple[str, dict[str, Any]]] = field(default_factory=list)
    seen: list[dict[str, Any]] = field(default_factory=list)  # as everything in Home Assistant
    entry: MockConfigEntry | None = None
    entity_id: str | None = None

    def __post_init__(self) -> None:
        self.name = self.name or f"espnow2mqtt-{self.mac[-6:]}"
        self._key: X25519PrivateKey | None = None

    @property
    def start(self) -> str:
        """How the names of its actions in Home Assistant start."""
        return self.name.replace("-", "_")

    @property
    def logins(self) -> list[tuple[str, dict[str, Any]]]:
        """The MQTT logins that it got, without anything else."""
        return [call for call in self.calls if call[0] == "connect_mqtt"]

    @property
    def keys(self) -> list[str]:
        """The backup keys that it got."""
        return [values["key"] for action, values in self.calls if action == "set_backup_key"]

    def add_entry(self, title: str = "Bridge", **more: Any) -> MockConfigEntry:
        """Put it into ESPHome's integration, without a connection yet."""
        self.entry = MockConfigEntry(
            domain="esphome", unique_id=dr.format_mac(self.mac), title=title, **more
        )
        self.entry.add_to_hass(self.hass)
        return self.entry

    def connect(self) -> None:
        """Do what ESPHome's integration does when it reaches the bridge."""
        assert self.entry
        self.connected = True
        maker, model = self.project.split(".") if self.project else ("espressif", "esp32")
        device = dr.async_get(self.hass).async_get_or_create(
            config_entry_id=self.entry.entry_id,
            connections={(dr.CONNECTION_NETWORK_MAC, dr.format_mac(self.mac))},
            manufacturer=maker,
            model=model,
            name="Bridge",
        )
        if self.has_update:
            entity = er.async_get(self.hass).async_get_or_create(
                "update",
                "esphome",
                f"{dr.format_mac(self.mac)}-update-firmware",
                config_entry=self.entry,
                device_id=device.id,
                suggested_object_id=f"{self.start}_firmware",
            )
            self.entity_id = entity.entity_id
            self.hass.states.async_set(self.entity_id, "off")
        self.set_actions(*self.actions)

    def set_actions(self, *actions: str) -> None:
        """Have these actions, as after another firmware."""
        wanted = {f"{self.start}_{action}": action for action in actions}
        known = set(self.hass.services.async_services_for_domain("esphome"))
        for name in known - set(wanted):
            if name.startswith(f"{self.start}_"):
                self.hass.services.async_remove("esphome", name)
        self.actions = actions
        for name, action in wanted.items():
            if name in known:
                continue
            self.hass.services.async_register(
                "esphome",
                name,
                self._run,
                supports_response=SupportsResponse.OPTIONAL
                if action in WITH_ANSWER
                else SupportsResponse.NONE,
            )

    def disconnect(self) -> None:
        """Lose the bridge. ESPHome's integration keeps its actions."""
        self.connected = False
        if self.entity_id:
            self.hass.states.async_set(self.entity_id, "unavailable")

    async def _run(self, call: ServiceCall) -> dict[str, Any] | None:
        action = call.service.removeprefix(f"{self.start}_")
        values = dict(call.data)
        self.seen.append(values)
        if not self.connected:
            raise lost()
        if self.answers and isinstance(self.answers[0], Exception):
            raise self.answers.pop(0)
        if action == "seal_key":
            self._key = X25519PrivateKey.generate()
            public = self._key.public_key().public_bytes_raw()
            return {"key": base64.b64encode(public).decode(), "mac": self.mac}
        if action in SEALED:
            key, self._key = self._key, None
            try:
                assert key
                secret = open_sealed(key, SEALED[action], values["sealed"])
            except AssertionError, InvalidTag:
                raise refusal(UNREADABLE) from None
            if action == "connect_mqtt_sealed":
                action, values = "connect_mqtt", read_login(secret)
            else:
                action, values = "set_backup_key", {"key": secret.decode()}
        self.calls.append((action, values))
        if action == "set_backup_key":
            success, reason = not self.key_error, self.key_error
        else:
            success, reason = self.answers.pop(0) if self.answers else (True, "")
        if not success:
            raise refusal(reason)
        if self.on_call:
            self.on_call()
        return self.data if call.return_response else None
