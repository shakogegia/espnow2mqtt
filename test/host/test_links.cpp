#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>

#include "bridge_rig.h"
#include "espnow2mqtt/links.h"

using namespace e2m;
using namespace rig;

namespace {

const std::string kLinksTopic = "espnow2mqtt/bridge/links";
const std::string kSet = "espnow2mqtt/246f28ffffff/set/light";
const std::string kTryTopic = "espnow2mqtt/bridge/set/try_link";
const std::string kResultTopic = "espnow2mqtt/bridge/link_result";

Description lamp_description() {
  Description d;
  d.name = "Lamp";
  d.entities = {make_entity(1, EntityKind::Light, "light", "Light"),
                make_entity(2, EntityKind::Switch, "relay", "Relay"),
                make_entity(3, EntityKind::Cover, "blind", "Blind"),
                make_entity(4, EntityKind::Cover, "garage", "Garage"),
                make_entity(5, EntityKind::Lock, "door", "Door"),
                make_entity(6, EntityKind::Switch, "night_mode", "Night mode"),
                make_entity(7, EntityKind::Valve, "tap", "Tap"),
                make_entity(8, EntityKind::Siren, "chime", "Chime"),
                make_entity(9, EntityKind::Fan, "fan", "Fan"),
                make_entity(10, EntityKind::Light, "spot", "Spot")};
  d.entities[0].attributes = {{Attr::Brightness}, {Attr::Transition}};
  d.entities[2].attributes = {{Attr::Position}, {Attr::Motion}};
  d.entities[8].attributes = {{Attr::Speed}};
  d.entities[8].range = Range{1, 3, 1};
  d.entities[9].attributes = {{Attr::Brightness}, {Attr::ColorTemp}, {Attr::Color}};
  d.entities[9].range = Range{153, 500, 1};
  d.entities[3].device_class = "garage";
  d.entities[5].entity_category = "config";
  return d;
}

const Hello kListening = {true, std::nullopt, {}};

// A button and a lamp that listens. The button's "single" does something to the lamp.
struct House {
  Device button = hall_device();
  Device lamp = other_device();
  Bridge bridge{kBridge, kBridgeEpoch, kBooted};

  explicit House(const char* control = "light", const char* command = kToggle) {
    lamp.set(lamp_description());
    for (const Device* d : {&button, &lamp}) bridge.restore({d->mac, {d->key, d->description}});
    connect(bridge);
    for (const Device* d : {&button, &lamp}) own(bridge, *d);
    link({to(control, command)});
    from_lamp(lamp.hello(kListening));
  }

  ControlLink to(std::string control, std::string command) const {
    return {button.mac, key_mark(button.key), "button", "single", lamp.mac, std::move(control),
            std::move(command)};
  }

  Effects link(const std::vector<ControlLink>& links) {
    return bridge.on_mqtt_message(kLinksTopic, links_text(links), kNow);
  }

  Effects from_lamp(const Bytes& frame, uint64_t now = kNow) {
    return bridge.receive(frame, {lamp.mac, -50}, now);
  }

  Bytes event(uint8_t type = 0) { return button.report(Report{{{2, EnumIndex{type}}}}); }
  Effects press(uint64_t now = kNow) { return receive(bridge, event(), now); }

  // What the lamp gets when it asks. It confirms that in its next Hello.
  std::vector<ReportItem> obey(uint64_t now = kNow) {
    Result<Answer> answer = opened(lamp, from_lamp(lamp.hello({true, applied, {}}), now));
    applied.reset();
    CHECK(answer.ok());
    if (!answer || answer->header.type != PacketType::Set) return {};
    Result<Set> set = decode_set(answer->payload);
    CHECK(set.ok());
    applied = set->batch;
    return set->items;
  }

  Effects light_is(bool on, uint64_t now = kNow) {
    return from_lamp(lamp.report(Report{{{1, Attributes{{Attr::On, on}}}}}), now);
  }

  std::optional<Seq> applied;
};

std::vector<ReportItem> light(bool on) { return {{1, Attributes{{Attr::On, on}}}}; }

bool answers(const Effects& effects, const Device& device) {
  Result<Answer> answer = opened(device, effects);
  return answer.ok() && !answer->ack().resync;
}

bool puts_off(Effects effects, const Device& device) {
  if (effects.refused != Error::Offline) return false;
  effects.refused.reset();
  Result<Answer> answer = opened(device, effects);
  return answer.ok() && answer->ack().resync;
}

}  // namespace

// What a link does

TEST(event_with_a_link_toggles_the_light_and_still_goes_to_home_assistant) {
  House house;
  house.light_is(false);
  Effects pressed = house.press();
  CHECK_EQ(payload_on(pressed, kEvent), R"({"event_type":"single"})");
  // The answer to the button, and a nudge for the lamp
  CHECK_EQ(pressed.send.size(), size_t{2});
  CHECK(std::any_of(pressed.send.begin(), pressed.send.end(),
                    [&](const Frame& f) { return f.to == house.lamp.mac; }));
  CHECK(house.obey() == light(true));

  // The bridge doesn't have to wait for the report of the lamp
  house.press();
  CHECK(house.obey() == light(false));
  // Somebody turned it on another way
  house.light_is(true);
  house.press();
  CHECK(house.obey() == light(false));
}

TEST(link_runs_only_for_its_own_event) {
  House house;
  receive(house.bridge, house.event(1));
  CHECK(house.obey().empty());
}

TEST(resent_event_toggles_once) {
  House house;
  const Bytes frame = house.event();
  CHECK(answers(receive(house.bridge, frame), house.button) == false);  // two frames went out
  Effects again = receive(house.bridge, frame);
  CHECK(answers(again, house.button));
  CHECK(house.obey() == light(true));
  CHECK(house.obey().empty());
}

TEST(late_event_does_nothing) {
  House house;
  const Bytes frame = house.event();
  CHECK(receive(house.bridge, frame, kNow + 60000).refused == Error::OtherEpoch);
  CHECK(house.obey(kNow + 60000).empty());
}

TEST(toggle_after_a_restart_turns_on_first) {
  House house;
  house.press();
  CHECK(house.obey() == light(true));
  house.press();
  CHECK(house.obey() == light(false));
}

TEST(toggle_after_a_restart_knows_from_the_broker_that_the_light_is_on) {
  House house;
  const std::string kState = "espnow2mqtt/246f28ffffff/state/light";
  auto starts = [&](const char* state) {
    Bridge fresh(kBridge, kBridgeEpoch, kBooted);
    for (const Device* d : {&house.button, &house.lamp}) {
      fresh.restore({d->mac, {d->key, d->description}});
    }
    fresh.restore_links(links_text({house.to("light", kToggle)}));
    house.bridge = std::move(fresh);
    const Effects connected = connect(house.bridge);
    CHECK_EQ(std::count(connected.subscribe.begin(), connected.subscribe.end(), kState), 1);
    for (const Device* d : {&house.button, &house.lamp}) own(house.bridge, *d);
    const Effects heard = house.bridge.on_mqtt_message(kState, state, kNow);
    CHECK(heard.unsubscribe == std::vector<std::string>{kState});
    house.applied.reset();
    house.from_lamp(house.lamp.hello(kListening));
  };
  starts(R"({"state":"ON","brightness":80,"effect":"\"state\":\"OFF\""})");
  house.press();
  CHECK(house.obey() == light(false));
  starts(R"({"state":"OFF"})");
  house.press();
  CHECK(house.obey() == light(true));
  // Nobody knows
  starts("");
  house.press();
  CHECK(house.obey() == light(true));
}

TEST(state_of_a_lamp_that_is_gone_says_nothing) {
  House house;
  Bridge fresh(kBridge, kBridgeEpoch, kBooted);
  for (const Device* d : {&house.button, &house.lamp}) {
    fresh.restore({d->mac, {d->key, d->description}});
  }
  fresh.restore_links(links_text({house.to("light", kToggle)}));
  connect(fresh);
  own(fresh, house.lamp);
  CHECK(!fresh.on_mqtt_message("espnow2mqtt/246f28ffffff/set/e2m_forget", "PRESS", kNow).refused);
  const Effects heard =
      fresh.on_mqtt_message("espnow2mqtt/246f28ffffff/state/light", R"({"state":"ON"})", kNow);
  CHECK_EQ(heard.unsubscribe.size(), 1u);
}

TEST(bridge_asks_for_the_state_of_a_lamp_that_describes_itself_later) {
  House house;
  Bridge fresh(kBridge, kBridgeEpoch, kBooted);
  fresh.restore({house.button.mac, {house.button.key, house.button.description}});
  fresh.restore({house.lamp.mac, {house.lamp.key, {}}});
  fresh.restore_links(links_text({house.to("light", kToggle)}));
  house.bridge = std::move(fresh);
  connect(house.bridge);
  for (const Device* d : {&house.button, &house.lamp}) own(house.bridge, *d);
  const std::string kState = "espnow2mqtt/246f28ffffff/state/light";
  const Effects described = describe(house.bridge, house.lamp);
  CHECK_EQ(std::count(described.subscribe.begin(), described.subscribe.end(), kState), 1);
  house.bridge.on_mqtt_message(kState, R"({"state":"ON"})", kNow);
  house.press();
  CHECK(house.obey() == light(false));
}

// The broker has nothing to say about a lamp that never reported.
TEST(bridge_stops_to_wait_for_a_state_that_no_link_needs) {
  House house;
  Bridge fresh(kBridge, kBridgeEpoch, kBooted);
  for (const Device* d : {&house.button, &house.lamp}) {
    fresh.restore({d->mac, {d->key, d->description}});
  }
  fresh.restore_links(links_text({house.to("light", kToggle)}));
  const std::vector<std::string> state = {"espnow2mqtt/246f28ffffff/state/light"};
  connect(fresh);
  fresh.on_mqtt_disconnected();
  // ESPHome would subscribe to it again before the bridge asks
  CHECK(fresh.on_mqtt_connected(kNow).unsubscribe == state);
  connect(fresh);
  CHECK(fresh.on_mqtt_message(kLinksTopic, links_text({}), kNow).unsubscribe == state);
}

