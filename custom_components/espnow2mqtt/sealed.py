"""Seals a secret for one bridge, so that it can go a way where others read along.

ESPHome's integration makes an action in Home Assistant for each action of the bridge. Everything
in Home Assistant sees with which values an action runs. So the bridge first gives out a public key
that works once, and the secret goes back under a key that only the two sides have. The docs have
the exact form, in protocol.md under "Sealed secrets". The bridge's side is lib/espnow2mqtt/src/
espnow2mqtt/sealed.cpp.
"""

import base64
import hashlib
import hmac

from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey, X25519PublicKey
from cryptography.hazmat.primitives.ciphers.aead import AESCCM

MARK = b"e2m-sealed-1:"
MQTT_LOGIN = "mqtt-login"
BACKUP_KEY = "backup-key"

KEY_SIZE = 16  # bytes, for AES-128
TAG_SIZE = 8
NONCE = bytes(13)  # the key is for this one secret


def seal(
    receiver: str, purpose: str, secret: bytes, *, sender: X25519PrivateKey | None = None
) -> str:
    """Return the secret for the bridge that gave out this key. Raises ValueError for another kind of key.

    Only a test chooses the sender's key.
    """
    try:
        public = base64.b64decode(receiver, validate=True)
        theirs = X25519PublicKey.from_public_bytes(public)
    except (ValueError, TypeError) as err:
        raise ValueError("not a key") from err
    sender = sender or X25519PrivateKey.generate()
    ours = sender.public_key().public_bytes_raw()
    key = hmac.new(sender.exchange(theirs), MARK + public + ours, hashlib.sha256).digest()
    sealed = AESCCM(key[:KEY_SIZE], tag_length=TAG_SIZE).encrypt(
        NONCE, secret, MARK + purpose.encode()
    )
    return base64.b64encode(ours + sealed).decode()


def mqtt_login_secret(host: str, port: int, username: str, password: str) -> bytes:
    """Return a server and a login as the bridge reads them: the port, then each text after its size."""
    out = port.to_bytes(2, "little")
    for text in (host, username, password):
        raw = text.encode()
        out += len(raw).to_bytes(2, "little") + raw
    return out
