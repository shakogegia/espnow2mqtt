"""Sets up a new bridge with a stand-in for ESPHome's integration."""

from dataclasses import replace
from ipaddress import ip_address
import json
from pathlib import Path

from homeassistant.config_entries import SOURCE_IGNORE, SOURCE_ZEROCONF, ConfigFlow
from homeassistant.core import callback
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

from custom_components.espnow2mqtt import config_flow, esphome_bridge, handover
from custom_components.espnow2mqtt.const import DOMAIN
from esphome_standin import ACTIONS, Bridge

MAC = "b1:02:03:04:05:06"
FOUND = ZeroconfServiceInfo(
    ip_address=ip_address("192.0.2.5"),
    ip_addresses=[ip_address("192.0.2.5")],
    hostname="espnow2mqtt-040506.local.",
    name="espnow2mqtt-040506._esphomelib._tcp.local.",
    port=6053,
    properties={
        "mac": "b10203040506",
        "friendly_name": "ESP-NOW Bridge",
        "project_name": "shakogegia.espnow2mqtt",
        "api_encryption_supported": "Noise_NNpsk0_25519_ChaChaPoly_SHA256",
    },
    type="_esphomelib._tcp.local.",
)
# What somebody types for the broker. The bridge gets no host for core-mosquitto, which no other
# computer knows.
LOGIN = {"host": "core-mosquitto", "port": 1883, "username": "ha", "password": "s3cret"}
SENT = {**LOGIN, "host": ""}


@pytest.fixture(autouse=True)
def fast(monkeypatch, enable_custom_integrations):
    monkeypatch.setattr(handover, "POLL", 0)
    monkeypatch.setattr(handover, "SETTLE", 0)
    monkeypatch.setattr(handover, "CONNECT_TIMEOUT", 0.2)
    monkeypatch.setattr(esphome_bridge, "RETRY_AFTER", (0.01,))
    monkeypatch.setattr(config_flow, "KNOWN_TIMEOUT", 0.05)


@pytest.fixture
def esphome(hass):
    """ESPHome's integration, which adds the bridge that the network shows and reaches it."""
    bridge = Bridge(hass)
    bridge.asks_for_key = False

    async def async_setup_entry(hass, entry):
        bridge.entry = entry
        if bridge.connected:
            bridge.connect()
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
            if bridge.asks_for_key or self.wants_key:
                return self.async_show_form(step_id="key")
            return self.async_create_entry(title="Bridge", data={})

        async def async_step_key(self, user_input=None):
            raise AssertionError("nobody has this key")

        async def async_step_reauth(self, data):
            return await self.async_step_reauth_confirm()

        async def async_step_reauth_confirm(self, user_input=None):
            return self.async_show_form(step_id="reauth_confirm")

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
        yield bridge


@pytest.fixture
async def broker(hass, mqtt_mock):
    """Home Assistant's MQTT integration, with a login that is nobody's business here."""
    (entry,) = hass.config_entries.async_entries("mqtt")
    secret = {"broker": "elsewhere", "username": "home-assistant", "password": "its own"}
    hass.config_entries.async_update_entry(entry, data={**entry.data, **secret})
    await hass.async_block_till_done()  # MQTT reloads
    return entry


async def find(hass, found=FOUND):
    return await hass.config_entries.flow.async_init(
        DOMAIN, context={"source": SOURCE_ZEROCONF}, data=found
    )


async def submit(hass, flow, login=LOGIN):
    """Fill in the login if it asks for one, press the button, and wait for the end of the progress."""
    values = login if flow["step_id"] == "login" else {}
    result = await hass.config_entries.flow.async_configure(flow["flow_id"], values)
    if result["type"] is FlowResultType.SHOW_PROGRESS:
        await hass.async_block_till_done(wait_background_tasks=True)
        result = await hass.config_entries.flow.async_configure(flow["flow_id"])
    return result


def suggested(form):
    return {
        str(key): (key.description or {}).get("suggested_value")
        for key in form["data_schema"].schema
    }


async def test_the_first_bridge_asks_for_its_login(hass, broker, esphome):
    flow = await find(hass)
    assert flow["step_id"] == "login"
    assert suggested(flow) == {"host": None, "port": None, "username": None, "password": None}
    result = await submit(hass, flow)
    assert result["type"] is FlowResultType.CREATE_ENTRY
    assert esphome.logins == [("connect_mqtt", SENT)]
    assert len(hass.config_entries.async_entries("esphome")) == 1
    # It is there for the next bridge, as somebody typed it
    assert result["data"] == {"mqtt": LOGIN}


async def test_the_login_is_a_password_field(hass, broker, esphome):
    flow = await find(hass)
    fields = {str(key): field for key, field in flow["data_schema"].schema.items()}
    assert fields["password"].config["type"] == "password"
    # Without a login, for a broker that asks for none
    result = await submit(hass, flow, {"port": 1884})
    assert result["type"] is FlowResultType.CREATE_ENTRY
    assert esphome.logins == [
        ("connect_mqtt", {"host": "", "port": 1884, "username": "", "password": ""})
    ]