TEST(brightness_from_the_broker_stays_after_a_command) {
  House house("light", kBrighter);
  house.bridge.on_mqtt_message(kLinksTopic, links_text({house.to("light", kBrighter)}), kNow);
  house.bridge.on_mqtt_message("espnow2mqtt/246f28ffffff/state/light",
                               R"({"state":"ON","brightness":200})", kNow);
  house.bridge.on_mqtt_message(kSet, "ON", kNow);
  CHECK(house.obey() == light(true));
  house.press();
  const std::vector<ReportItem> got = house.obey();
  CHECK_EQ(got.size(), 1u);
  CHECK(std::get<Attributes>(got.at(0).value).get(Attr::Brightness) == 255.0f);
}

TEST(what_the_light_says_counts_more_than_the_broker) {
  House house;
  house.light_is(false);
  const std::string kState = "espnow2mqtt/246f28ffffff/state/light";
  house.bridge.on_mqtt_message(kState, R"({"state":"ON"})", kNow);
  house.press();
  CHECK(house.obey() == light(true));
}

TEST(known_state_reads_what_the_bridge_wrote) {
  CHECK(parse_known_state("ON").on == true);
  CHECK(parse_known_state("OFF").on == false);
  CHECK(!parse_known_state("None").on);
  CHECK(!parse_known_state("").on);
  CHECK(!parse_known_state(R"({"brightness":)").brightness);
  CHECK(!parse_known_state(R"({"state":)").on);
  const KnownState light = parse_known_state(R"({"brightness":128,"state":"OFF"})");
  CHECK(light.on == false);
  CHECK(light.brightness == 128.0f);
}

TEST(link_sets_switches_and_covers) {
  House relay("relay", "ON");
  relay.press();
  CHECK(relay.obey() == (std::vector<ReportItem>{{2, true}}));

  House chime("chime");
  chime.press();
  CHECK(chime.obey() == (std::vector<ReportItem>{{8, Attributes{{Attr::On, 1}}}}));

  House blind("blind", "OPEN");
  blind.press();
  CHECK(blind.obey() == (std::vector<ReportItem>{{3, Attributes{{Attr::Position, 100}}}}));
}

// The page offers these. They are commands as from MQTT, so every bridge with links runs them.
TEST(link_sets_a_speed_a_position_and_a_color) {
  House fan("fan", "ON,speed=2");
  fan.press();
  CHECK(fan.obey() == (std::vector<ReportItem>{{9, Attributes{{Attr::On, 1}, {Attr::Speed, 2}}}}));

  House blind("blind", "position=40");
  blind.press();
  CHECK(blind.obey() == (std::vector<ReportItem>{{3, Attributes{{Attr::Position, 40}}}}));

  House white("spot", "ON,brightness=51,color_temp=370");
  white.press();
  CHECK(white.obey() ==
        (std::vector<ReportItem>{
            {10, Attributes{{Attr::On, 1}, {Attr::Brightness, 51}, {Attr::ColorTemp, 370}}}}));

  House orange("spot", "ON,color=ff8000");
  orange.press();
  CHECK(orange.obey() ==
        (std::vector<ReportItem>{{10, Attributes{{Attr::On, 1}, {Attr::Color, 0xFF8000}}}}));

  // What the entity doesn't have is no command. The integration checks the range of a
  // speed and of a color temperature, as Home Assistant does for a command from MQTT.
  const char* kRefused[][2] = {
      {"blind", "position=101"}, {"light", "ON,color=ff8000"}, {"relay", "ON,speed=2"}};
  for (const auto& [control, command] : kRefused) {
    House house(control, command);
    CHECK_EQ(house.press().news.size(), size_t{1});
    CHECK(house.obey().empty());
  }
}

// One button for a blind: open, stop, close and stop.
TEST(press_does_the_next_step_of_a_blind) {
  House house("blind", kNext);
  const std::vector<ReportItem> open{{3, Attributes{{Attr::Position, 100}}}};
  const std::vector<ReportItem> close{{3, Attributes{{Attr::Position, 0}}}};
  const std::vector<ReportItem> stop{{3, Attributes{{Attr::Motion, 0}}}};
  auto blind_says = [&](Attributes state) {
    house.from_lamp(house.lamp.report(Report{{{3, std::move(state)}}}));
  };
  house.press();
  CHECK(house.obey() == open);
  blind_says({{Attr::Motion, Motion::Opening}, {Attr::Position, 10}});
  house.press();
  CHECK(house.obey() == stop);
  blind_says({{Attr::Motion, Motion::Stopped}, {Attr::Position, 40}});
  // Back to where it came from
  house.press();
  CHECK(house.obey() == close);
  blind_says({{Attr::Motion, Motion::Closing}, {Attr::Position, 30}});
  house.press();
  CHECK(house.obey() == stop);
  blind_says({{Attr::Motion, Motion::Stopped}, {Attr::Position, 20}});
  house.press();
  CHECK(house.obey() == open);
  // One that is open all the way closes
  blind_says({{Attr::Motion, Motion::Stopped}, {Attr::Position, 100}});
  house.press();
  CHECK(house.obey() == close);
  blind_says({{Attr::Position, 0}});
  house.press();
  CHECK(house.obey() == open);
}

TEST(blind_that_says_nothing_opens_and_closes_in_turn) {
  House house("blind", kNext);
  house.press();
  CHECK(house.obey() == (std::vector<ReportItem>{{3, Attributes{{Attr::Position, 100}}}}));
  house.press();
  CHECK(house.obey() == (std::vector<ReportItem>{{3, Attributes{{Attr::Position, 0}}}}));
  house.press();
  CHECK(house.obey() == (std::vector<ReportItem>{{3, Attributes{{Attr::Position, 100}}}}));
}

TEST(next_step_after_a_restart_knows_from_the_broker_that_the_blind_is_open) {
  House house("blind", kNext);
  const std::string kState = "espnow2mqtt/246f28ffffff/state/blind";
  auto starts = [&](const char* state) {
    Bridge fresh(kBridge, kBridgeEpoch, kBooted);
    for (const Device* d : {&house.button, &house.lamp}) {
      fresh.restore({d->mac, {d->key, d->description}});
    }
    // The other link needs nothing from the broker
    fresh.restore_links(links_text({house.to("blind", kNext), house.to("garage", "OPEN")}));
    house.bridge = std::move(fresh);
    const Effects connected = connect(house.bridge);
    CHECK_EQ(std::count(connected.subscribe.begin(), connected.subscribe.end(), kState), 1);
    CHECK_EQ(std::count(connected.subscribe.begin(), connected.subscribe.end(),
                        "espnow2mqtt/246f28ffffff/state/garage"),
             0);
    for (const Device* d : {&house.button, &house.lamp}) own(house.bridge, *d);
    const Effects heard = house.bridge.on_mqtt_message(kState, state, kNow);
    CHECK(heard.unsubscribe == std::vector<std::string>{kState});
    house.applied.reset();
    house.from_lamp(house.lamp.hello(kListening));
  };
  starts(R"({"state":"open","position":40})");
  house.press();
  CHECK(house.obey() == (std::vector<ReportItem>{{3, Attributes{{Attr::Position, 0}}}}));
  starts(R"({"state":"closed","position":0})");
  house.press();
  CHECK(house.obey() == (std::vector<ReportItem>{{3, Attributes{{Attr::Position, 100}}}}));
  // It was on its way when the bridge stopped, and nobody knows if it still is
  starts(R"({"state":"closing","position":40})");
  house.press();
  CHECK(house.obey() == (std::vector<ReportItem>{{3, Attributes{{Attr::Position, 100}}}}));
}

TEST(next_step_is_only_for_a_blind) {
  for (const char* control : {"light", "relay", "garage", "tap"}) {
    House house(control, kNext);
    CHECK_EQ(house.press().news.size(), size_t{1});
    CHECK(house.obey().empty());
  }
  // And nothing sets it back
  House house("blind", "NEXT+60");
  CHECK_EQ(house.press().news.size(), size_t{1});
  CHECK(house.obey().empty());
}

TEST(link_never_opens_a_door_or_changes_a_setting) {
  const char* kRefused[][2] = {{"garage", "OPEN"},   {"door", "UNLOCK"}, {"door", "LOCK"},
                               {"night_mode", "ON"}, {"tap", "OPEN"},    {"blind", "TOGGLE"},
                               {"nothing", "ON"},    {"light", "BLINK"}};
  for (const auto& [control, command] : kRefused) {
    House house(control, command);
    Effects pressed = house.press();
    CHECK(answers(pressed, house.button));  // the event itself is fine
    CHECK_EQ(pressed.news.size(), size_t{1});
    CHECK(house.obey().empty());
  }
}

TEST(link_is_only_for_the_key_that_it_was_made_for) {
  House house;
  ControlLink link = house.to("light", kToggle);
  link.key_mark ^= 1;
  house.link({link});
  house.press();
  CHECK(house.obey().empty());
}

TEST(command_of_a_link_expires_soon_even_if_the_target_sleeps) {
  House house;
  house.from_lamp(house.lamp.hello());
  house.press();
  Result<Answer> late =
      opened(house.lamp, house.from_lamp(house.lamp.hello(), kNow + 60 * 1000));
  REQUIRE_OK(late);
  CHECK_EQ(late->header.type, PacketType::Ack);
}

// Sensors, and what ends by itself

namespace {

constexpr uint64_t kMinute = 60 * 1000;

// The button is a motion sensor here, which also measures the humidity. It never listens.
struct SensorHouse : House {
  uint64_t now = kNow;

  explicit SensorHouse(std::initializer_list<std::array<const char*, 4>> links,
                       uint32_t expire_after_s = 0) {
    Description d;
    d.name = "Hall";
    d.expire_after_s = expire_after_s;
    d.entities = {make_entity(1, EntityKind::BinarySensor, "motion", "Motion"),
                  make_entity(2, EntityKind::Sensor, "humidity", "Humidity"),
                  make_entity(3, EntityKind::Event, "button", "Button")};
    d.entities[2].options = {"press"};
    button.set(d);
    describe(bridge, button);
    use(links);
  }

  void use(const std::vector<std::array<const char*, 4>>& links) {
    std::vector<ControlLink> list;
    for (const auto& [trigger, when, control, command] : links) {
      list.push_back({button.mac, key_mark(button.key), trigger, when, lamp.mac, control, command});
    }
    saved = links_text(list);
    bridge.on_mqtt_message(kLinksTopic, saved, now);
  }

