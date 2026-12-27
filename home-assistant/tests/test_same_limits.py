"""The limits that the integration and the ESP-NOW page each write down, which have to be the same.

The integration decides when a device has a problem, and the page colors the same numbers.
"""

from pathlib import Path
import re

from custom_components.espnow2mqtt import channels, hub

PAGE = Path(hub.__file__).parent / "frontend/espnow2mqtt-panel.js"


def of_the_page(name: str) -> int:
    found = re.search(rf"^const {name} = (\d+);", PAGE.read_text(), re.MULTILINE)
    assert found, f"the page has no {name}"
    return int(found[1])


def test_the_page_has_the_limits_of_the_integration():
    assert of_the_page("LOW_BATTERY") == hub.LOW_BATTERY
    assert of_the_page("HIGH_LOSS") == hub.HIGH_LOSS


def test_a_good_signal_is_the_same_for_a_channel_and_on_the_page():
    good = re.search(r'if \(rssi >= (-\d+)\) return \{ bars: 3, word: "Good"', PAGE.read_text())
    assert good, "the page says in another way what a good signal is"
    assert int(good[1]) == channels.GOOD_SIGNAL
