#include "bridge_rig.h"
#include "espnow2mqtt/state_cache.h"

using namespace e2m;
using namespace rig;

namespace {

Description lamp() {
  Description d;
  d.name = "Lamp";
  d.entities = {make_entity(1, EntityKind::Switch, "relay", "Relay"),
                make_entity(2, EntityKind::Number, "level", "Level"),
                make_entity(3, EntityKind::Button, "restart", "Restart")};
  d.entities[1].range = Range{0, 100, 1};
  return d;
}

struct Lamp {
  Device device = hall_device();
  Bridge bridge = bridge_with({device});

  Lamp() {
    device.set(lamp());
    describe(bridge, device);
    receive(bridge, device.report(Report{}));
  }

  Effects command(const char* key, const char* payload, uint64_t now = kNow) {
    return bridge.on_mqtt_message(command_topic(device.mac, key), payload, now);
  }

  Effects say(const Hello& hello, uint64_t now = kNow) {
    return receive(bridge, device.hello(hello), now);
  }

  // The commands in the answer. Fails the test if it is not a Set.
  Set set_in(const Effects& effects) {
    Result<Answer> answer = opened(device, effects);
    CHECK(answer.ok() && answer->header.type == PacketType::Set);
    if (!answer) return Set{};
    Result<Set> set = decode_set(answer->payload);
    CHECK(set.ok());
    return set ? *set : Set{};
  }

  PacketType type_in(const Effects& effects) {
    Result<Answer> answer = opened(device, effects);
    CHECK(answer.ok());
    return answer ? answer->header.type : PacketType::PairReq;
  }

  std::vector<std::optional<std::string>> values_in(const Effects& effects) {
    Result<Answer> answer = opened(device, effects);
    CHECK(answer.ok() && answer->header.type == PacketType::State);
    if (!answer) return {};
    Result<State> state = decode_state(answer->payload);
    CHECK(state.ok());
    return state ? state->values : std::vector<std::optional<std::string>>{};
  }

  bool is_nudge(const Effects& effects) {
    Result<Answer> answer = opened(device, effects);
    return answer && answer->header.type == PacketType::Ack && answer->ack().nudge &&
           answer->ack().in_reply_to == 0 && answer->header.peer_epoch == device.epoch &&
           effects.send[0].to == kClose.source;
  }
};

const Hello kListening = {true, std::nullopt, {}};

}  // namespace

// Commands

TEST(command_waits_for_the_next_hello_and_goes_out_until_confirmed) {
  Lamp lamp;
  CHECK(lamp.command("relay", "ON").send.empty());

  Result<Answer> report = opened(lamp.device, receive(lamp.bridge, lamp.device.report(Report{})));
  REQUIRE_OK(report);
  CHECK(report->ack().commands_waiting);

  Bytes hello = lamp.device.hello();
  Set first = lamp.set_in(receive(lamp.bridge, hello));
  CHECK(first.items == std::vector<ReportItem>{{1, true}});
  CHECK(!first.ack.commands_waiting);
  Set resent = lamp.set_in(receive(lamp.bridge, hello));
  Set asked_again = lamp.set_in(lamp.say({}));
  for (const Set& set : {resent, asked_again}) {
    CHECK(set.batch == first.batch);
    CHECK(set.items == first.items);
  }

  CHECK_EQ(lamp.type_in(lamp.say({false, first.batch, {}})), PacketType::Ack);
  CHECK_EQ(lamp.type_in(lamp.say({})), PacketType::Ack);
}

TEST(newest_command_wins_but_a_batch_never_changes) {
  Lamp lamp;
  lamp.command("level", "10");
  lamp.command("relay", "ON");
  lamp.command("level", "20");
  Set first = lamp.set_in(lamp.say({}));
  CHECK(first.items == (std::vector<ReportItem>{{1, true}, {2, 20.0f}}));

  lamp.command("level", "30");
  lamp.command("restart", "PRESS");
  Set again = lamp.set_in(lamp.say({}));
  CHECK(again.batch == first.batch);
  CHECK(again.items == first.items);
  CHECK(again.ack.commands_waiting);

  Set second = lamp.set_in(lamp.say({false, first.batch, {}}));
  CHECK(!(second.batch == first.batch));
  CHECK(second.items == (std::vector<ReportItem>{{2, 30.0f}, {3, true}}));

  // A confirm of an older batch does not drop the current one.
  CHECK(lamp.set_in(lamp.say({false, first.batch, {}})).batch == second.batch);
}