  // The lamp follows the bridge's epoch, as after every answer.
  void lamp_says_hello() {
    const Effects effects = from_lamp(lamp.hello(kListening), now);
    lamp.peer_epoch = opened(lamp, effects)->header.seq.epoch;
    if (effects.refused == Error::OtherEpoch) from_lamp(lamp.hello(kListening), now);
  }

  // Time passes, and the lamp is there all the time.
  void wait(uint64_t ms) {
    for (const uint64_t until = now + ms; now < until;) {
      now = std::min(until, now + 10 * 1000);
      note(bridge.tick(now));
      lamp_says_hello();
    }
  }

  // Time passes, and the lamp hears nothing of it.
  void wait_without_lamp(uint64_t ms) {
    for (const uint64_t until = now + ms; now < until;) {
      now = std::min(until, now + 10 * 1000);
      note(bridge.tick(now));
    }
  }

  Effects say(uint8_t entity, const Value& value) {
    Effects effects = exchange(
        bridge, button, [&] { return button.report(Report{{{entity, value}}}); }, now);
    CHECK(!effects.refused);
    note(effects);
    return effects;
  }
  Effects motion(bool on) { return say(1, on); }
  Effects humidity(float percent) { return say(2, percent); }

  void note(const Effects& effects) {
    if (effects.open_links) open = *effects.open_links;
    for (const Publish& message : effects.publish) {
      if (message.topic != kResultTopic) continue;
      CHECK(!message.retain);
      // Without the line of the link, if it is the first one
      const std::string first = " " + saved.substr(saved.find('\n') + 1, saved.find('\n', 12) - 12);
      const size_t at = message.payload.find(first);
      results.push_back(at == std::string::npos ? message.payload : message.payload.substr(0, at));
    }
  }

  // As the page does it, with the first link or with this line.
  void try_link(std::optional<std::string> line = std::nullopt) {
    const size_t start = saved.find('\n') + 1;
    const std::string first = saved.substr(start, saved.find('\n', start) - start);
    note(bridge.on_mqtt_message(kTryTopic, line.value_or(first), now));
  }

  // What the bridge said about its links since the last call.
  std::vector<std::string> said() { return std::exchange(results, {}); }

  std::vector<ReportItem> lamp_gets() { return obey(now); }

  // With what is in flash.
  void restart() {
    Bridge fresh(kBridge, bridge_epoch += kEpochBlock, now);
    for (const Device* d : {&button, &lamp}) fresh.restore({d->mac, {d->key, d->description}});
    fresh.restore_links(saved, open);
    bridge = std::move(fresh);
    now += 5000;
    connect(bridge, now + 5000);
    now += 5000;
  }

  std::string saved;
  std::string open;
  std::vector<std::string> results;
  uint32_t bridge_epoch = kBridgeEpoch;
};

}  // namespace

TEST(binary_sensor_starts_a_link_when_it_changes) {
  SensorHouse house({{"motion", "on", "light", "TOGGLE"}, {"motion", "off", "relay", "OFF"}});
  // The first value only says how things are
  house.motion(true);
  CHECK(house.lamp_gets().empty());
  house.motion(false);
  CHECK(house.lamp_gets() == (std::vector<ReportItem>{{2, false}}));
  house.motion(false);
  CHECK(house.lamp_gets().empty());
  house.motion(true);
  CHECK(house.lamp_gets() == light(true));
  house.motion(true);
  CHECK(house.lamp_gets().empty());
}

TEST(measurement_starts_a_link_once_beyond_its_limit) {
  SensorHouse house({{"humidity", "above 60 57", "relay", "ON"},
                     {"humidity", "below 30.5 31", "light", "OFF"}});
  const std::vector<ReportItem> relay_on = {{2, true}};
  house.humidity(58);  // between the limits, so it isn't above yet
  house.humidity(60);
  CHECK(house.lamp_gets().empty());
  house.humidity(60.5f);
  CHECK(house.lamp_gets() == relay_on);
  house.humidity(58);
  house.humidity(63);
  CHECK(house.lamp_gets().empty());
  house.humidity(56.9f);
  house.say(2, int32_t{61});
  CHECK(house.lamp_gets() == relay_on);
  house.humidity(30.4f);
  CHECK(house.lamp_gets() == light(false));
  house.humidity(NAN);
  house.say(2, Unknown{});
  house.humidity(30);
  CHECK(house.lamp_gets().empty());
}

TEST(light_goes_off_again_some_time_after_the_motion) {
  SensorHouse house({{"motion", "on", "light", "ON+300"}});
  house.motion(false);
  house.motion(true);
  CHECK(house.lamp_gets() == light(true));
  house.wait(20 * kMinute);
  CHECK(house.lamp_gets().empty());
  house.motion(false);
  house.wait(4 * kMinute);
  // Somebody is still there
  house.motion(true);
  CHECK(house.lamp_gets() == light(true));
  house.motion(false);
  house.wait(4 * kMinute);
  CHECK(house.lamp_gets().empty());
  house.wait(kMinute);
  CHECK(house.lamp_gets() == light(false));
  house.wait(10 * kMinute);
  CHECK(house.lamp_gets().empty());
}

TEST(press_turns_a_light_on_for_some_time) {
  SensorHouse house({{"button", "press", "light", "ON+60"}});
  house.say(3, EnumIndex{0});
  CHECK(house.lamp_gets() == light(true));
  house.wait(kMinute / 2);
  house.say(3, EnumIndex{0});
  CHECK(house.lamp_gets() == light(true));
  house.wait(kMinute / 2);
  CHECK(house.lamp_gets().empty());
  house.wait(kMinute / 2);
  CHECK(house.lamp_gets() == light(false));
}

// A light for the stairs: on for a while, and off at once for whoever is through already.
TEST(press_turns_a_light_on_for_some_time_or_off_at_once) {
  SensorHouse house({{"button", "press", "light", "TOGGLE+60"}});
  house.say(3, EnumIndex{0});
  CHECK(house.lamp_gets() == light(true));
  house.wait(kMinute / 2);
  house.say(3, EnumIndex{0});
  CHECK(house.lamp_gets() == light(false));
  CHECK(house.lamp_gets().empty());
  house.wait(1000);
  // Nothing is left to set back
  CHECK_EQ(house.open, links_text({}));
  house.wait(2 * kMinute);
  CHECK(house.lamp_gets().empty());

  house.say(3, EnumIndex{0});
  CHECK(house.lamp_gets() == light(true));
  house.wait(kMinute);
  CHECK(house.lamp_gets() == light(false));

  // One that somebody else turned on goes off too, and stays off
  CHECK(!house.bridge.on_mqtt_message(kSet, "ON", house.now).refused);
  CHECK(house.lamp_gets() == light(true));
  house.say(3, EnumIndex{0});
  CHECK(house.lamp_gets() == light(false));
  house.wait(2 * kMinute);
  CHECK(house.lamp_gets().empty());
}

TEST(light_for_the_stairs_goes_off_after_a_restart_too) {
  SensorHouse house({{"button", "press", "light", "TOGGLE+60"}});
  house.say(3, EnumIndex{0});
  CHECK(house.lamp_gets() == light(true));
  house.restart();
  house.lamp_says_hello();
  house.wait(kMinute);
  CHECK(house.lamp_gets() == light(false));
}

TEST(light_of_a_toggle_and_a_motion_sensor_goes_off_after_the_last_one) {
  SensorHouse house({{"button", "press", "light", "TOGGLE+60"}, {"motion", "on", "light", "ON+60"}});
  house.say(3, EnumIndex{0});
  CHECK(house.lamp_gets() == light(true));
  house.motion(true);
  house.lamp_gets();
  house.wait(2 * kMinute);
  CHECK(house.lamp_gets().empty());  // somebody is still there
  house.motion(false);
  house.wait(kMinute);
  CHECK(house.lamp_gets() == light(false));
}

TEST(fan_follows_the_humidity) {
  SensorHouse house({{"humidity", "above 60 57", "relay", "ON+0"},
                     {"humidity", "above 60 57", "blind", "OPEN+0"}});
  // Also the first value, because it follows the sensor
  house.humidity(70);
  CHECK(house.lamp_gets() ==
        (std::vector<ReportItem>{{2, true}, {3, Attributes{{Attr::Position, 100}}}}));
  house.humidity(58);
  house.wait(1000);
  CHECK(house.lamp_gets().empty());
  house.humidity(56);
  house.wait(1000);
  CHECK(house.lamp_gets() ==
        (std::vector<ReportItem>{{2, false}, {3, Attributes{{Attr::Position, 0}}}}));
}

TEST(fan_runs_at_a_speed_for_some_time) {
  SensorHouse house({{"button", "press", "fan", "ON,speed=2+60"}});
  house.say(3, EnumIndex{0});
  CHECK(house.lamp_gets() ==
        (std::vector<ReportItem>{{9, Attributes{{Attr::On, 1}, {Attr::Speed, 2}}}}));
  house.wait(kMinute);
  CHECK(house.lamp_gets() == (std::vector<ReportItem>{{9, Attributes{{Attr::On, 0}}}}));
}

TEST(what_was_on_already_stays_on) {
  SensorHouse house({{"motion", "on", "light", "ON+0"}});
  house.light_is(true, house.now);
  house.motion(true);
  house.lamp_gets();
  house.motion(false);
  house.wait(kMinute);
  CHECK(house.lamp_gets().empty());
}

TEST(light_that_somebody_else_sets_is_not_set_back) {
  SensorHouse house({{"motion", "on", "light", "ON+60"}, {"button", "press", "light", "ON"}});
  for (const bool by_button : {false, true}) {
    house.light_is(false, house.now);
    house.motion(true);
    CHECK(house.lamp_gets() == light(true));
    if (by_button) {
      house.say(3, EnumIndex{0});
    } else {
      const Effects set = house.bridge.on_mqtt_message(kSet, "ON", house.now);
      CHECK(!set.refused);
      house.note(set);
    }
    CHECK(house.lamp_gets() == light(true));
    CHECK_EQ(house.open, links_text({}));
    house.motion(false);
    house.wait(2 * kMinute);
    CHECK(house.lamp_gets().empty());
  }
}

