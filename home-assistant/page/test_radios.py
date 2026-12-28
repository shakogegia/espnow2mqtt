"""The radios of a device in the newest Home Assistant, which the oldest one can't do all of."""

import json
import re
from types import SimpleNamespace

from paho.mqtt.client import CallbackAPIVersion, Client
import pytest

from conftest import ROOT, wait_until

MAC = "a10203040504"  # the desk panel of tools/simulate_bridge.py
BASE = f"espnow2mqtt/{MAC}"
SENDER = "radio_frequency.desk_panel_radio"
EAR = "radio_frequency.desk_panel_remotes"
RADIOS = {
    "radio": {
        "platform": "radio_frequency",
        "name": "Radio",
        "unique_id": f"espnow2mqtt_{MAC}_radio",
        "command_topic": f"{BASE}/set/radio",
        "schema": "transmitter",
        "min_frequency": 433_920_000,
        "max_frequency": 433_920_000,
    },
    "remotes": {
        "platform": "radio_frequency",
        "name": "Remotes",
        "unique_id": f"espnow2mqtt_{MAC}_remotes",
        "state_topic": f"{BASE}/event/remotes",
        "schema": "receiver",
    },
}


@pytest.fixture
def mqtt(broker, home):
    """A client that gives the desk panel its radios, and lists the commands for them."""
    client = Client(CallbackAPIVersion.VERSION2)
    client.sent = []
    client.on_message = lambda _client, _data, message: client.sent.append(message.payload.decode())
    client.connect("127.0.0.1", broker)
    client.subscribe(f"{BASE}/set/radio")
    client.loop_start()
    client.publish(f"{BASE}/radio", json.dumps(RADIOS), qos=1, retain=True)
    wait_until(lambda: home.state(SENDER) and home.state(EAR), "The radios")
    yield client
    client.publish(f"{BASE}/radio", "", qos=1, retain=True)
    wait_until(lambda: not home.state(SENDER) and not home.state(EAR), "The end of the radios")
    client.loop_stop()


def test_an_integration_of_home_assistant_sends_with_a_radio(home, mqtt):
    flows = "/api/config/config_entries/flow"
    step = home.post(flows, json={"handler": "novy_cooker_hood"})
    # It turns the light of the hood on and off to try it
    answers = {"transmitter": SENDER, "code": "1"}
    step = home.post(f"{flows}/{step['flow_id']}", json=answers)
    assert step["step_id"] == "test_light", step
    wait_until(lambda: len(mqtt.sent) == 2, "Two signals")
    assert re.fullmatch(r"OOK,433920000,[0-9]+,[0-9]+(,-?[0-9]+)+", mqtt.sent[0])
    home.session.delete(f"{home.url}{flows}/{step['flow_id']}", timeout=60)


def test_a_receiver_says_when_it_heard_something(home, mqtt):
    assert home.state(EAR) == "unknown"
    signal = {"modulation": "OOK", "timings": [350, -1050] * 12 + [350, -10850]}

    def heard() -> bool:
        # Again each time, because the entity is there before Home Assistant listens for it
        mqtt.publish(f"{BASE}/event/remotes", json.dumps(signal), qos=1)
        return home.state(EAR) != "unknown"

    wait_until(heard, "The signal")


@pytest.mark.parametrize(
    ("heard", "ends", "signals"),
    [
        ({"modulation": "OOK", "timings": [350, -1050]}, {}, [([350, -1050], None)]),
        (
            {"modulation": "OOK", "timings": [350, -1050]},
            {"min_frequency": 433_920_000, "max_frequency": 433_920_000},
            [([350, -1050], 433_920_000)],
        ),
        (
            {"modulation": "OOK", "frequency": 868_300_000, "timings": [350]},
            {"min_frequency": 300_000_000, "max_frequency": 928_000_000},
            [([350], 868_300_000)],
        ),
        ({"modulation": "FSK", "timings": [350, -1050]}, {}, []),
        ({"modulation": "OOK", "timings": [350, "x"]}, {}, []),
        ({"modulation": "OOK"}, {}, []),
    ],
)
def test_what_a_receiver_gives_to_the_integrations(monkeypatch, heard, ends, signals):
    monkeypatch.syspath_prepend(ROOT)
    from custom_components.espnow2mqtt import radio_frequency  # noqa: PLC0415
    from custom_components.espnow2mqtt.radios import Radio  # noqa: PLC0415

    registry = SimpleNamespace(async_get=lambda _: None)
    monkeypatch.setattr(radio_frequency.dr, "async_get", lambda _: registry)
    ear = radio_frequency.KINDS["receiver"](
        None,
        SimpleNamespace(is_available=lambda _: True),
        Radio(MAC, "", RADIOS["remotes"] | ends),
    )
    ear.async_write_ha_state = lambda: None
    got = []
    ear.async_subscribe_received_signal(got.append)
    ear._on_signal(SimpleNamespace(payload=json.dumps(heard), retain=True))
    assert not got
    ear._on_signal(SimpleNamespace(payload=json.dumps(heard), retain=False))
    assert [(signal.timings, signal.frequency) for signal in got] == signals