TEST(commands_that_do_not_fit_one_frame_follow_in_the_next_batch) {
  Device device = hall_device();
  Bridge bridge = bridge_with({device});
  Description many;
  for (uint8_t i = 0; i < 50; ++i) {
    many.entities.push_back(make_entity(i, EntityKind::Number, "n" + std::to_string(i), ""));
    many.entities.back().range = Range{0, 100, 1};
  }
  device.set(many);
  describe(bridge, device);
  for (uint8_t i = 0; i < 50; ++i) {
    bridge.on_mqtt_message(command_topic(device.mac, "n" + std::to_string(i)), "7", kNow);
  }
  std::vector<uint8_t> applied;
  std::optional<Seq> confirm;
  for (int round = 0; round < 3; ++round) {
    Result<Answer> answer = opened(device, receive(bridge, device.hello({false, confirm, {}})));
    REQUIRE_OK(answer);
    Result<Set> set = decode_set(answer->payload);
    if (answer->header.type != PacketType::Set || !set) break;
    for (const ReportItem& item : set->items) applied.push_back(item.entity_id);
    confirm = set->batch;
  }
  REQUIRE(applied.size() == 50);
  for (uint8_t i = 0; i < 50; ++i) CHECK_EQ(applied[i], i);
}

TEST(bridge_refuses_commands_that_do_not_fit) {
  Lamp lamp;
  CHECK(lamp.command("relay", "on").refused == Error::BadValue);
  CHECK(lamp.command("level", "101").refused == Error::BadValue);
  CHECK(lamp.command("nothing", "ON").refused == Error::UnknownEntity);
  CHECK(lamp.command("e2m_forget", "ON").refused == Error::BadValue);
  CHECK(lamp.bridge.on_mqtt_message("espnow2mqtt/000000000000/set/relay", "ON", kNow).refused ==
        Error::UnknownDevice);
  CHECK_EQ(lamp.type_in(lamp.say({})), PacketType::Ack);
}

TEST(a_changed_description_drops_the_commands_whose_control_changed) {
  Lamp lamp;
  lamp.command("relay", "ON");
  lamp.command("level", "10");
  Set batch = lamp.set_in(lamp.say({}));
  CHECK_EQ(batch.items.size(), 2u);
  lamp.command("restart", "PRESS");

  // Entity id 1 is now another switch. The old command must not reach it.
  Description changed = ::lamp();
  changed.entities[0].key = "valve";
  changed.entities.pop_back();
  lamp.device.set(changed);

  Result<Answer> stale = opened(lamp.device, lamp.say({}));
  REQUIRE_OK(stale);
  CHECK_EQ(stale->header.type, PacketType::Ack);
  CHECK(stale->ack().describe_again);

  describe(lamp.bridge, lamp.device);
  Set kept = lamp.set_in(lamp.say({}));
  CHECK(kept.batch == batch.batch);
  CHECK(kept.items == std::vector<ReportItem>{{2, 10.0f}});
  CHECK_EQ(lamp.type_in(lamp.say({false, kept.batch, {}})), PacketType::Ack);
}

TEST(command_nudges_a_listening_device_until_its_next_hello) {
  Lamp lamp;
  lamp.say(kListening);
  CHECK(lamp.is_nudge(lamp.command("relay", "ON", kNow)));
  CHECK(lamp.bridge.tick(kNow + 999).send.empty());
  CHECK(lamp.is_nudge(lamp.bridge.tick(kNow + 1000)));
  CHECK(lamp.bridge.tick(kNow + 2999).send.empty());
  CHECK(lamp.is_nudge(lamp.bridge.tick(kNow + 3000)));
  CHECK(lamp.bridge.tick(kNow + 3001).send.empty());
  CHECK(lamp.bridge.tick(kNow + 9000).send.empty());

  CHECK(lamp.is_nudge(lamp.command("relay", "OFF", kNow + 9000)));
  Bytes hello = lamp.device.hello(kListening);
  Set set = lamp.set_in(receive(lamp.bridge, hello, kNow + 9010));
  CHECK(lamp.bridge.tick(kNow + 10000).send.empty());

  // A replay of that Hello does not stop the nudges for the next command.
  lamp.say({true, set.batch, {}}, kNow + 11000);
  hello = lamp.device.hello(kListening);
  receive(lamp.bridge, hello, kNow + 11000);
  CHECK(lamp.is_nudge(lamp.command("relay", "ON", kNow + 12000)));
  receive(lamp.bridge, hello, kNow + 12010);
  CHECK(lamp.is_nudge(lamp.bridge.tick(kNow + 13000)));
}

TEST(only_a_device_that_listens_now_is_nudged) {
  Lamp lamp;
  CHECK(lamp.command("relay", "ON").send.empty());
  lamp.say(kListening);
  CHECK_EQ(lamp.command("relay", "ON", kNow + 180000).send.size(), 1u);
  lamp.bridge.tick(kNow + 180001);
  CHECK(lamp.command("relay", "ON", kNow + 180001).send.empty());
  lamp.say({}, kNow + 200000);
  CHECK(lamp.command("relay", "ON", kNow + 200000).send.empty());
}

TEST(bridge_that_has_just_started_asks_who_listens) {
  Lamp lamp;
  auto asks = [&](const Effects& effects) {
    Result<Answer> answer = opened(lamp.device, effects);
    return answer.ok() && answer->ack().commands_waiting;
  };
  CHECK(asks(receive(lamp.bridge, lamp.device.report(Report{}))));
  CHECK(!asks(lamp.say(kListening)));
  CHECK(!asks(receive(lamp.bridge, lamp.device.report(Report{}))));
}