TEST(light_of_two_links_goes_off_after_the_last_one) {
  SensorHouse house({{"motion", "on", "light", "ON+60"}, {"button", "press", "light", "ON+300"}});
  house.motion(true);
  CHECK(house.lamp_gets() == light(true));
  house.light_is(true, house.now);
  house.say(3, EnumIndex{0});
  house.lamp_gets();
  house.motion(false);
  house.wait(2 * kMinute);
  CHECK(house.lamp_gets().empty());
  house.wait(3 * kMinute);
  CHECK(house.lamp_gets() == light(false));
}

TEST(light_goes_on_with_a_brightness_and_off_again) {
  SensorHouse house({{"motion", "on", "light", "ON,brightness=51+60"}});
  house.motion(true);
  CHECK(house.lamp_gets() ==
        (std::vector<ReportItem>{{1, Attributes{{Attr::On, 1}, {Attr::Brightness, 51}}}}));
  house.motion(false);
  house.wait(kMinute);
  CHECK(house.lamp_gets() == light(false));
}

TEST(press_makes_a_light_brighter_or_darker) {
  SensorHouse house({{"button", "press", "light", "BRIGHTER"}, {"motion", "on", "light", "DARKER"}});
  auto brightness = [&] {
    const std::vector<ReportItem> items = house.lamp_gets();
    const Attributes* all = items.empty() ? nullptr : std::get_if<Attributes>(&items[0].value);
    return all ? all->get(Attr::Brightness).value_or(-1) : 0;
  };
  auto light_is = [&](bool on, float level) {
    const Attributes state{{Attr::On, on}, {Attr::Brightness, level}};
    house.from_lamp(house.lamp.report(Report{{{1, state}}}), house.now);
  };
  auto brighter = [&] {
    house.say(3, EnumIndex{0});
    return brightness();
  };
  auto darker = [&] {
    house.motion(false);
    house.motion(true);
    return brightness();
  };
  // The bridge doesn't know the light yet
  CHECK_EQ(brighter(), 153.0f);
  CHECK_EQ(brighter(), 204.0f);
  light_is(true, 203);  // it rounds
  CHECK_EQ(brighter(), 255.0f);
  CHECK_EQ(brighter(), 255.0f);
  for (const float expected : {204, 153, 102, 51, 13, 13}) CHECK_EQ(darker(), expected);
  CHECK_EQ(brighter(), 51.0f);
  light_is(false, 200);
  CHECK_EQ(darker(), 0.0f);
  CHECK_EQ(brighter(), 51.0f);
}

TEST(silent_sensor_counts_as_the_end) {
  SensorHouse house({{"humidity", "above 60 57", "relay", "ON+0"}}, 600);
  house.humidity(70);
  CHECK(house.lamp_gets() == (std::vector<ReportItem>{{2, true}}));
  house.wait(9 * kMinute);
  CHECK(house.lamp_gets().empty());
  house.wait(kMinute);
  CHECK(house.lamp_gets() == (std::vector<ReportItem>{{2, false}}));
  // It is back, and nothing has changed for it
  house.humidity(70);
  CHECK(house.lamp_gets() == (std::vector<ReportItem>{{2, true}}));
  // Its sensor is broken
  house.say(2, Unknown{});
  house.wait(1000);
  CHECK(house.lamp_gets() == (std::vector<ReportItem>{{2, false}}));
}

TEST(sensor_that_is_gone_counts_as_the_end) {
  SensorHouse house({{"motion", "on", "light", "ON+60"}});
  house.motion(true);
  CHECK(house.lamp_gets() == light(true));
  house.bridge.on_mqtt_message("espnow2mqtt/246f28a1b2c3/set/e2m_forget", "PRESS", house.now);
  house.wait(1000);
  house.wait(kMinute);
  CHECK(house.lamp_gets() == light(false));
}

TEST(sensor_with_another_firmware_starts_again) {
  SensorHouse house({{"motion", "on", "light", "ON+60"}});
  house.motion(true);
  CHECK(house.lamp_gets() == light(true));
  Description d;
  d.name = "Hall";
  d.entities = {make_entity(1, EntityKind::Sensor, "light_level", "Light")};
  house.button.set(d);
  describe(house.bridge, house.button, house.now);
  house.wait(kMinute);
  CHECK(house.lamp_gets() == light(false));
}

TEST(restart_does_not_leave_a_light_on) {
  SensorHouse house({{"motion", "on", "light", "ON+60"}, {"button", "press", "relay", "ON+60"}});
  house.motion(true);
  house.say(3, EnumIndex{0});
  CHECK(house.lamp_gets() == (std::vector<ReportItem>{{1, light(true)[0].value}, {2, true}}));
  house.applied.reset();
  house.restart();
  house.wait(50 * 1000);
  CHECK(house.lamp_gets() == (std::vector<ReportItem>{{2, false}}));
  // The motion goes on until the sensor says something else
  house.wait(10 * kMinute);
  CHECK(house.lamp_gets().empty());
  house.motion(false);
  house.wait(kMinute);
  CHECK(house.lamp_gets() == light(false));
  // The next Hello says that the lamp has it, and then nothing is left for the next restart
  CHECK(house.lamp_gets().empty());
  house.wait(1000);
  CHECK_EQ(house.open, links_text({}));
}

TEST(lamp_that_was_out_of_reach_at_the_end_goes_off_later) {
  SensorHouse house({{"motion", "on", "light", "ON+60"}});
  for (const bool restart : {false, true}) {
    house.motion(true);
    CHECK(house.lamp_gets() == light(true));
    CHECK(house.lamp_gets().empty());
    house.motion(false);
    house.wait_without_lamp(2 * kMinute);
    CHECK(house.open != links_text({}));
    // The sensor has nothing new to say after a restart of the bridge
    if (restart) house.restart();
    house.wait_without_lamp(3 * 60 * kMinute);
    house.lamp_says_hello();
    CHECK(house.lamp_gets() == light(false));
    CHECK(house.lamp_gets().empty());
    house.wait(1000);
    CHECK_EQ(house.open, links_text({}));
  }
}

TEST(lamp_that_got_power_again_does_not_go_off) {
  SensorHouse house({{"motion", "on", "light", "ON+60"}});
  house.motion(true);
  CHECK(house.lamp_gets() == light(true));
  house.motion(false);
  house.wait_without_lamp(60 * kMinute);
  // Somebody uses the switch at the wall
  ++house.lamp.epoch;
  house.lamp.counter = 0;
  house.applied.reset();
  house.lamp_says_hello();
  CHECK(house.lamp_gets().empty());
  house.wait(kMinute);
  CHECK(house.lamp_gets().empty());
  CHECK_EQ(house.open, links_text({}));
}

TEST(what_somebody_wants_meanwhile_counts_more_than_the_end) {
  SensorHouse house({{"motion", "on", "light", "ON+60"}});
  house.motion(true);
  CHECK(house.lamp_gets() == light(true));
  CHECK(house.lamp_gets().empty());
  house.motion(false);
  house.wait_without_lamp(2 * kMinute);
  house.note(house.bridge.on_mqtt_message(kSet, "ON", house.now));
  CHECK_EQ(house.open, links_text({}));
  CHECK(house.lamp_gets() == light(true));
  house.wait(2 * kMinute);
  CHECK(house.lamp_gets().empty());

  // The motion too
  house.bridge.on_mqtt_message(kSet, "OFF", house.now);
  CHECK(house.lamp_gets() == light(false));
  house.motion(true);
  CHECK(house.lamp_gets() == light(true));
  CHECK(house.lamp_gets().empty());
  house.motion(false);
  house.wait_without_lamp(2 * kMinute);
  house.motion(true);
  CHECK(house.lamp_gets() == light(true));
  CHECK(house.lamp_gets().empty());
  house.motion(false);
  house.wait(kMinute);
  CHECK(house.lamp_gets() == light(false));
}

// Somebody wants what comes in the end anyway, only earlier.
TEST(lamp_that_somebody_turns_off_while_it_is_out_of_reach_goes_off_later) {
  SensorHouse house({{"motion", "on", "light", "ON+86400"}});
  for (const bool restart : {false, true}) {
    house.motion(true);
    CHECK(house.lamp_gets() == light(true));
    CHECK(house.lamp_gets().empty());
    house.note(house.bridge.on_mqtt_message(kSet, restart ? "OFF" : "OFF,transition=2", house.now));
    CHECK(house.open != links_text({}));
    if (restart) house.restart();
    house.wait_without_lamp(60 * kMinute);
    house.lamp_says_hello();
    const std::vector<ReportItem> got = house.lamp_gets();
    REQUIRE(got.size() == 1);
    CHECK(std::get<Attributes>(got[0].value).get(Attr::On) == 0.0f);
    CHECK(house.lamp_gets().empty());
    house.wait(1000);
    CHECK_EQ(house.open, links_text({}));
    house.motion(false);
    house.wait(2 * kMinute);
    CHECK(house.lamp_gets().empty());
  }
}

// A press takes over the end of a link, so it may not get lost either.
TEST(lamp_that_a_button_turns_off_while_it_is_out_of_reach_goes_off_later) {
  for (const char* press : {"TOGGLE+60", "TOGGLE", "OFF"}) {
    SensorHouse house({{"motion", "on", "light", "ON+300"}, {"button", "press", "light", press}});
    house.motion(true);
    CHECK(house.lamp_gets() == light(true));
    CHECK(house.lamp_gets().empty());
    house.light_is(true, house.now);
    house.say(3, EnumIndex{0});
    house.motion(false);
    house.wait_without_lamp(20 * kMinute);
    house.lamp_says_hello();
    CHECK(house.lamp_gets() == light(false));
    CHECK(house.lamp_gets().empty());
    house.wait(1000);
    CHECK_EQ(house.open, links_text({}));
  }
  // Without a link that would turn it off, a press does nothing so late
  SensorHouse house({{"button", "press", "light", "TOGGLE"}});
  house.light_is(true, house.now);
  house.say(3, EnumIndex{0});
  house.wait_without_lamp(20 * kMinute);
  house.lamp_says_hello();
  CHECK(house.lamp_gets().empty());
}

