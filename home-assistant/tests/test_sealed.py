"""A secret that only one bridge can read, as the bridge's own code expects it."""

import base64

from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey
import pytest

from custom_components.espnow2mqtt.sealed import MQTT_LOGIN, mqtt_login_secret, seal
from esphome_standin import open_sealed, read_login

RECEIVER = X25519PrivateKey.from_private_bytes(bytes(range(1, 33)))
SENDER = X25519PrivateKey.from_private_bytes(bytes(range(101, 133)))
PUBLIC = base64.b64encode(RECEIVER.public_key().public_bytes_raw()).decode()
LOGIN = ("192.0.2.7", 1883, "bridges", "battery staple")


def test_what_the_bridge_reads():
    """The same value is in test/host/test_sealed.cpp, where the bridge's code opens it."""
    sealed = seal(PUBLIC, MQTT_LOGIN, mqtt_login_secret(*LOGIN), sender=SENDER)
    assert sealed == (
        "VxR2nRFr92Q2rnS8eT0sMK0ZA8WaxSc4BcfiaYtBDDaPQ0T5sAfxKw6c4LZ2L2npvrqQGPY0pBkkq6O9AiCB9gw3ygGy"
        "YEPHrjxp66TI"
    )


def test_each_secret_has_its_own_key():
    secret = mqtt_login_secret(*LOGIN)
    first, second = seal(PUBLIC, MQTT_LOGIN, secret), seal(PUBLIC, MQTT_LOGIN, secret)
    assert first != second
    for sealed in (first, second):
        opened = read_login(open_sealed(RECEIVER, MQTT_LOGIN, sealed))
        assert tuple(opened.values()) == LOGIN


def test_a_login_in_any_language():
    secret = mqtt_login_secret("", 8883, "brücke", "pässwörd")
    assert read_login(secret) == {
        "host": "",
        "port": 8883,
        "username": "brücke",
        "password": "pässwörd",
    }


@pytest.mark.parametrize("key", ["", "not base64!", PUBLIC[:-4], base64.b64encode(b"x").decode()])
def test_only_for_a_key_of_the_right_kind(key):
    with pytest.raises(ValueError, match="not a key"):
        seal(key, MQTT_LOGIN, b"secret")