// Expiry

TEST(an_old_command_is_dropped_instead_of_delivered) {
  constexpr uint64_t kHour = 60 * 60 * 1000;
  Lamp lamp;
  lamp.command("restart", "PRESS");
  CHECK_EQ(lamp.type_in(lamp.say({}, kNow + kHour)), PacketType::Ack);

  // Also when it is in a batch. The rest of that batch keeps its id, because
  // the device may have applied it already.
  lamp.command("restart", "PRESS", kNow + kHour);
  lamp.command("relay", "ON", kNow + kHour + 1000);
  const Set batch = lamp.set_in(lamp.say({}, kNow + 2 * kHour - 1));
  CHECK_EQ(batch.items.size(), 2u);
  const Set rest = lamp.set_in(lamp.say({}, kNow + 2 * kHour));
  CHECK(rest.batch == batch.batch);
  CHECK(rest.items == std::vector<ReportItem>{{1, true}});
  Result<Answer> report = opened(
      lamp.device, receive(lamp.bridge, lamp.device.report(Report{}), kNow + 2 * kHour + 1000));
  REQUIRE_OK(report);
  CHECK(!report->ack().commands_waiting);
}

TEST(a_command_expires_with_the_values_of_its_device_but_a_setting_never) {
  Lamp lamp;
  Description d = ::lamp();
  d.expire_after_s = 60;
  d.entities[1].entity_category = "config";
  d.entities[2].entity_category = "config";  // still a button
  lamp.device.set(d);
  describe(lamp.bridge, lamp.device);
  for (uint64_t wait : {59999, 60000}) {
    lamp.command("relay", "ON");
    lamp.command("level", "10");
    lamp.command("restart", "PRESS");
    const Set set = lamp.set_in(lamp.say({}, kNow + wait));
    CHECK_EQ(set.items.size(), wait < 60000 ? 3u : 1u);
    CHECK(set.items[wait < 60000 ? 1 : 0] == (ReportItem{2, 10.0f}));
    lamp.say({false, set.batch, {}}, kNow + wait);
  }
}

// Settings and a restart of the bridge

namespace {

struct SettingsLamp : Lamp {
  SettingsLamp() {
    Description d = ::lamp();
    d.entities[1].entity_category = "config";
    device.set(d);
    describe(bridge, device);
  }

  // What the flash has after these effects.
  void keep(const Effects& effects) {
    for (const SettingsRecord& record : effects.settings) {
      CHECK(record.mac == device.mac);
      flash = record.settings;
    }
  }

  void restart(const Bytes& description) {
    device.peer_epoch++;
    bridge = Bridge(kBridge, device.peer_epoch, 0);
    bridge.restore({device.mac, {device.key, description}}, flash);
    connect(bridge);
  }

  Bytes flash;
};

}  // namespace

TEST(a_setting_outlives_a_restart_and_other_commands_do_not) {
  SettingsLamp lamp;
  CHECK(lamp.command("relay", "ON").settings.empty());
  lamp.keep(lamp.command("level", "10"));
  // The second one must win, although the first is in a batch
  CHECK_EQ(lamp.set_in(lamp.say({})).items.size(), 2u);
  lamp.keep(lamp.command("level", "20"));
  CHECK(!lamp.flash.empty());

  lamp.restart(lamp.device.description);
  const Set set = lamp.set_in(lamp.say({}));
  CHECK(set.items == std::vector<ReportItem>{{2, 20.0f}});
  CHECK(!set.ack.commands_waiting);
  lamp.keep(lamp.say({false, set.batch, {}}));
  CHECK(lamp.flash.empty());
  lamp.restart(lamp.device.description);
  CHECK_EQ(lamp.type_in(lamp.say({})), PacketType::Ack);
}

TEST(a_setting_is_written_only_when_it_changes) {
  SettingsLamp lamp;
  CHECK_EQ(lamp.command("level", "10").settings.size(), 1u);
  CHECK(lamp.command("level", "10").settings.empty());
  CHECK(lamp.command("relay", "ON").settings.empty());
  const Effects sent = lamp.say({});
  CHECK(sent.settings.empty());
  const Effects confirmed = lamp.say({false, lamp.set_in(sent).batch, {}});
  CHECK_EQ(confirmed.settings.size(), 1u);
  CHECK(lamp.say({}).settings.empty());
}

TEST(a_saved_setting_never_reaches_another_control) {
  SettingsLamp lamp;
  lamp.keep(lamp.command("level", "10"));
  const Bytes saved = lamp.flash;

  // The power failed before the new description was in flash with its settings
  Description changed = ::lamp();
  changed.entities[1].key = "speed";
  changed.entities[1].entity_category = "config";
  lamp.device.set(changed);
  lamp.restart(lamp.device.description);
  const Effects first = lamp.say({});
  CHECK_EQ(lamp.type_in(first), PacketType::Ack);
  lamp.keep(first);
  CHECK(lamp.flash.empty());

  for (size_t size = 0; size < saved.size(); ++size) {
    lamp.flash = Bytes(saved.begin(), saved.begin() + size);
    lamp.device.set(::lamp());
    lamp.restart(lamp.device.description);
    CHECK_EQ(lamp.type_in(lamp.say({})), PacketType::Ack);
  }
}