TEST(press_that_the_lamp_has_missed_does_not_count_for_the_next_one) {
  SensorHouse house({{"button", "press", "light", "TOGGLE"}, {"button", "press", "blind", "NEXT"}});
  const auto does = [&](bool on, float position) {
    CHECK(house.lamp_gets() == (std::vector<ReportItem>{{1, Attributes{{Attr::On, on}}},
                                                        {3, Attributes{{Attr::Position, position}}}}));
    CHECK(house.lamp_gets().empty());
  };
  house.light_is(false, house.now);
  for (const bool back_before : {true, false}) {
    house.say(3, EnumIndex{0});
    house.wait_without_lamp(2 * kMinute);
    if (back_before) {
      house.lamp_says_hello();
      CHECK(house.lamp_gets().empty());
    }
    house.say(3, EnumIndex{0});
    house.lamp_says_hello();
    does(true, 100);
    house.light_is(true, house.now);
    house.say(3, EnumIndex{0});
    does(false, 0);
    house.light_is(false, house.now);
  }
}

TEST(command_that_the_lamp_has_missed_does_not_undo_a_newer_one) {
  SensorHouse house({{"motion", "on", "light", "ON+60"}});
  house.motion(true);
  CHECK(house.lamp_gets() == light(true));
  CHECK(house.lamp_gets().empty());
  house.motion(false);
  // The lamp asks once, and misses the answers from then on
  house.wait(kMinute);
  house.bridge.on_mqtt_message(kSet, "ON", house.now);
  house.wait_without_lamp(10 * kMinute);
  house.lamp_says_hello();
  CHECK(house.lamp_gets().empty());
}

TEST(light_that_was_on_before_a_power_cut_still_goes_off) {
  SensorHouse house({{"motion", "on", "light", "ON+60"}});
  house.restart();
  house.bridge.on_mqtt_message("espnow2mqtt/246f28ffffff/state/light", R"({"state":"ON"})",
                               house.now);
  house.motion(true);
  house.lamp_says_hello();
  CHECK(house.lamp_gets() == light(true));
  CHECK(house.lamp_gets().empty());
  house.motion(false);
  house.wait(kMinute);
  CHECK(house.lamp_gets() == light(false));
}

TEST(restart_after_the_motion_does_not_leave_a_light_on) {
  SensorHouse house({{"motion", "on", "light", "ON+300"}});
  house.motion(true);
  CHECK(house.lamp_gets() == light(true));
  CHECK(house.lamp_gets().empty());
  house.motion(false);
  house.wait(kMinute);
  house.restart();
  house.wait(4 * kMinute);
  CHECK(house.lamp_gets().empty());
  house.wait(kMinute);
  CHECK(house.lamp_gets() == light(false));
}

TEST(what_follows_a_sensor_waits_for_a_target_out_of_reach) {
  SensorHouse house({{"humidity", "above 60 57", "relay", "ON+0"},
                     {"motion", "on", "chime", "ON+60"},
                     {"button", "press", "blind", "OPEN+60"}});
  house.humidity(70);
  house.motion(true);
  house.say(3, EnumIndex{0});
  house.wait_without_lamp(30 * kMinute);
  // But nothing sounds or moves so late
  CHECK(house.lamp_gets() == (std::vector<ReportItem>{{2, true}}));
}

// Any mix of what turns the light on for some time, while the lamp gets out of reach and the bridge
// restarts. Whatever happens, a press does what it says, what Home Assistant sets stays, and in the
// end the light is off.
// E2M_EVENINGS=1000 tries more of them, and E2M_FIRST_EVENING=123 E2M_EVENINGS=1 only number 123,
// and says what happens in it.
namespace {

uint32_t setting(const char* name, uint32_t normal) {
  const char* value = std::getenv(name);
  return value ? static_cast<uint32_t>(std::strtoul(value, nullptr, 10)) : normal;
}

struct Evening {
  std::mt19937 random;
  SensorHouse house;
  bool light_on = false;
  bool in_reach = true;
  bool motion = false;
  bool by_hand = false;          // somebody turned it on in Home Assistant
  std::optional<bool> stays{};  // how Home Assistant set it, until something else happens
  bool traced;

  static std::vector<std::array<const char*, 4>> links_of(std::mt19937& random) {
    constexpr const char* kPresses[] = {"TOGGLE+60", "ON+60", "TOGGLE+300", "ON,brightness=51+30", "OFF"};
    constexpr const char* kMotions[] = {"ON+60", "ON+0", "ON,brightness=51+120"};
    std::vector<std::array<const char*, 4>> links;
    const unsigned which = random() % 3;
    if (which != 0) links.push_back({"button", "press", "light", kPresses[random() % 5]});
    if (which != 1) links.push_back({"motion", "on", "light", kMotions[random() % 3]});
    return links;
  }

  Evening(uint32_t number, bool is_traced) : random(number), house({}), traced(is_traced) { house.use(links_of(random)); }

  void trace(const char* what, bool on) const {
    if (traced) std::printf("%7.1f s: %s %s\n", (house.now - kNow) / 1000.0, what, on ? "on" : "off");
  }

  // The lamp asks, does what it gets and says how it is, as a real one does.
  void lamp_lives() {
    if (!in_reach) return;
    house.lamp_says_hello();
    const std::vector<ReportItem> items = house.lamp_gets();
    for (const ReportItem& item : items) {
      light_on = std::get<Attributes>(item.value).get(Attr::On) > 0.0f;
    }
    if (items.empty()) return;
    trace("the lamp gets", light_on);
    if (!light_on) by_hand = false;
    const auto report = [&] { return house.lamp.report(Report{light(light_on)}); };
    const Effects effects = exchange(house.bridge, house.lamp, report, house.now);
    CHECK(!effects.refused);
    house.note(effects);
  }

  void wait(uint64_t ms) {
    for (const uint64_t until = house.now + ms; house.now < until;) {
      house.now = std::min(until, house.now + 5000);
      house.note(house.bridge.tick(house.now));
      lamp_lives();
      if (stays) CHECK_EQ(light_on, *stays);
    }
  }

  void set_in_home_assistant(bool on) {
    trace("Home Assistant turns it", on);
    house.note(house.bridge.on_mqtt_message(kSet, on ? "ON" : "OFF", house.now));
    by_hand |= on;
    stays = std::nullopt;
    if (in_reach) stays = on;
    lamp_lives();
  }

  void act() {
    switch (random() % 10) {
      case 8:
      case 9:
        set_in_home_assistant(random() % 2 == 0);
        break;
      case 0:
      case 1:
      case 2: {
        const bool before = light_on;
        stays = std::nullopt;
        const bool sure = in_reach;
        trace("a press while the light is", light_on);
        house.say(3, EnumIndex{0});
        lamp_lives();
        const auto does = [&](const char* command) { return house.saved.find(command) != std::string::npos; };
        if (!sure || !does("press")) break;
        CHECK_EQ(light_on, does("TOGGLE") ? !before : !does(" OFF "));
        break;
      }
      case 3:
      case 4:
        if (!motion) stays = std::nullopt;
        house.motion(motion = !motion);
        trace("the motion is", motion);
        break;
      case 5:
        in_reach = !in_reach;
        trace("the lamp's reach is", in_reach);
        break;
      case 6:
        trace("a restart while the light is", light_on);
        house.applied.reset();
        house.restart();
        house.note(house.bridge.on_mqtt_message("espnow2mqtt/246f28ffffff/state/light",
                                                light_on ? R"({"state":"ON"})" : R"({"state":"OFF"})",
                                                house.now));
        break;
      default:
        break;
    }
    wait(random() % 4 == 0 ? random() % (6 * kMinute) : random() % 5000);
  }
};

}  // namespace

TEST(light_of_random_evenings_does_not_stay_on) {
  const uint32_t first = setting("E2M_FIRST_EVENING", 0), evenings = setting("E2M_EVENINGS", 100);
  for (uint32_t number = first; number < first + evenings; ++number) {
    const int before = check::failures();
    Evening evening(number, evenings == 1);
    for (int i = 0; i < 30; ++i) evening.act();
    evening.in_reach = true;
    if (evening.motion) evening.house.motion(false);
    evening.wait(11 * kMinute);
    CHECK(!evening.light_on || evening.by_hand);
    CHECK(evening.house.open.empty() || evening.house.open == links_text({}));
    if (check::failures() == before) continue;
    std::printf("  random evening %u with %s\n", static_cast<unsigned>(number),
                evening.house.saved.c_str());
    if (check::failures() > 10) return;
  }
}

TEST(change_of_the_list_keeps_what_is_on) {
  SensorHouse house({{"motion", "on", "light", "ON+60"}});
  house.motion(true);
  CHECK(house.lamp_gets() == light(true));
  std::vector<ControlLink> links = parse_links(house.saved).value();
  links.push_back(house.to("relay", "ON"));
  house.link(links);
  house.motion(false);
  house.wait(kMinute);
  CHECK(house.lamp_gets() == light(false));
  // One that is gone does nothing any more
  house.motion(true);
  CHECK(house.lamp_gets() == light(true));
  house.note(house.link({}));
  CHECK_EQ(house.open, links_text({}));
  house.motion(false);
  house.wait(2 * kMinute);
  CHECK(house.lamp_gets().empty());
}

TEST(old_measurement_starts_nothing) {
  SensorHouse house({{"humidity", "above 60 57", "relay", "ON+0"}});
  house.humidity(40);
  const Bytes held_back = house.button.report(Report{{{2, 70.0f}}});
  const Bytes same_side = house.button.report(Report{{{2, 41.0f}}});
  house.now += kMinute;
  CHECK(receive(house.bridge, held_back, house.now).refused == Error::OtherEpoch);
  CHECK(house.lamp_gets().empty());
  // This one changes nothing, so the sensor needs no second try
  CHECK(!receive(house.bridge, same_side, house.now).refused);
}

TEST(sensor_works_while_mqtt_is_away) {
  SensorHouse house({{"humidity", "above 60 57", "relay", "ON+60"}}, 600);
  house.humidity(40);
  house.bridge.on_mqtt_disconnected();
  house.humidity(70);
  CHECK(house.lamp_gets() == (std::vector<ReportItem>{{2, true}}));
  // Home Assistant would never hear of this press
  const Report press{{{2, 70.0f}, {3, EnumIndex{0}}}};
  CHECK(exchange(house.bridge, house.button, [&] { return house.button.report(press); }, house.now)
            .refused == Error::Offline);
  house.humidity(50);
  house.wait(kMinute);
  CHECK(house.lamp_gets() == (std::vector<ReportItem>{{2, false}}));
}

