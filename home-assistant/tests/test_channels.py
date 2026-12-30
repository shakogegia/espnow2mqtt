"""Which channel the integration suggests for a bridge on a USB cable."""

from custom_components.espnow2mqtt.channels import (
    Experience,
    Load,
    MoreChannels,
    Suggestion,
    experience,
    more_channels,
    parse_loads,
    suggest,
)
from custom_components.espnow2mqtt.model import Contact

LOADS = [Load(1, 9, 400), Load(6, 2, 100), Load(11, 4, 200)]


def best(current, devices=Experience.UNKNOWN, loads=LOADS, *, has_devices=True, failed=()):
    found = suggest(current, loads, devices, has_devices=has_devices, failed=failed)
    return found and (found.channel, found.reason)


def test_it_reads_what_the_bridge_says():
    assert parse_loads(bytes([1, 9, 0x90, 1, 6, 2, 100, 0])) == LOADS[:2]
    assert parse_loads(bytes([1, 9, 0x90, 1, 6])) == LOADS[:1]
    assert parse_loads(b"") == []


def test_who_can_choose_12_and_13():
    assert more_channels("DE", 13) is MoreChannels.ALLOWED
    for country in ("US", "CA", "PR"):
        assert more_channels(country, 13) is MoreChannels.COUNTRY
    assert more_channels(None, 13) is MoreChannels.NO_COUNTRY
    # Before 0.49.0, a bridge doesn't say which one is its highest
    assert more_channels("DE", None) is MoreChannels.OLD_BRIDGE
    assert more_channels("US", None) is MoreChannels.COUNTRY


def test_the_quietest_channel():
    assert best(1) == (6, "quietest")
    assert best(6) == (6, "quietest")
    assert best(6, failed=[11]) == (6, "quietest")
    assert best(1, failed=[6]) == (11, "quietest")
    assert best(3, loads=[*LOADS, Load(3, 5, 300)]) == (6, "quietest")


def test_a_small_difference_is_not_worth_a_change():
    loads = [Load(1, 3, 120), Load(6, 2, 100), Load(11, 4, 200)]
    assert best(1, loads=loads) == (1, "similar")
    assert best(1, loads=loads, has_devices=False) == (6, "quietest")
    same = [Load(c, 0, 0) for c in (1, 6, 11)]
    assert best(11, loads=same, has_devices=False) == (11, "quietest")


def test_what_the_devices_experience_counts_more():
    assert best(1, Experience.WORKS) == (1, "works")
    assert best(6, Experience.LOSSY) == (11, "lossy")
    assert best(6, Experience.SILENT) == (11, "silent")
    assert best(6, Experience.SILENT, failed=[6, 11]) == (1, "silent")
    assert best(6, Experience.SILENT, failed=[1, 6, 11]) == (11, "silent")
    assert best(1, Experience.SILENT, loads=[]) is None


def test_the_experience_of_the_devices():
    good = Contact(rssi=-50, loss=2)
    lossy = Contact(rssi=-50, loss=40)
    far = Contact(rssi=-85, loss=40)
    behind_a_relay = Contact(rssi=-50, loss=40, route="Plug", relay="020000000009")
    awake, silent = Contact(awake=True), Contact(rssi=-50, loss=0, awake=True, quiet=True)
    asleep = Contact(rssi=-50, loss=0, quiet=True)
    for contacts, expected in (
        ([], Experience.UNKNOWN),
        ([Contact()], Experience.UNKNOWN),
        ([good], Experience.WORKS),
        ([good, far, behind_a_relay], Experience.WORKS),
        ([good, lossy], Experience.WORKS),  # it can be the device
        ([good, lossy, lossy], Experience.LOSSY),
        ([lossy, silent], Experience.LOSSY),
        ([far], Experience.UNKNOWN),
        ([behind_a_relay], Experience.UNKNOWN),
        ([silent, silent, asleep], Experience.SILENT),
        ([silent, awake], Experience.UNKNOWN),
        ([silent, good], Experience.WORKS),
        ([asleep], Experience.UNKNOWN),
    ):
        assert experience(contacts) is expected, contacts


def test_a_suggestion_has_a_reason_that_the_page_knows():
    assert suggest(1, LOADS, Experience.LOSSY, has_devices=True) == Suggestion(6, "lossy")
