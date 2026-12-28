"""Sets up a new bridge with a stand-in for ESPHome's integration."""

from dataclasses import dataclass, field, replace
from ipaddress import ip_address
import json
from pathlib import Path
from types import SimpleNamespace

from homeassistant.config_entries import SOURCE_IGNORE, SOURCE_ZEROCONF, ConfigFlow
from homeassistant.data_entry_flow import FlowResultType
from homeassistant.helpers.device_registry import format_mac
from homeassistant.helpers.service_info.zeroconf import ZeroconfServiceInfo
import pytest
from pytest_homeassistant_custom_component.common import (
    MockConfigEntry,
    MockModule,
    async_fire_mqtt_message,
    mock_config_flow,
    mock_integration,
    mock_platform,
)

from custom_components.espnow2mqtt import config_flow, handover
from custom_components.espnow2mqtt.const import DOMAIN

MAC = "b1:02:03:04:05:06"
FOUND = ZeroconfServiceInfo(
    ip_address=ip_address("192.0.2.5"),
    ip_addresses=[ip_address("192.0.2.5")],
    hostname="espnow2mqtt-bridge.local.",
    name="espnow2mqtt-bridge._esphomelib._tcp.local.",
    port=6053,
    properties={
        "mac": "b10203040506",
        "friendly_name": "ESP-NOW Bridge",
        "project_name": "shakogegia.espnow2mqtt",
        "api_encryption_supported": "Noise_NNpsk0_25519_ChaChaPoly_SHA256",
    },
    type="_esphomelib._tcp.local.",
)
LOGIN = {"broker": "core-mosquitto", "port": 1883, "username": "ha", "password": "s3cret"}


@pytest.fixture
def expected_lingering_timers():
    return True  # Home Assistant's MQTT client keeps a periodic timer


@pytest.fixture(autouse=True)
def fast(monkeypatch, enable_custom_integrations):
    monkeypatch.setattr(handover, "POLL", 0)
    monkeypatch.setattr(handover, "CONNECT_TIMEOUT", 0.2)
    monkeypatch.setattr(config_flow, "KNOWN_TIMEOUT", 0.05)


@dataclass
class FakeEsphome:
    """What the test decides about the bridge, and what the bridge got."""

    keyed_from_connect: int = 2  # ESPHome connects without a key first
    actions: tuple = ("connect_mqtt",)
    asks_for_key: bool = False
    answers: list = field(default_factory=lambda: [(True, "")])
    connects: int = 0
    calls: list = field(default_factory=list)

    async def execute_service(self, action, data, *, return_response, timeout):
        self.calls.append((action.name, data))
        success, error = self.answers.pop(0)
        return SimpleNamespace(success=success, error_message=error)


@pytest.fixture
def esphome(hass, monkeypatch):
    fake = FakeEsphome()

    async def async_setup_entry(hass, entry):
        if entry.data.get("noise_psk") == "old key":
            entry.runtime_data = SimpleNamespace(available=False)
            return True
        fake.connects += 1
        keyed = fake.connects >= fake.keyed_from_connect
        hass.config_entries.async_update_entry(entry, data={**entry.data, "noise_psk": "key"})
        entry.runtime_data = SimpleNamespace(
            available=True,
            client=SimpleNamespace(
                noise_psk="key" if keyed else None, execute_service=fake.execute_service
            ),
            services={i: SimpleNamespace(name=n) for i, n in enumerate(fake.actions)},
        )
        return True

    async def async_unload_entry(hass, entry):
        return True

    class Flow(ConfigFlow):
        async def async_step_zeroconf(self, info):
            await self.async_set_unique_id(format_mac(info.properties["mac"]))
            self._abort_if_unique_id_configured()
            self.wants_key = "api_encryption" in info.properties
            return self.async_show_form(step_id="discovery_confirm")

        async def async_step_discovery_confirm(self, user_input=None):
            if fake.asks_for_key or self.wants_key:
                return self.async_show_form(step_id="key")
            return self.async_create_entry(title="Bridge", data={})

        async def async_step_key(self, user_input=None):
            raise AssertionError("nobody has this key")

    mock_integration(
        hass,
        MockModule(
            "esphome",
            async_setup_entry=async_setup_entry,
            async_unload_entry=async_unload_entry,
        ),
    )
    mock_platform(hass, "esphome.config_flow", None)
    with mock_config_flow("esphome", Flow):
        yield fake


@pytest.fixture
async def broker(hass, mqtt_mock):
    (entry,) = hass.config_entries.async_entries("mqtt")
    hass.config_entries.async_update_entry(entry, data={**entry.data, **LOGIN})
    await hass.async_block_till_done()  # MQTT reloads
    return entry


async def find(hass, found=FOUND):
    return await hass.config_entries.flow.async_init(
        DOMAIN, context={"source": SOURCE_ZEROCONF}, data=found
    )