TEST(sensor_works_without_mqtt_after_many_values_of_others) {
  SensorHouse house({{"motion", "on", "relay", "ON+60"}});
  Description d;
  d.name = "Meter";
  for (uint8_t id = 1; id <= 10; ++id) {
    const std::string key = "value_" + std::to_string(id);
    d.entities.push_back(make_entity(id, EntityKind::Sensor, key.c_str(), key.c_str()));
  }
  for (uint8_t number = 1; number <= 7; ++number) {
    Device meter;
    meter.mac = {0x24, 0x6F, 0x28, 1, 2, number};
    meter.key.bytes.fill(number);
    meter.set(d);
    house.bridge.restore({meter.mac, {meter.key, meter.description}});
    own(house.bridge, meter);
    Report report;
    for (const Entity& entity : d.entities) report.items.push_back({entity.id, 1.0f});
    CHECK(!exchange(house.bridge, meter, [&] { return meter.report(report); }, house.now).refused);
  }

  house.bridge.on_mqtt_disconnected();
  for (const bool on : {true, false}) {
    house.motion(on);
    house.wait(kMinute);
    CHECK(house.lamp_gets() == (std::vector<ReportItem>{{2, on}}));
  }
  // The broker gets what may have been lost with the connection, and what came after that
  size_t others = 0;
  size_t motions = 0;
  for (const Publish& p : connect(house.bridge, house.now + 5000).publish) {
    others += p.topic.find("/state/value_") != p.topic.npos;
    motions += p.topic == "espnow2mqtt/" + mac_text(house.button.mac) + "/state/motion";
  }
  CHECK_EQ(others, 64u);
  CHECK_EQ(motions, 1u);
}

TEST(only_what_has_an_opposite_ends_by_itself) {
  for (const char* command : {"BRIGHTER+60", "STOP+60", "ON+", "ON+x", "ON+-1", "ON+86401", "+60"}) {
    SensorHouse house({{"button", "press", "light", command}});
    CHECK_EQ(house.say(3, EnumIndex{0}).news.size(), size_t{1});
    CHECK(house.lamp_gets().empty());
  }
}

TEST(limits_that_make_no_sense_start_nothing) {
  for (const char* when : {"above 60", "above", "above 60 61", "below 60 59", "over 60 57", "on",
                           "above x 5", "above 60 57 3", "above nan nan", "above inf 1"}) {
    SensorHouse house({{"humidity", when, "relay", "ON"}});
    for (const float percent : {0.0f, 1000.0f, 0.0f}) house.humidity(percent);
    CHECK(house.lamp_gets().empty());
  }
}

// Without MQTT

TEST(link_works_while_mqtt_is_away) {
  House house;
  house.bridge.on_mqtt_disconnected();
  Effects pressed = house.press();
  CHECK(!pressed.refused);
  CHECK(pressed.publish.empty());
  CHECK_EQ(pressed.send.size(), size_t{2});
  CHECK(house.obey() == light(true));

  // The report of the lamp waits for the broker
  Effects reported = house.light_is(true);
  CHECK(answers(reported, house.lamp));
  CHECK(reported.publish.empty());
  Effects back = connect(house.bridge, kNow + 5000);
  CHECK_EQ(payload_on(back, "espnow2mqtt/246f28ffffff/state/light"), R"({"state":"ON"})");
  // An old press doesn't go out
  CHECK_EQ(payload_on(back, kEvent), "(nothing)");
}

TEST(link_works_before_the_first_connect) {
  House house;
  const std::string saved = links_text({house.to("light", "ON")});
  Bridge fresh(kBridge, kBridgeEpoch, kBooted);
  for (const Device* d : {&house.button, &house.lamp}) {
    fresh.restore({d->mac, {d->key, d->description}});
  }
  fresh.restore_links(saved);
  house.bridge = std::move(fresh);
  CHECK(house.obey().empty());
  CHECK(!house.press().refused);
  CHECK(house.obey() == light(true));
}

TEST(only_what_loses_nothing_is_answered_without_mqtt) {
  House house;
  Description with_sensor = lamp_description();
  with_sensor.expire_after_s = 300;
  with_sensor.entities.push_back(make_entity(11, EntityKind::Sensor, "power", "Power"));
  house.lamp.set(with_sensor);
  for (const Bytes& frame : house.lamp.describe()) house.from_lamp(frame);
  house.bridge.on_mqtt_disconnected();

  // The event without a link is for Home Assistant
  CHECK(receive(house.bridge, house.event(1)).refused == Error::Offline);
  const Effects measured = house.from_lamp(house.lamp.report(Report{{{11, 5.0f}}}));
  CHECK(measured.refused == Error::Offline);
  CHECK(puts_off(measured, house.lamp));
  const Call call{"light.turn_on", "light.desk", {}};
  CHECK(receive(house.bridge, house.button.frame(PacketType::Call, call)).refused ==
        Error::Offline);
  CHECK(!house.light_is(true).refused);

  house.link({});  // comes too late, the connection is gone
  CHECK(!house.press().refused);
}

TEST(device_without_a_link_stays_on_the_channel_without_mqtt) {
  House house;
  house.link({});
  const Bytes used = house.lamp.report(Report{{{1, Attributes{{Attr::On, true}}}}});
  CHECK(!house.from_lamp(used).refused);
  house.bridge.on_mqtt_disconnected();
  // The bridge has used this one, so it can't say that it did not
  CHECK(house.from_lamp(used).send.empty());
  CHECK(answers(house.from_lamp(house.lamp.hello(kListening)), house.lamp));
  // It sends these again later
  CHECK(puts_off(house.light_is(true), house.lamp));
  for (const Bytes& frame : house.lamp.describe()) CHECK(puts_off(house.from_lamp(frame), house.lamp));
  // And this never again, so it may try as long as it can
  const Effects pressed = house.press();
  CHECK(pressed.refused == Error::Offline);
  CHECK(pressed.send.empty());
}

TEST(packet_that_was_refused_without_mqtt_is_used_after_the_connect) {
  House house;
  house.bridge.on_mqtt_disconnected();
  const Bytes frame = house.event(1);
  CHECK(receive(house.bridge, frame).refused == Error::Offline);
  connect(house.bridge, kNow);
  CHECK_EQ(payload_on(receive(house.bridge, frame), kEvent), R"({"event_type":"double"})");
}

// The list

TEST(links_text_reads_back) {
  House house;
  ControlLink second = house.to("blind", "STOP");
  second.when = "long press";
  const std::vector<ControlLink> links = {house.to("light", kToggle), second};
  Result<std::vector<ControlLink>> read = parse_links(links_text(links));
  REQUIRE_OK(read);
  CHECK(*read == links);
  CHECK_EQ(links_text({links[0]}).substr(0, 24), "e2m-links-1\n246f28a1b2c3");

  // Twice the same link would toggle twice
  read = parse_links(links_text({links[0], links[0], links[1]}));
  REQUIRE_OK(read);
  CHECK(*read == links);
}

TEST(links_that_make_no_sense_are_skipped) {
  House house;
  const std::string good = links_text({house.to("light", "ON")});
  Result<std::vector<ControlLink>> read = parse_links(good + "\n\nnonsense\n246f28a1b2c3 12 button");
  REQUIRE_OK(read);
  CHECK_EQ(read->size(), size_t{1});
  CHECK_ERROR(parse_links(""), Error::BadVersion);
  CHECK_ERROR(parse_links("e2m-links-2\n"), Error::BadVersion);

  std::vector<ControlLink> many;
  for (size_t i = 0; i <= kMaxLinks; ++i) many.push_back(house.to("l" + std::to_string(i), "ON"));
  read = parse_links(links_text(many));
  REQUIRE_OK(read);
  CHECK_EQ(read->size(), kMaxLinks);
}

TEST(bridge_saves_a_new_list_once) {
  House house;
  const std::vector<ControlLink> links = {house.to("light", "ON")};
  CHECK(house.link(links).links == links_text(links));
  CHECK(!house.link(links).links);
  CHECK(house.link({}).links == links_text({}));
  house.press();
  CHECK(house.obey().empty());
}

TEST(list_from_the_broker_counts_more_than_the_copy) {
  House house;
  start(house.bridge, kNow);
  Effects heard = house.link({});
  CHECK(!heard.links);  // it could be for another bridge with this name
  Effects settled = house.bridge.tick(kNow + 3000);
  CHECK(settled.links == links_text({}));
  CHECK_EQ(payload_on(settled, kLinksTopic), "(nothing)");
}

TEST(bridge_publishes_its_copy_if_the_broker_lost_the_list) {
  House house;
  start(house.bridge, kNow);
  Effects settled = house.bridge.tick(kNow + 3000);
  CHECK_EQ(payload_on(settled, kLinksTopic), links_text({house.to("light", kToggle)}));
  CHECK(!settled.links);
}

TEST(bridge_that_replaces_another_one_goes_on_with_its_links) {
  House house;
  Bridge other(BridgeId({0x34, 0x85, 0x18, 0, 0, 1}, "bridge"), kBridgeEpoch, kBooted);
  for (const Device* d : {&house.button, &house.lamp}) {
    other.restore({d->mac, {d->key, d->description}});  // from the backup
  }
  start(other, kNow - 5000);
  other.on_mqtt_message(kLinksTopic, links_text({house.to("light", "ON")}), kNow - 5000);
  other.tick(kNow);
  house.bridge = std::move(other);
  house.press();
  house.from_lamp(house.lamp.hello(kListening));
  CHECK(house.obey() == light(true));
}

TEST(list_of_a_newer_version_stays_on_the_broker) {
  House house;
  start(house.bridge, kNow);
  Effects heard = house.bridge.on_mqtt_message(kLinksTopic, "e2m-links-9\n", kNow);
  CHECK(heard.refused == Error::BadVersion);
  CHECK_EQ(payload_on(house.bridge.tick(kNow + 3000), kLinksTopic), "(nothing)");
  house.press();
  CHECK(house.obey() == light(true));
}