TEST(a_new_description_keeps_the_saved_settings_of_the_same_controls) {
  SettingsLamp lamp;
  lamp.keep(lamp.command("level", "10"));
  Description renamed = ::lamp();
  renamed.name = "Desk lamp";
  renamed.entities[1].entity_category = "config";
  lamp.device.set(renamed);
  lamp.keep(describe(lamp.bridge, lamp.device));
  lamp.restart(lamp.device.description);
  CHECK(lamp.set_in(lamp.say({})).items == std::vector<ReportItem>{{2, 10.0f}});
}

// Home Assistant states

TEST(state_is_unknown_until_home_assistant_publishes_it) {
  Lamp lamp;
  const Hello ask = {false, std::nullopt, {"light.desk", "light.desk#brightness"}};
  Effects first = lamp.say(ask);
  CHECK(first.subscribe == (std::vector<std::string>{"statestream/light/desk/state",
                                                     "statestream/light/desk/brightness"}));
  CHECK(lamp.values_in(first) ==
        (std::vector<std::optional<std::string>>{std::nullopt, std::nullopt}));

  lamp.bridge.on_mqtt_message("statestream/light/desk/state", "on", kNow);
  lamp.bridge.on_mqtt_message("statestream/light/desk/brightness", "128", kNow);
  Effects second = lamp.say(ask);
  CHECK(second.subscribe.empty());
  CHECK(lamp.values_in(second) == (std::vector<std::optional<std::string>>{"on", "128"}));

  Effects reconnected = start(lamp.bridge, kNow);
  const auto& topics = reconnected.subscribe;
  for (const std::string& topic : first.subscribe) {
    CHECK_EQ(std::count(topics.begin(), topics.end(), topic), 1);
  }
}

TEST(the_bridge_tells_the_time_by_itself) {
  Lamp lamp;
  const std::string topic = "espnow2mqtt/bridge/set/time";
  const Hello ask = {true, std::nullopt, {"light.desk", "bridge.time", "sun.sun"}};
  using Values = std::vector<std::optional<std::string>>;
  Effects first = lamp.say(ask);
  CHECK(first.subscribe ==
        (std::vector<std::string>{"statestream/light/desk/state", "statestream/sun/sun/state"}));
  CHECK(lamp.values_in(first) == (Values{std::nullopt, std::nullopt, std::nullopt}));
  // Home Assistant isn't asked for it
  CHECK_EQ(payload_on(first, "espnow2mqtt/246f28a1b2c3/watch"),
           std::string(R"(["light.desk","sun.sun"])"));

  CHECK(!lamp.bridge.on_mqtt_message(topic, "1798183800", kNow - 61500).refused);
  lamp.bridge.on_mqtt_message("statestream/sun/sun/state", "up", kNow);
  CHECK(lamp.values_in(lamp.say(ask)) == (Values{std::nullopt, "1798183861", "up"}));

  for (const char* bad : {"", "soon", "1798183800.5", "5", "-1798183800", "4102444800"}) {
    CHECK(lamp.bridge.on_mqtt_message(topic, bad, kNow).refused == Error::BadValue);
  }
}

TEST(a_device_that_only_wants_the_time_watches_nothing) {
  Lamp lamp;
  CHECK_EQ(payload_on(lamp.say({true, std::nullopt, {"bridge.time"}}),
                      "espnow2mqtt/246f28a1b2c3/watch"),
           std::string("(nothing)"));
}

TEST(commands_go_out_before_states) {
  Lamp lamp;
  lamp.command("relay", "ON");
  const Hello ask = {false, std::nullopt, {"light.desk"}};
  Set set = lamp.set_in(lamp.say(ask));
  CHECK_EQ(lamp.type_in(lamp.say({false, set.batch, {"light.desk"}})), PacketType::State);
}

TEST(a_changed_state_nudges_only_the_devices_that_watch_it) {
  Lamp lamp;
  lamp.say({true, std::nullopt, {"light.desk"}});
  CHECK(lamp.is_nudge(lamp.bridge.on_mqtt_message("statestream/light/desk/state", "on", kNow)));
  lamp.say({true, std::nullopt, {"light.desk"}});
  CHECK(lamp.bridge.on_mqtt_message("statestream/light/desk/state", "on", kNow).send.empty());
  CHECK(lamp.bridge.on_mqtt_message("statestream/light/sofa/state", "on", kNow).send.empty());

  lamp.say({true, std::nullopt, {"light.sofa"}});
  CHECK(lamp.bridge.on_mqtt_message("statestream/light/desk/state", "off", kNow).send.empty());
}