async def test_only_the_bridge_can_read_the_login(hass, broker, esphome):
    """Home Assistant shows the values of an action to every integration and automation."""
    heard = []
    hass.bus.async_listen("call_service", callback(lambda event: heard.append(event.data)))
    assert (await submit(hass, await find(hass)))["type"] is FlowResultType.CREATE_ENTRY
    await hass.async_block_till_done(wait_background_tasks=True)
    heard = [call for call in heard if call["domain"] == "esphome"]
    assert [call["service"].removeprefix("espnow2mqtt_040506_") for call in heard] == [
        "seal_key",
        "connect_mqtt_sealed",
        # The page is new, and with it the key for the backup
        "seal_key",
        "set_backup_key_sealed",
    ]
    assert [list(call["service_data"]) for call in heard] == [[], ["sealed"], [], ["sealed"]]
    (page,) = hass.config_entries.async_entries(DOMAIN)
    for secret in ("s3cret", page.data["backup_key"]):
        assert secret not in json.dumps(heard)
    assert esphome.calls == [
        ("connect_mqtt", SENT),
        ("set_backup_key", {"key": page.data["backup_key"]}),
    ]


async def test_a_bridge_that_takes_the_login_only_as_it_is(hass, broker, esphome):
    """A firmware before version 0.48.0. The login doesn't go where everything can read it."""
    esphome.actions = ("connect_mqtt", "set_backup_key")
    flow = await submit(hass, await find(hass))
    assert flow["errors"] == {"base": "bridge_too_old"}
    assert esphome.seen == []
    # After its update
    esphome.set_actions(*ACTIONS)
    assert (await submit(hass, flow))["type"] is FlowResultType.CREATE_ENTRY


async def test_nothing_comes_from_the_mqtt_integration(hass, broker, esphome):
    assert (await submit(hass, await find(hass)))["type"] is FlowResultType.CREATE_ENTRY
    assert "its own" not in json.dumps(esphome.logins)
    assert "elsewhere" not in json.dumps(esphome.logins)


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
    """Only its owner changes what ESPHome's integration has."""
    MockConfigEntry(domain="esphome", unique_id=MAC, source=SOURCE_IGNORE).add_to_hass(hass)
    flow = await submit(hass, await find(hass))
    assert flow["errors"] == {"base": "esphome_ignores"}
    (entry,) = hass.config_entries.async_entries("esphome")
    assert entry.source == SOURCE_IGNORE
    assert esphome.seen == []
    # After somebody stopped that there
    await hass.config_entries.async_remove(entry.entry_id)
    assert (await submit(hass, flow))["type"] is FlowResultType.CREATE_ENTRY


async def test_a_bridge_that_lost_its_key_in_a_new_installation(hass, broker, esphome):
    """ESPHome's integration has the old key, and asks its owner what to do."""
    data = {"host": "192.0.2.4", "port": 6053, "noise_psk": "old key"}
    esphome.connected = False
    entry = esphome.add_entry(data=data)
    assert await hass.config_entries.async_setup(entry.entry_id)
    entry.async_start_reauth(hass)
    await hass.async_block_till_done()
    flow = await submit(hass, await find(hass))
    assert flow["errors"] == {"base": "esphome_asks"}
    assert entry.data == data
    assert len(hass.config_entries.flow.async_progress_by_handler("esphome")) == 1
    # After somebody answered there
    for asked in hass.config_entries.flow.async_progress_by_handler("esphome"):
        hass.config_entries.flow.async_abort(asked["flow_id"])
    esphome.connect()
    assert (await submit(hass, flow))["type"] is FlowResultType.CREATE_ENTRY
    assert entry.data == data


async def test_a_bridge_that_esphome_has_and_can_not_reach(hass, broker, esphome):
    esphome.connected = False
    entry = esphome.add_entry(data={"noise_psk": "old key"})
    assert await hass.config_entries.async_setup(entry.entry_id)
    flow = await submit(hass, await find(hass))
    assert flow["errors"] == {"base": "no_connection"}
    assert entry.data == {"noise_psk": "old key"}
    # What ESPHome's integration remembers of its actions doesn't make it reachable
    esphome.set_actions(*ACTIONS)
    flow = await submit(hass, flow)
    assert flow["errors"] == {"base": "no_connection"}
    assert esphome.logins == []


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
    names["core-mosquitto"] = "192.0.2.9"  # what somebody typed, as Home Assistant finds it
    esphome.answers = [NOT_HERE, (True, "")]
    assert (await submit(hass, await find(hass)))["type"] is FlowResultType.CREATE_ENTRY
    assert [data["host"] for _, data in esphome.logins] == ["", "192.0.2.9"]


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
    assert len(esphome.logins) == len(answers)