TEST(bridge_that_gives_up_the_name_does_not_keep_the_links_of_the_other) {
  House house;
  Bridge second(Mac{0x34, 0x85, 0x18, 0xff, 0xff, 0xff}, kBridgeEpoch, kBooted);
  start(second, kNow);
  Effects heard =
      second.on_mqtt_message(kLinksTopic, links_text({house.to("light", "ON")}), kNow);
  CHECK(!heard.links);
  Effects gone = second.on_mqtt_message(kClaimTopic, claim_text({kBridge, true}), kNow);
  CHECK(gone.rename.has_value());
  CHECK(!gone.links);
}

// What the page learns, and what it can start

using Words = std::vector<std::string>;

TEST(bridge_says_what_a_link_did) {
  SensorHouse house({{"button", "press", "light", "ON+60"}});
  house.say(3, EnumIndex{0});
  CHECK(house.said() == Words{"ran"});
  CHECK(house.lamp_gets() == light(true));
  house.wait(kMinute);
  CHECK(house.said() == Words{"back"});
  CHECK(house.lamp_gets() == light(false));
  house.wait(kMinute);
  CHECK(house.said().empty());
}

TEST(bridge_says_that_a_light_does_not_listen) {
  SensorHouse house({{"button", "press", "light", "ON"}});
  house.wait_without_lamp(10 * kMinute);
  house.say(3, EnumIndex{0});
  CHECK(house.said() == Words{"waits"});
  // It is too late for the light when it is back
  house.wait_without_lamp(2 * kMinute);
  CHECK(house.lamp_gets().empty());
}

TEST(bridge_says_why_a_link_did_nothing) {
  SensorHouse house({{"button", "press", "light", kDarker}, {"button", "press", "nothing", "ON"}});
  house.light_is(false, house.now);
  house.say(3, EnumIndex{0});
  const std::string other = "246f28a1b2c3 " + mark_text(key_mark(house.button.key)) +
                            " button 246f28ffffff nothing ON press";
  CHECK(house.said() == (Words{"nothing", "UnknownEntity " + other}));

  house.bridge.on_mqtt_message("espnow2mqtt/246f28ffffff/set/e2m_forget", "PRESS", house.now);
  house.say(3, EnumIndex{0});
  CHECK(house.said() == (Words{"UnknownDevice", "UnknownDevice " + other}));
}

TEST(link_can_be_tried_without_its_button) {
  SensorHouse house({{"button", "press", "light", "ON+60"}});
  house.try_link();
  CHECK(house.said() == Words{"ran"});
  CHECK(house.lamp_gets() == light(true));
  // As after a press, the time starts again
  house.wait(kMinute / 2);
  house.try_link();
  CHECK(house.lamp_gets() == light(true));
  house.wait(kMinute / 2);
  CHECK(house.lamp_gets().empty());
  house.wait(kMinute / 2);
  CHECK(house.lamp_gets() == light(false));
  CHECK(house.said() == (Words{"ran", "back"}));

  // Only what is in the list
  house.try_link("246f28a1b2c3 0000000000000000 button 246f28ffffff light ON+60 press");
  house.try_link("ON");
  CHECK(house.said() ==
        (Words{"unknown 246f28a1b2c3 0000000000000000 button 246f28ffffff light ON+60 press",
               "unknown ON"}));
  CHECK(house.lamp_gets().empty());
}

TEST(tried_link_of_a_sensor_ends_as_if_the_sensor_said_so) {
  SensorHouse house({{"motion", "on", "light", "ON+60"}});
  house.motion(false);
  house.try_link();
  CHECK(house.lamp_gets() == light(true));
  house.wait(kMinute);
  CHECK(house.lamp_gets() == light(false));

  // While somebody is there, the sensor says when it is over
  house.motion(true);
  CHECK(house.lamp_gets() == light(true));
  house.try_link();
  house.lamp_gets();
  house.wait(3 * kMinute);
  CHECK(house.lamp_gets().empty());
  house.motion(false);
  house.wait(kMinute);
  CHECK(house.lamp_gets() == light(false));
}

TEST(tried_link_leaves_a_light_on_that_was_on) {
  SensorHouse house({{"button", "press", "light", "ON+60"}});
  house.light_is(true, house.now);
  house.try_link();
  CHECK(house.said() == Words{"ran"});
  house.lamp_gets();
  house.wait(3 * kMinute);
  CHECK(house.lamp_gets().empty());
}

TEST(bridge_without_mqtt_tries_nothing_and_says_nothing) {
  SensorHouse house({{"button", "press", "light", "ON"}});
  house.bridge.on_mqtt_disconnected();
  house.try_link();
  CHECK(house.said().empty());
  CHECK(house.lamp_gets().empty());
  // Without MQTT, the button still works, and nobody hears about it
  house.say(3, EnumIndex{0});
  CHECK(house.said().empty());
  CHECK(house.lamp_gets() == light(true));
}

// What has to be true when something starts a link

namespace {

using Row = std::array<const char*, 4>;

// The sensor house, whose lamp also has a light level sensor. "single" and all else is as there.
struct DarkHouse : SensorHouse {
  explicit DarkHouse(const std::string& only_if, Row row = {"motion", "on", "light", "ON+300"},
                     uint32_t expire_after_s = 0)
      : SensorHouse({}) {
    Description d;
    d.name = "Window";
    d.expire_after_s = expire_after_s;
    d.entities = {make_entity(1, EntityKind::Sensor, "lux", "Light level"),
                  make_entity(2, EntityKind::BinarySensor, "open", "Open"),
                  make_entity(3, EntityKind::Event, "button", "Button")};
    d.entities[2].options = {"press"};
    window.mac = {0x24, 0x6f, 0x28, 0xa1, 0xb2, 0xc5};
    window.set(d);
    bridge.restore({window.mac, {window.key, window.description}});
    own(bridge, window);
    use_only_if({{row, only_if}});
  }

  void use_only_if(const std::vector<std::pair<Row, std::string>>& links) {
    std::vector<ControlLink> list;
    for (const auto& [row, only_if] : links) {
      const auto& [trigger, when, control, command] = row;
      list.push_back({button.mac, key_mark(button.key), trigger, when, lamp.mac, control, command,
                      only_if});
    }
    saved = links_text(list);
    heard = bridge.on_mqtt_message(kLinksTopic, saved, now);
  }

  Effects window_says(uint8_t entity, const Value& value) {
    return exchange(
        bridge, window, [&] { return window.report(Report{{{entity, value}}}); }, now);
  }
  void lux(float level) { CHECK(!window_says(1, level).refused); }
  void press() { say(3, EnumIndex{0}); }
  // Somebody comes and goes.
  void pass() {
    motion(true);
    motion(false);
  }

  Device window = other_device();
  Effects heard;
};

const std::string kDark = "246f28a1b2c5 lux below 40";

}  // namespace

TEST(only_if_reads_what_makes_sense) {
  CHECK(parse_only_if(kDark)->kind == OnlyIf::Kind::Below);
  CHECK(parse_only_if("246f28a1b2c5 lux above -1.5")->limit == -1.5f);
  CHECK(parse_only_if("246f28a1b2c5 lamp off")->kind == OnlyIf::Kind::Off);
  CHECK(parse_only_if("time 22:00 06:30")->until == 6 * 60 + 30);
  for (const char* wrong :
       {"", "on", "246f28a1b2c5 lux", "246f28a1b2c5 lux below", "246f28a1b2c5 lux below x",
        "246f28a1b2c5 lux below nan", "246f28a1b2c5 lux near 4", "246f28a1b2c5 lux below 40 30",
        "246f28a1b2c5 lamp On", "nobody lamp on", "time", "time 22:00", "time 22:00 24:00",
        "time 22:60 06:00", "time 2:00 06:00", "time 22:00 22:00", "time 22:00 06:00 1",
        "time -1:00 06:00", "away"}) {
    CHECK(!parse_only_if(wrong));
  }
}

TEST(line_with_only_if_reads_back) {
  House house;
  ControlLink link = house.to("light", "ON+300");
  link.when = "long press";
  link.only_if = kDark;
  const std::string line = link_line(link);
  CHECK_EQ(line.substr(line.size() - 41), "long press | if 246f28a1b2c5 lux below 40");
  CHECK(parse_link(line) == link);

  // An unknown one is a part of what starts it, so nothing does
  std::optional<ControlLink> newer = parse_link(line + " and more");
  CHECK_EQ(newer->when, "long press | if " + kDark + " and more");
  CHECK(newer->only_if.empty());
  CHECK_EQ(link_line(*newer), line + " and more");
}

TEST(only_if_of_a_newer_version_never_runs) {
  DarkHouse house(kDark);
  std::vector<ControlLink> links;
  for (const auto& [trigger, when] : {std::pair{"motion", "on"}, std::pair{"button", "press"},
                                      std::pair{"humidity", "above 60 57"}}) {
    links.push_back({house.button.mac, key_mark(house.button.key), trigger,
                     std::string(when) + " | if away", house.lamp.mac, "light", "ON+300"});
  }
  house.bridge.on_mqtt_message(kLinksTopic, links_text(links), house.now);
  house.pass();
  house.motion(true);
  house.press();
  house.humidity(50);
  house.humidity(70);
  CHECK(house.lamp_gets().empty());
}

TEST(light_follows_the_motion_only_in_the_dark) {
  DarkHouse house(kDark);
  house.lux(500);
  house.pass();
  CHECK(house.lamp_gets().empty());
  CHECK(house.said() == Words{"unmet"});
  house.lux(40);
  house.pass();
  CHECK(house.lamp_gets().empty());
  house.lux(39.5f);
  CHECK(house.lamp_gets().empty());  // the sensor starts nothing by itself
  house.said();
  house.pass();
  CHECK(house.lamp_gets() == light(true));
  CHECK(house.said() == Words{"ran"});
  house.wait(5 * kMinute);
  CHECK(house.lamp_gets() == light(false));
}