TEST(a_device_gets_only_the_states_that_it_may_read) {
  using Values = std::vector<std::optional<std::string>>;
  Lamp lamp;
  const Hello ask = {true, std::nullopt, {"light.desk", "bridge.time", "sun.sun", "light.sofa"}};
  const auto values = [&] { return lamp.values_in(lamp.say(ask)); };
  const auto allow = [&](const std::string& text) {
    return lamp.bridge.on_mqtt_message(may_read_topic(lamp.device.mac), text, kNow);
  };
  const std::string mark = mark_text(key_mark(lamp.device.key));
  // Home Assistant hears about all of them, whatever the device may read
  CHECK_EQ(payload_on(lamp.say(ask), "espnow2mqtt/246f28a1b2c3/watch"),
           std::string(R"(["light.desk","light.sofa","sun.sun"])"));
  const std::string time = "1798183800";
  lamp.bridge.on_mqtt_message("espnow2mqtt/bridge/set/time", time, kNow);
  lamp.bridge.on_mqtt_message("statestream/light/desk/state", "on", kNow);
  lamp.bridge.on_mqtt_message("statestream/sun/sun/state", "up", kNow);
  lamp.bridge.on_mqtt_message("statestream/light/sofa/state", "off", kNow);

  // Without the integration, or with an older one
  CHECK(values() == (Values{"on", time, "up", "off"}));

  CHECK(allow(mark + " sun.sun").send.empty());
  CHECK(values() == (Values{std::nullopt, time, "up", std::nullopt}));
  CHECK(lamp.bridge.on_mqtt_message("statestream/light/desk/state", "off", kNow).send.empty());
  CHECK(lamp.is_nudge(lamp.bridge.on_mqtt_message("statestream/sun/sun/state", "down", kNow)));
  CHECK(values() == (Values{std::nullopt, time, "down", std::nullopt}));

  // The bridge has the state already, so only this tells the device that it can have it
  CHECK(lamp.is_nudge(allow(mark + " light.desk sun.sun")));
  CHECK(values() == (Values{"off", time, "down", std::nullopt}));

  // Nothing is allowed, or it was for the key of another device under this address
  for (const std::string& none : {mark, std::string(16, '0') + " light.desk", std::string("light.desk")}) {
    allow(none);
    CHECK(values() == (Values{std::nullopt, time, std::nullopt, std::nullopt}));
  }

  // The list stays over a reconnect, because a device can ask before the broker has sent it again
  allow(mark + " sun.sun");
  lamp.bridge.on_mqtt_connected(kNow);
  CHECK(values() == (Values{std::nullopt, time, "down", std::nullopt}));
  allow(mark + " light.sofa");
  lamp.bridge.on_mqtt_message(kClaimTopic, claim_text({lamp.bridge.id().mac}), kNow);
  CHECK(values() == (Values{std::nullopt, time, std::nullopt, "off"}));

  // The bridge starts without the echo of its claim, which may still be behind the lists
  lamp.bridge.on_mqtt_connected(kNow);
  lamp.bridge.tick(kNow + 3000);
  CHECK(values() == (Values{std::nullopt, time, std::nullopt, "off"}));

  // The broker no longer has one, such as without the integration
  CHECK(lamp.is_nudge(start(lamp.bridge, kNow)));
  CHECK(values() == (Values{"off", time, "down", "off"}));
}

TEST(state_cache_reads_attributes_as_json) {
  StateCache cache;
  cache.ask({"a.b#name", "a.b"});
  auto value = [&](const std::string& payload) {
    cache.update("statestream/a/b/name", payload);
    return cache.ask({"a.b#name"}).values.at(0).value_or("(unknown)");
  };
  CHECK_EQ(value(R"("Desk \"1\"\n\u00fc\u10e8 \ud83d\ude00 \ud83d")"),
           std::string("Desk \"1\"\nü\xE1\x83\xA8 \xF0\x9F\x98\x80 \xEF\xBF\xBD"));
  CHECK_EQ(value("[1, 2]"), std::string("[1, 2]"));
  CHECK_EQ(value("null"), std::string("null"));
  CHECK_EQ(value(R"("broken\")"), std::string(R"("broken\")"));
  CHECK_EQ(value(R"("\u12")"), std::string(R"("\u12")"));
  CHECK_EQ(value(""), std::string("(unknown)"));

  // A state is not JSON.
  cache.update("statestream/a/b/state", R"("on")");
  CHECK(cache.ask({"a.b"}).values.at(0) == R"("on")");
}

TEST(state_cache_cuts_long_values_between_characters) {
  StateCache cache;
  cache.ask({"a.b", "a.b#c"});
  cache.update("statestream/a/b/state", std::string(62, 'x') + "ü" + "yz");
  CHECK(cache.ask({"a.b"}).values.at(0) == std::string(62, 'x'));
  cache.update("statestream/a/b/state", std::string(61, 'x') + "ü" + "yz");
  CHECK(cache.ask({"a.b"}).values.at(0) == std::string(61, 'x') + "ü");
  cache.update("statestream/a/b/c", "\"" + std::string(62, 'x') + "\\u00fc" + "\"");
  CHECK(cache.ask({"a.b#c"}).values.at(0) == std::string(62, 'x'));
}