async def test_without_mqtt(hass, esphome):
    flow = await submit(hass, await find(hass))
    assert flow["errors"] == {"base": "mqtt_missing"}


async def test_a_bridge_with_a_key_of_its_own(hass, broker, esphome):
    esphome.asks_for_key = True
    flow = await submit(hass, await find(hass))
    assert flow["errors"] == {"base": "esphome_failed"}
    flow = await submit(hass, flow)
    assert flow["errors"] == {"base": "esphome_failed"}


async def test_a_bridge_with_its_own_login_only_gets_the_page(hass, broker, esphome):
    esphome.actions = ("something_else",)
    assert (await submit(hass, await find(hass)))["type"] is FlowResultType.CREATE_ENTRY
    assert esphome.seen == []


async def test_a_second_bridge_joins_the_page_that_exists(hass, broker, esphome):
    entry = MockConfigEntry(domain=DOMAIN, unique_id=DOMAIN, data={"mqtt": LOGIN})
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    flow = await find(hass)
    assert flow["step_id"] == "bridge"  # one click, with the login of the first bridge
    done = await submit(hass, flow)
    assert (done["type"], done["reason"]) == (FlowResultType.ABORT, "bridge_connected")
    assert esphome.logins == [("connect_mqtt", SENT)]

    # Now it is on MQTT, so nobody has to set it up again
    async_fire_mqtt_message(hass, "espnow2mqtt/bridge/availability", "online")
    async_fire_mqtt_message(
        hass,
        "homeassistant/device/espnow2mqtt_bridge_b10203040506/config",
        '{"components": {"a": {"availability_topic": "espnow2mqtt/bridge/availability"}}}',
    )
    await hass.async_block_till_done()
    assert (await find(hass))["reason"] == "already_configured"


async def test_a_page_from_before_it_kept_a_login(hass, broker, esphome):
    """An earlier version took the login from the MQTT integration, and kept none."""
    entry = MockConfigEntry(domain=DOMAIN, unique_id=DOMAIN)
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    flow = await find(hass)
    assert flow["step_id"] == "login"
    done = await submit(hass, flow)
    assert (done["type"], done["reason"]) == (FlowResultType.ABORT, "bridge_connected")
    assert entry.data["mqtt"] == LOGIN
    assert esphome.logins == [("connect_mqtt", SENT)]


async def test_a_login_that_no_longer_works(hass, broker, esphome):
    entry = MockConfigEntry(domain=DOMAIN, unique_id=DOMAIN, data={"mqtt": LOGIN})
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    esphome.answers = [(False, "Wrong password"), (False, "Wrong password"), (True, "")]
    flow = await submit(hass, await find(hass))
    assert (flow["step_id"], flow["errors"]) == ("login", {"base": "refused"})
    assert suggested(flow) == {**LOGIN, "password": None}
    # An empty password is the one from before, for the same user on the same broker
    flow = await submit(hass, flow, {**LOGIN, "password": ""})
    assert flow["errors"] == {"base": "refused"}
    assert esphome.logins[-1] == ("connect_mqtt", SENT)
    assert entry.data["mqtt"] == LOGIN
    new = {**LOGIN, "username": "bridges", "password": "new"}
    assert (await submit(hass, flow, new))["reason"] == "bridge_connected"
    assert esphome.logins[-1] == ("connect_mqtt", {**new, "host": ""})
    assert entry.data["mqtt"] == new


async def test_the_login_for_the_next_bridge_can_change(hass, broker):
    entry = MockConfigEntry(domain=DOMAIN, unique_id=DOMAIN, data={"mqtt": LOGIN})
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    form = await entry.start_reconfigure_flow(hass)
    assert suggested(form) == {**LOGIN, "password": None}
    new = {"host": "192.0.2.7", "port": 1884, "username": "ha", "password": "other"}
    done = await hass.config_entries.flow.async_configure(form["flow_id"], new)
    assert (done["type"], done["reason"]) == (FlowResultType.ABORT, "reconfigure_successful")
    assert entry.data == {"mqtt": new}
    # Another broker doesn't get the old password
    form = await entry.start_reconfigure_flow(hass)
    moved = {"host": "192.0.2.8", "port": 1884, "username": "ha"}
    await hass.config_entries.flow.async_configure(form["flow_id"], moved)
    assert entry.data == {"mqtt": {**moved, "password": ""}}


@pytest.mark.parametrize(
    ("host", "sent"),
    [
        ("", ""),
        ("core-mosquitto", ""),
        ("localhost", ""),
        ("127.0.0.1", ""),
        ("::1", ""),
        ("192.0.2.7", "192.0.2.7"),
        ("mqtt.example.com", "mqtt.example.com"),
    ],
)
def test_the_host_that_the_bridge_gets(host, sent):
    assert handover.login_for_bridge({**LOGIN, "host": host})["host"] == sent