TEST(light_that_makes_it_bright_stays_on_for_who_is_still_there) {
  DarkHouse house(kDark);
  house.lux(5);
  house.pass();
  CHECK(house.lamp_gets() == light(true));
  house.lux(300);  // from the lamp
  house.wait(4 * kMinute);
  house.pass();
  CHECK(house.lamp_gets() == light(true));
  house.wait(4 * kMinute);
  CHECK(house.lamp_gets().empty());
  house.wait(kMinute);
  CHECK(house.lamp_gets() == light(false));
  // It is off, so the next one has to look again
  CHECK(house.lamp_gets().empty());
  house.wait(10 * 1000);
  house.pass();
  CHECK(house.lamp_gets().empty());
}

TEST(light_of_two_links_with_the_same_only_if_goes_off_after_the_last_one) {
  DarkHouse house(kDark);
  house.use_only_if({{{"motion", "on", "light", "ON+300"}, kDark},
                     {{"button", "press", "light", "ON+300"}, kDark},
                     {{"humidity", "above 60 57", "light", "ON+300"}, "time 01:00 02:00"}});
  house.bridge.on_mqtt_message("espnow2mqtt/bridge/set/time", "1767009600 0", house.now);
  house.humidity(50);
  house.lux(5);
  house.pass();
  CHECK(house.lamp_gets() == light(true));
  house.lux(300);
  house.wait(4 * kMinute);
  house.press();
  CHECK(house.lamp_gets() == light(true));
  house.wait(4 * kMinute);
  CHECK(house.lamp_gets().empty());
  // That it is on in the dark is nothing to one for the night
  house.said();
  house.humidity(70);
  CHECK_EQ(house.said().size(), size_t{1});
  house.wait(kMinute);
  CHECK(house.lamp_gets() == light(false));
}

TEST(press_turns_a_light_off_that_made_it_bright) {
  DarkHouse house(kDark, {"button", "press", "light", "TOGGLE+300"});
  house.lux(5);
  house.press();
  CHECK(house.lamp_gets() == light(true));
  house.lux(300);
  house.press();
  CHECK(house.lamp_gets() == light(false));
  CHECK(house.lamp_gets().empty());
  house.wait(10 * 1000);
  house.press();
  CHECK(house.lamp_gets().empty());
}

TEST(link_looks_if_something_is_on) {
  DarkHouse house("246f28ffffff relay on", {"button", "press", "light", "ON"});
  auto relay_is = [&](bool on) {
    exchange(house.bridge, house.lamp, [&] { return house.lamp.report(Report{{{2, on}}}); },
             house.now);
  };
  relay_is(false);
  house.press();
  CHECK(house.lamp_gets().empty());
  relay_is(true);
  house.press();
  CHECK(house.lamp_gets() == light(true));

  house.use_only_if({{{"button", "press", "light", "ON"}, "246f28a1b2c5 open off"}});
  house.window_says(2, true);
  house.press();
  CHECK(house.lamp_gets().empty());
  house.window_says(2, false);
  house.press();
  CHECK(house.lamp_gets() == light(true));
}

TEST(links_of_one_press_look_before_any_of_them_runs) {
  DarkHouse house(kDark);
  const std::string lamp = "246f28ffffff light ";
  house.use_only_if({{{"button", "press", "light", "ON"}, lamp + "off"},
                     {{"button", "press", "light", "OFF"}, lamp + "on"}});
  house.light_is(false, house.now);
  house.press();
  CHECK(house.lamp_gets() == light(true));
  house.press();
  CHECK(house.lamp_gets() == light(false));
}

TEST(link_runs_if_nobody_knows) {
  DarkHouse house(kDark, {"button", "press", "light", "ON"}, 600);
  house.press();
  CHECK(house.lamp_gets() == light(true));
  house.lux(500);
  house.press();
  CHECK(house.lamp_gets().empty());
  // Its sensor is broken
  house.window_says(1, Unknown{});
  house.press();
  CHECK(house.lamp_gets() == light(true));
  house.window_says(1, NAN);
  house.press();
  CHECK(house.lamp_gets() == light(true));
  // The battery of the sensor is empty
  house.lux(500);
  house.press();
  CHECK(house.lamp_gets().empty());
  house.wait(30 * kMinute);
  house.press();
  CHECK(house.lamp_gets() == light(true));
}

TEST(link_does_nothing_without_the_device_that_it_looks_at) {
  DarkHouse house(kDark, {"button", "press", "light", "ON"});
  house.use_only_if({{{"button", "press", "light", "ON"}, "246f28a1b2c5 lux on"}});
  house.press();
  CHECK(house.said() == Words{"unchecked"});
  house.use_only_if({{{"button", "press", "light", "ON"}, kDark}});
  house.bridge.on_mqtt_message("espnow2mqtt/246f28a1b2c5/set/e2m_forget", "PRESS", house.now);
  house.press();
  CHECK(house.said() == Words{"unchecked"});
  CHECK(house.lamp_gets().empty());
}

TEST(new_link_knows_the_last_value) {
  DarkHouse house("time 22:00 06:00", {"button", "press", "light", "ON"});
  house.lux(500);
  house.use_only_if({{{"button", "press", "light", "ON"}, kDark}});
  CHECK(house.heard.subscribe.empty());
  house.press();
  CHECK(house.lamp_gets().empty());
}

TEST(link_knows_from_the_broker_after_a_restart) {
  DarkHouse house(kDark, {"button", "press", "light", "ON"});
  const std::string kLux = "espnow2mqtt/246f28a1b2c5/state/lux";
  auto restart = [&] {
    Bridge fresh(kBridge, house.bridge_epoch += kEpochBlock, house.now);
    for (const Device* d : {&house.button, &house.lamp, &house.window}) {
      fresh.restore({d->mac, {d->key, d->description}});
    }
    fresh.restore_links(house.saved);
    house.bridge = std::move(fresh);
    house.now += 5000;
    const Effects connected = connect(house.bridge, house.now + 5000);
    house.now += 5000;
    CHECK_EQ(std::count(connected.subscribe.begin(), connected.subscribe.end(), kLux), 1);
    for (const Device* d : {&house.button, &house.lamp, &house.window}) own(house.bridge, *d);
    house.applied.reset();
    house.lamp_says_hello();
  };
  restart();
  Effects heard = house.bridge.on_mqtt_message(kLux, "500", house.now);
  CHECK(heard.unsubscribe == std::vector<std::string>{kLux});
  house.press();
  CHECK(house.lamp_gets().empty());
  // What the sensor says itself is newer
  restart();
  house.lux(500);
  house.bridge.on_mqtt_message(kLux, "3", house.now);
  house.press();
  CHECK(house.lamp_gets().empty());
  restart();
  house.bridge.on_mqtt_message(kLux, "unknown", house.now);
  house.press();
  CHECK(house.lamp_gets() == light(true));
}

TEST(link_looks_at_the_clock_on_the_wall) {
  DarkHouse house("time 22:00 06:00", {"button", "press", "light", "ON"});
  auto runs_at = [&](const std::string& time) {
    CHECK(!house.bridge.on_mqtt_message("espnow2mqtt/bridge/set/time", time, house.now).refused);
    house.press();
    return !house.lamp_gets().empty();
  };
  // Without a clock, or if nobody has said how it differs from UTC
  house.press();
  CHECK(house.lamp_gets() == light(true));
  CHECK(runs_at("1767009600"));  // 12:00 in UTC
  CHECK(!runs_at("1767009600 3600"));
  CHECK(!runs_at("1767009600"));  // the difference stays
  CHECK(!runs_at("1767041999 3600"));
  CHECK(runs_at("1767042000 3600"));
  CHECK(runs_at("1767070799 3600"));
  CHECK(!runs_at("1767070800 3600"));
  CHECK(runs_at("1767009600 -25200"));  // 05:00
  CHECK(!runs_at("1767009600 -21600"));
  // 05:30, or 06:30 after the clocks went forward
  CHECK(runs_at("1774758600 3600"));
  CHECK(!runs_at("1774758600 3600 1774746000 7200"));
  CHECK(runs_at("1774758600 3600 1774758601 7200"));

  for (const char* wrong : {"1767009600 x", "1767009600 86400", "1767009600 3600 5",
                            "1767009600 3600 1774746000 x", "1767009600 3600 1774746000 7200 1"}) {
    CHECK(house.bridge.on_mqtt_message("espnow2mqtt/bridge/set/time", wrong, house.now).refused ==
          Error::BadValue);
  }
}

TEST(clock_goes_on_while_home_assistant_is_off) {
  DarkHouse house("time 09:00 12:00", {"button", "press", "light", "ON"});
  house.bridge.on_mqtt_message("espnow2mqtt/bridge/set/time", "1767009540 0", house.now);
  house.press();
  CHECK(house.lamp_gets() == light(true));
  house.bridge.on_mqtt_disconnected();
  house.wait(kMinute);
  house.press();
  CHECK(house.lamp_gets().empty());
}

TEST(light_level_counts_while_mqtt_is_away) {
  DarkHouse house(kDark, {"button", "press", "light", "ON"}, 3600);
  house.lux(500);
  house.bridge.on_mqtt_disconnected();
  house.press();
  CHECK(house.lamp_gets().empty());
  house.lux(5);
  house.press();
  CHECK(house.lamp_gets() == light(true));
}

TEST(old_light_level_does_not_count) {
  DarkHouse house(kDark, {"button", "press", "light", "ON"});
  house.lux(500);
  const Bytes held_back = house.window.report(Report{{{1, 5.0f}}});
  const Bytes same_side = house.window.report(Report{{{1, 400.0f}}});
  house.now += kMinute;
  auto receive_window = [&](const Bytes& frame) {
    return house.bridge.receive(frame, {house.window.mac, -50}, house.now).refused;
  };
  CHECK(receive_window(held_back) == Error::OtherEpoch);
  house.press();
  CHECK(house.lamp_gets().empty());
  CHECK(!receive_window(same_side));
}

TEST(tried_link_looks_too) {
  DarkHouse house(kDark);
  house.lux(500);
  house.try_link();
  CHECK(house.said() == Words{"unmet"});
  CHECK(house.lamp_gets().empty());
  house.lux(5);
  house.try_link();
  CHECK(house.said() == Words{"ran"});
  CHECK(house.lamp_gets() == light(true));
  house.wait(5 * kMinute);
  CHECK(house.lamp_gets() == light(false));
}