TEST(state_cache_forgets_the_path_that_nobody_asked_for_longest) {
  StateCache cache;
  auto path = [](int i) { return "sensor.s" + std::to_string(i); };
  for (int i = 0; i < 64; ++i) CHECK(cache.ask({path(i)}).unsubscribe.empty());
  cache.ask({path(0)});
  StateCache::Answer answer = cache.ask({path(64)});
  CHECK(answer.subscribe == std::vector<std::string>{"statestream/sensor/s64/state"});
  CHECK(answer.unsubscribe == std::vector<std::string>{"statestream/sensor/s1/state"});
  CHECK_EQ(cache.topics().size(), 64u);
}

// A good place for a device

const std::string kPlaceTopic = "espnow2mqtt/246f28a1b2c3/place";

TEST(the_bridge_asks_a_device_again_and_again_while_somebody_looks_for_a_place) {
  Lamp lamp;
  lamp.say(kListening);
  CHECK_EQ(payload_on(lamp.command(kPlaceKey, "ON"), kPlaceTopic),
           std::string(R"({"diagnostics":null,"asked":0,"answers":0,"per_second":2,"fastest":4,"way":null})"));

  uint64_t now = kNow;
  CHECK(lamp.is_nudge(lamp.bridge.tick(now)));
  CHECK_EQ(payload_on(lamp.say(kListening, now), kPlaceTopic),
           std::string(R"({"diagnostics":{"rssi":-50,"loss":null,"route":"Bridge","awake":true},)"
                       R"("asked":1,"answers":1,"per_second":2,"fastest":4,"way":null})"));
  CHECK(lamp.bridge.tick(now + 499).send.empty());
  now += 500;
  CHECK(lamp.is_nudge(lamp.bridge.tick(now)));
  // It asks only once and waits, because the device may be slow. Then the answer counts as lost.
  CHECK(lamp.bridge.tick(now + 1499).send.empty());
  now += 1500;
  CHECK(lamp.is_nudge(lamp.bridge.tick(now)));
  const auto count = [&] {
    const std::string text = payload_on(lamp.say(kListening, now), kPlaceTopic);
    return text.substr(text.find("\"asked\""));
  };
  CHECK_EQ(count(), std::string(R"("asked":3,"answers":2,"per_second":2,"fastest":4,"way":null})"));
  CHECK_EQ(count(), std::string(R"("asked":3,"answers":2,"per_second":2,"fastest":4,"way":null})"));  // two answers count as one
  CHECK_EQ(payload_on(lamp.command(kPlaceKey, "ON", now), kPlaceTopic),  // it goes on
           std::string(R"({"diagnostics":null,"asked":3,"answers":2,"per_second":2,"fastest":4,"way":null})"));
  for (int i = 0; i < 9; ++i) {
    now += 500;
    CHECK(lamp.is_nudge(lamp.bridge.tick(now)));
    count();
  }
  // The first two are too old
  CHECK_EQ(count(), std::string(R"("asked":10,"answers":10,"per_second":2,"fastest":4,"way":null})"));

  // Somebody wants it once a second
  lamp.command(kPlaceKey, "SLOW", now);
  CHECK(lamp.bridge.tick(now + 999).send.empty());
  now += 1000;
  CHECK(lamp.is_nudge(lamp.bridge.tick(now)));
  CHECK_EQ(count(), std::string(R"("asked":10,"answers":10,"per_second":1,"fastest":4,"way":null})"));

  // Or four times. Then it also waits less for an answer.
  lamp.command(kPlaceKey, "FAST", now);
  CHECK(lamp.bridge.tick(now + 249).send.empty());
  now += 250;
  CHECK(lamp.is_nudge(lamp.bridge.tick(now)));
  CHECK(lamp.bridge.tick(now + 749).send.empty());
  now += 750;
  CHECK(lamp.is_nudge(lamp.bridge.tick(now)));
  CHECK_EQ(count(), std::string(R"("asked":10,"answers":9,"per_second":4,"fastest":4,"way":null})"));

  // Nobody looks any more
  CHECK(lamp.bridge.tick(now + 20000).send.empty());
  CHECK_EQ(payload_on(lamp.say(kListening, now), kPlaceTopic), std::string("(nothing)"));
  CHECK(lamp.command(kPlaceKey, "PRESS").refused == Error::BadValue);
}