async def submit(hass, flow):
    """Press the button and wait for the end of the progress."""
    result = await hass.config_entries.flow.async_configure(flow["flow_id"], {})
    if result["type"] is FlowResultType.SHOW_PROGRESS:
        await hass.async_block_till_done(wait_background_tasks=True)
        result = await hass.config_entries.flow.async_configure(flow["flow_id"])
    return result


async def test_one_click_connects_the_bridge(hass, broker, esphome):
    flow = await find(hass)
    assert flow["step_id"] == "bridge"
    assert (await submit(hass, flow))["type"] is FlowResultType.CREATE_ENTRY
    # Without a host, because no other computer knows core-mosquitto
    login = {"host": "", "port": 1883, "username": "ha", "password": "s3cret"}
    assert esphome.calls == [("connect_mqtt", login)]
    assert esphome.connects == 2  # never sent over the connection without a key
    assert len(hass.config_entries.async_entries("esphome")) == 1


async def test_a_name_from_the_network_is_no_markdown(hass, broker, esphome):
    entry = MockConfigEntry(domain=DOMAIN, unique_id=DOMAIN)
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    # Anyone in the network can say that they are a bridge
    name = "[Bridge](https://example.com)"
    found = replace(FOUND, properties={**FOUND.properties, "friendly_name": name})
    flow = await hass.config_entries.flow.async_init(
        DOMAIN, context={"source": SOURCE_ZEROCONF}, data=found
    )
    assert flow["description_placeholders"]["name"] == name  # only in the title
    texts = json.loads((Path(config_flow.__file__).parent / "translations/en.json").read_text())
    assert "{name}" not in texts["config"]["step"]["bridge"]["description"]
    progress = await hass.config_entries.flow.async_configure(flow["flow_id"], {})
    plain = r"\[Bridge\]\(https\:\/\/example\.com\)"
    assert progress["description_placeholders"] == {"name": plain}
    done = await submit(hass, progress)
    assert done["reason"] == "bridge_connected"
    assert done["description_placeholders"] == {"name": plain}


async def test_it_takes_over_the_flow_that_esphome_started(hass, broker, esphome):
    await hass.config_entries.flow.async_init(
        "esphome", context={"source": SOURCE_ZEROCONF}, data=FOUND
    )
    assert (await submit(hass, await find(hass)))["type"] is FlowResultType.CREATE_ENTRY
    assert not hass.config_entries.flow.async_progress_by_handler("esphome")


async def test_esphome_found_the_board_before_a_new_installation(hass, broker, esphome):
    before = replace(FOUND, properties={**FOUND.properties, "api_encryption": "Noise"})
    await hass.config_entries.flow.async_init(
        "esphome", context={"source": SOURCE_ZEROCONF}, data=before
    )
    result = await submit(hass, await find(hass))
    assert result["type"] is FlowResultType.CREATE_ENTRY
    assert hass.config_entries.flow.async_progress_by_handler("esphome") == []


async def test_a_bridge_that_was_ignored_in_esphome(hass, broker, esphome):
    MockConfigEntry(domain="esphome", unique_id=MAC, source=SOURCE_IGNORE).add_to_hass(hass)
    assert (await submit(hass, await find(hass)))["type"] is FlowResultType.CREATE_ENTRY
    (entry,) = hass.config_entries.async_entries("esphome")
    assert entry.source == SOURCE_ZEROCONF
    assert len(esphome.calls) == 1


async def test_a_bridge_that_lost_its_key_in_a_new_installation(hass, broker, esphome):
    data = {"host": "192.0.2.4", "port": 6053, "noise_psk": "old key"}
    entry = MockConfigEntry(domain="esphome", unique_id=MAC, data=data)
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    assert (await submit(hass, await find(hass)))["type"] is FlowResultType.CREATE_ENTRY
    assert (entry.data["host"], entry.data["noise_psk"]) == ("192.0.2.5", "key")
    assert len(esphome.calls) == 1


async def test_the_key_stays_if_the_bridge_has_one(hass, broker, esphome):
    entry = MockConfigEntry(domain="esphome", unique_id=MAC, data={"noise_psk": "old key"})
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    properties = {k: v for k, v in FOUND.properties.items() if k != "api_encryption_supported"}
    found = replace(FOUND, properties={**properties, "api_encryption": "Noise"})
    flow = await submit(hass, await find(hass, found))
    assert flow["errors"] == {"base": "no_connection"}
    assert entry.data["noise_psk"] == "old key"


async def test_a_refused_login_can_be_tried_again(hass, broker, esphome):
    esphome.answers = [(False, "Wrong password"), (True, "")]
    flow = await submit(hass, await find(hass))
    assert flow["errors"] == {"base": "refused"}
    assert flow["description_placeholders"]["detail"] == "Wrong password"
    assert (await submit(hass, flow))["type"] is FlowResultType.CREATE_ENTRY


NOT_HERE = (False, "Can't reach an MQTT server at 192.0.2.1, port 1883")


