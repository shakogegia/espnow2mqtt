#include "bridge_rig.h"
#include "espnow2mqtt/links.h"

using namespace e2m;
using namespace rig;

namespace {

const std::string kLinksTopic = "espnow2mqtt/bridge/links";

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
                make_entity(8, EntityKind::Siren, "chime", "Chime")};
  d.entities[0].attributes = {{Attr::Brightness}};
  d.entities[2].attributes = {{Attr::Motion}};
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
  with_sensor.entities.push_back(make_entity(9, EntityKind::Sensor, "power", "Power"));
  house.lamp.set(with_sensor);
  for (const Bytes& frame : house.lamp.describe()) house.from_lamp(frame);
  house.bridge.on_mqtt_disconnected();

  // The event without a link is for Home Assistant
  CHECK(receive(house.bridge, house.event(1)).refused == Error::Offline);
  CHECK(house.from_lamp(house.lamp.report(Report{{{9, 5.0f}}})).refused == Error::Offline);
  const Call call{"light.turn_on", "light.desk", {}};
  CHECK(receive(house.bridge, house.button.frame(PacketType::Call, call)).refused ==
        Error::Offline);
  CHECK(!house.light_is(true).refused);

  house.link({});  // comes too late, the connection is gone
  CHECK(!house.press().refused);
}

TEST(device_without_a_link_gets_no_answer_without_mqtt) {
  House house;
  house.link({});
  house.bridge.on_mqtt_disconnected();
  CHECK(house.press().refused == Error::Offline);
  CHECK(house.from_lamp(house.lamp.hello(kListening)).refused == Error::Offline);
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
  second.event_type = "long press";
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