// Up to 0.37.0, a device says at most one Hello in a second
TEST(an_older_device_misses_no_answer_while_somebody_looks_for_a_place) {
  Lamp lamp;
  lamp.say(kListening);
  lamp.command(kPlaceKey, "ON");
  uint64_t now = kNow;
  CHECK(lamp.is_nudge(lamp.bridge.tick(now)));
  std::string text;
  for (int i = 0; i < 12; ++i) {
    CHECK(lamp.bridge.tick(now + 999).send.empty());
    now += 1000;
    text = payload_on(lamp.say(kListening, now), kPlaceTopic);
    CHECK(lamp.is_nudge(lamp.bridge.tick(now)));  // the next question goes right after the answer
  }
  CHECK(text.find(R"("asked":10,"answers":10)") != std::string::npos);
}

TEST(a_device_that_sleeps_shows_its_signal_at_each_wake) {
  Lamp lamp;
  lamp.command(kPlaceKey, "ON");
  CHECK(lamp.bridge.tick(kNow).send.empty());
  for (int i = 0; i < 2; ++i) {
    CHECK_EQ(payload_on(receive(lamp.bridge, lamp.device.report(Report{})), kPlaceTopic),
             std::string(R"({"diagnostics":{"rssi":-50,"loss":null,"route":"Bridge"},)"
                         R"("asked":0,"answers":0,"per_second":2,"fastest":4,"way":null})"));
  }
}

// Up to 0.48.0, an ESP8266 doesn't say it, so the first packet that it passes on does
TEST(the_bridge_says_soon_that_an_older_device_is_a_relay) {
  Device lamp = hall_device();
  Device relay = other_device();
  Bridge bridge = bridge_with({lamp, relay});
  connect(bridge);
  for (Device* device : {&lamp, &relay}) {
    describe(bridge, *device);
    receive(bridge, device->hello(kListening));
  }
  const std::string topic = "espnow2mqtt/" + mac_text(relay.mac) + "/diagnostics";
  CHECK_EQ(payload_on(receive(bridge, relay.hello(kListening)), topic), std::string("(nothing)"));
  bridge.receive(lamp.hello(kListening), RadioInfo{relay.mac, -40}, kNow);
  const std::string text = payload_on(receive(bridge, relay.hello(kListening)), topic);
  CHECK(text.find(R"("is_relay":true)") != std::string::npos);
  CHECK_EQ(payload_on(receive(bridge, relay.hello(kListening)), topic), std::string("(nothing)"));
}

TEST(a_relay_says_how_well_it_hears_the_device_that_needs_a_place) {
  Device lamp = hall_device();
  Device relay = other_device();
  Bridge bridge = bridge_with({lamp, relay});
  connect(bridge);
  for (Device* device : {&lamp, &relay}) {
    describe(bridge, *device);
    receive(bridge, device->hello(kListening));
  }
  const RadioInfo through{relay.mac, -40};
  bridge.receive(lamp.hello(kListening), through, kNow);
  bridge.on_mqtt_message(command_topic(lamp.mac, kPlaceKey), "ON", kNow);
  const Effects asked = bridge.tick(kNow);
  CHECK_EQ(asked.send.size(), 2u);
  receive(bridge, relay.hello({true, std::nullopt, {}, {{lamp.mac, -71}}}));
  const std::string text =
      payload_on(bridge.receive(lamp.hello(kListening), through, kNow), kPlaceTopic);
  CHECK(text.find(R"("rssi":-40)") != std::string::npos);
  CHECK(text.find(R"("relay_rssi":-71)") != std::string::npos);
}

// Forget

TEST(forget_deletes_the_device_and_its_entities) {
  Lamp lamp;
  Effects effects = lamp.command("e2m_forget", "PRESS");
  CHECK(effects.erase == std::vector<Mac>{lamp.device.mac});
  // Its retained values go too. A button has none.
  CHECK(topics(effects) ==
        (std::vector<std::string>{owner_topic(lamp.device.mac), may_read_topic(lamp.device.mac),
                                  kHallTopic,
                                  reachable_topic(lamp.device.mac),
                                  "espnow2mqtt/246f28a1b2c3/state/relay",
                                  "espnow2mqtt/246f28a1b2c3/state/level",
                                  "espnow2mqtt/246f28a1b2c3/watch"}));
  for (const Publish& p : effects.publish) CHECK(p.payload.empty() && p.retain && p.ordered);
  CHECK(effects.unsubscribe == (std::vector<std::string>{"espnow2mqtt/246f28a1b2c3/set/+",
                                                         owner_topic(lamp.device.mac),
                                                         may_read_topic(lamp.device.mac)}));
}

TEST(a_forgotten_device_hears_it_and_nobody_else_does) {
  Lamp lamp;
  lamp.command("e2m_forget", "PRESS");
  // Also a device that doesn't know the bridge's epoch yet
  for (uint32_t epoch : {kBridgeEpoch, 0u}) {
    lamp.device.peer_epoch = epoch;
    const Effects told = receive(lamp.bridge, lamp.device.report(Report{{{1, true}}}));
    CHECK(told.refused == Error::UnknownDevice);
    CHECK(told.publish.empty());
    REQUIRE(told.send.size() == 1);
    Result<Packet> packet = open(lamp.device.key, told.send[0].bytes);
    REQUIRE_OK(packet);
    Result<Ack> ack = decode_ack(packet->payload);
    REQUIRE_OK(ack);
    CHECK(ack->forgotten);
    CHECK_EQ(ack->in_reply_to, lamp.device.counter - 1);
    CHECK_EQ(packet->header.peer_epoch, lamp.device.epoch);
  }
  Device stranger = lamp.device;
  stranger.key.bytes[0] ^= 1;
  CHECK(receive(lamp.bridge, stranger.report(Report{})).send.empty());
}