@pytest.fixture
def names(hass, monkeypatch):
    """What the network says about a name."""
    known = {}

    async def getaddrinfo(host, port, **kwargs):
        if host not in known:
            raise OSError("no such name")
        return [(None, None, None, "", (known[host], 0))]

    monkeypatch.setattr(hass.loop, "getaddrinfo", getaddrinfo)
    return known


async def test_a_broker_with_a_short_name_on_another_computer(hass, broker, esphome, names):
    names["core-mosquitto"] = "192.0.2.9"
    esphome.answers = [NOT_HERE, (True, "")]
    assert (await submit(hass, await find(hass)))["type"] is FlowResultType.CREATE_ENTRY
    assert [data["host"] for _, data in esphome.calls] == ["", "192.0.2.9"]


@pytest.mark.parametrize(
    ("address", "answers", "detail"),
    [
        ("192.0.2.9", [NOT_HERE, (False, "Wrong password")], "Wrong password"),
        # The inner address of an add-on says nothing to the user
        ("192.0.2.9", [NOT_HERE, (False, "Can't reach an MQTT server at 192.0.2.9")], NOT_HERE[1]),
        ("127.0.0.1", [NOT_HERE], NOT_HERE[1]),
        (None, [NOT_HERE], NOT_HERE[1]),
        ("192.0.2.9", [(False, "Wrong password")], "Wrong password"),
    ],
)
async def test_what_it_says_when_the_broker_is_nowhere(
    hass, broker, esphome, names, address, answers, detail
):
    if address:
        names["core-mosquitto"] = address
    esphome.answers = list(answers)
    flow = await submit(hass, await find(hass))
    assert flow["description_placeholders"]["detail"] == detail
    assert len(esphome.calls) == len(answers)


async def test_without_mqtt(hass, esphome):
    flow = await submit(hass, await find(hass))
    assert flow["errors"] == {"base": "mqtt_missing"}


@pytest.mark.parametrize(
    "certificate",
    [
        {"certificate": "auto"},
        {"certificate_file": "/ssl/ca.crt"},
        {"client_cert_file": "/ssl/client.crt", "client_key_file": "/ssl/client.key"},
    ],
)
async def test_a_broker_with_certificates(hass, broker, esphome, certificate):
    hass.config_entries.async_update_entry(broker, data={**broker.data, **certificate})
    await hass.async_block_till_done()
    flow = await submit(hass, await find(hass))
    assert flow["errors"] == {"base": "mqtt_unsupported"}
    assert esphome.calls == []
    # The message says where such a bridge comes from
    page, anchor = flow["description_placeholders"]["tls_guide"].rsplit("/", 1)[1].split("#")
    guide = Path(__file__).parents[2] / "docs" / f"{page}.md"
    assert f"{{#{anchor}}}" in guide.read_text()


async def test_a_bridge_that_never_gets_a_key(hass, broker, esphome):
    esphome.keyed_from_connect = 99
    flow = await submit(hass, await find(hass))
    assert flow["errors"] == {"base": "no_connection"}
    assert esphome.calls == []


async def test_a_bridge_with_a_key_of_its_own(hass, broker, esphome):
    esphome.asks_for_key = True
    flow = await submit(hass, await find(hass))
    assert flow["errors"] == {"base": "esphome_failed"}
    flow = await submit(hass, flow)
    assert flow["errors"] == {"base": "esphome_failed"}


async def test_a_bridge_with_its_own_login_only_gets_the_page(hass, broker, esphome):
    esphome.actions = ("something_else",)
    assert (await submit(hass, await find(hass)))["type"] is FlowResultType.CREATE_ENTRY
    assert esphome.calls == []


async def test_a_second_bridge_joins_the_page_that_exists(hass, broker, esphome):
    entry = MockConfigEntry(domain=DOMAIN, unique_id=DOMAIN)
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    done = await submit(hass, await find(hass))
    assert (done["type"], done["reason"]) == (FlowResultType.ABORT, "bridge_connected")
    assert len(esphome.calls) == 1

    # Now it is on MQTT, so nobody has to set it up again
    async_fire_mqtt_message(hass, "espnow2mqtt/bridge/availability", "online")
    async_fire_mqtt_message(
        hass,
        "homeassistant/device/espnow2mqtt_bridge_b10203040506/config",
        '{"components": {"a": {"availability_topic": "espnow2mqtt/bridge/availability"}}}',
    )
    await hass.async_block_till_done()
    assert (await find(hass))["reason"] == "already_configured"


@pytest.mark.parametrize(
    ("host", "sent"),
    [
        ("core-mosquitto", ""),
        ("localhost", ""),
        ("127.0.0.1", ""),
        ("::1", ""),
        ("192.0.2.7", "192.0.2.7"),
        ("mqtt.example.com", "mqtt.example.com"),
    ],
)
async def test_the_host_that_the_bridge_gets(hass, broker, host, sent):
    hass.config_entries.async_update_entry(broker, data={**broker.data, "broker": host})
    await hass.async_block_till_done()
    assert handover.broker_for_bridge(hass)["host"] == sent