TEST(home_assistant_hears_which_states_a_device_wants) {
  const std::string topic = "espnow2mqtt/246f28a1b2c3/watch";
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);
  auto told = [&](bool listening, std::vector<std::string> paths) {
    return payload_on(receive(bridge, device.hello(Hello{listening, {}, std::move(paths)})), topic);
  };
  CHECK_EQ(told(false, {}), "(nothing)");
  CHECK_EQ(told(false, {"sun.sun", "light.desk#brightness"}), R"(["light.desk#brightness","sun.sun"])");
  // On a battery, a device then asks for what it still lacks
  CHECK_EQ(told(false, {"sun.sun"}), "(nothing)");
  CHECK_EQ(told(false, {"light.hall"}), R"(["light.desk#brightness","light.hall","sun.sun"])");
  device.epoch++;
  CHECK_EQ(told(false, {"light.hall"}), R"(["light.hall"])");
  // One that listens always names all of them, in any order
  CHECK_EQ(told(true, {"sun.sun", "light.hall"}), R"(["light.hall","sun.sun"])");
  CHECK_EQ(told(true, {"light.hall", "sun.sun"}), "(nothing)");
  CHECK_EQ(payload_on(connect(bridge), topic), R"(["light.hall","sun.sun"])");
  CHECK_EQ(told(true, {}), "");
}

TEST(a_door_a_siren_or_a_robot_gets_a_command_at_once_or_not_at_all) {
  Lamp lamp;
  Description d = ::lamp();
  d.entities = {make_entity(1, EntityKind::Lock, "door", "Door"),
                make_entity(2, EntityKind::Cover, "garage", "Garage"),
                make_entity(3, EntityKind::Cover, "blind", "Blind"),
                make_entity(4, EntityKind::Siren, "siren", "Siren"),
                make_entity(5, EntityKind::LawnMower, "mower", "Mower")};
  d.entities[0].entity_category = "config";  // and still not a setting
  d.entities[1].device_class = "garage";
  d.entities[2].device_class = "blind";
  d.entities[4].attributes = {{Attr::Task, {"start"}}};
  lamp.device.set(d);
  describe(lamp.bridge, lamp.device);
  lamp.command("door", "UNLOCK");
  lamp.command("garage", "OPEN");
  lamp.command("blind", "OPEN");
  lamp.command("siren", "ON");
  lamp.command("mower", "START");
  const Set set = lamp.set_in(lamp.say({}, kNow + 59 * 1000));
  CHECK_EQ(set.items.size(), 5u);
  lamp.bridge.tick(kNow + 60 * 1000);
  const Set late = lamp.set_in(lamp.say({}, kNow + 60 * 1000));
  CHECK_EQ(late.items.size(), 1u);
  CHECK_EQ(late.items[0].entity_id, 3);
}

TEST(a_listening_device_gets_a_command_at_once_or_not_at_all) {
  // Whoever keeps it from hearing the command decides when a relay switches
  for (bool listening : {true, false}) {
    Lamp lamp;
    lamp.say({listening, std::nullopt, {}});
    lamp.command("relay", "ON", kNow);
    lamp.command("restart", "PRESS", kNow);
    CHECK_EQ(lamp.type_in(lamp.say({}, kNow + 59999)), PacketType::Set);
    CHECK_EQ(lamp.type_in(lamp.say({}, kNow + 60000)),
             listening ? PacketType::Ack : PacketType::Set);
  }
}

TEST(a_saved_setting_with_attributes_has_all_of_them) {
  SettingsLamp lamp;
  Description d = ::lamp();
  Entity heating = make_entity(1, EntityKind::Climate, "heating", "Heating");
  heating.entity_category = "config";
  heating.range = Range{5, 30, 0.5f};
  heating.attributes = {{Attr::Mode, {"off", "heat"}}, {Attr::TargetTemperature}};
  d.entities = {heating};
  lamp.device.set(d);
  lamp.keep(describe(lamp.bridge, lamp.device));
  lamp.keep(lamp.command("heating", "temperature=20"));
  lamp.keep(lamp.say({}));  // now it is in a batch
  lamp.keep(lamp.command("heating", "mode=heat"));

  lamp.restart(lamp.device.description);
  const Set set = lamp.set_in(lamp.say({}));
  const Attributes both{{Attr::TargetTemperature, 20}, {Attr::Mode, 1}};
  CHECK(set.items == std::vector<ReportItem>{{1, both}});
}
