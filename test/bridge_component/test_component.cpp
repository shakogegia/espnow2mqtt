// Tests of the ESPHome component in a simulated world. E2M_TRACE=1 prints the component's log. With E2M_USB=1, the bridge
// has a USB cable instead of Wi-Fi, and with E2M_ETHERNET=1 a network cable.

#include "../host/signer.h"
#include "espnow2mqtt/firmware.h"
#include "world.h"

namespace {

const bool OVER_USB = World::over_usb = getenv("E2M_USB") != nullptr;
const bool OVER_ETHERNET = World::over_ethernet = getenv("E2M_ETHERNET") != nullptr;

size_t count_published(const std::string &topic, const std::string &payload) {
  return std::count_if(chip.published.begin(), chip.published.end(), [&](const Chip::Message &message) {
    return message.topic == topic && message.payload == payload;
  });
}

size_t count_log(const std::string &part) {
  return std::count_if(chip.log.begin(), chip.log.end(),
                       [&](const std::string &line) { return line.find(part) != std::string::npos; });
}

size_t count_notices(const Node &node, Notice notice) {
  return std::count(node.notices.begin(), node.notices.end(), notice);
}

// A value goes from the device to Home Assistant, and a command comes back.
bool is_useful(World &world, Node &node) {
  static float number = 100;
  number++;
  const std::string state = std::to_string(static_cast<int>(number));
  if (!node.session->set_value(LEVEL, number).ok() ||
      !world.run_until([&] { return count_published(node.topic("state/level"), state) == 1; }, 10000)) {
    return false;
  }
  world.run_until([&] { return world.works(node); }, 10000);
  node.commands.clear();
  world.from_home(node.topic("set/relay"), "ON");
  world.run(500);
  if (!node.config.listening)
    node.session->poll();
  // After a restart, the bridge learns only from the next Hello that a device listens. It comes every 50 s.
  world.run_until([&] { return !node.commands.empty(); }, 55 * 1000);
  world.run(5000);
  return node.commands.size() == 1 && node.commands[0].entity_id == RELAY && node.commands[0].value == Value(true);
}

}  // namespace

// Pairing

TEST(pairs_with_a_code_from_home_assistant_and_survives_a_restart) {
  World world;
  Node &node = world.node();
  node.config.pairing_code = CODE;
  node.session.emplace(std::move(*DeviceSession::boot(node.config, node.flash)));
  world.press_pair(node, true);
  CHECK(world.run_until([&] { return world.works(node); }, 20000));
  CHECK(count_notices(node, Notice::Paired) == 1);
  CHECK(chip.retained[STATE].find("\"permit_join\":\"OFF\"") != std::string::npos);
  CHECK(is_useful(world, node));

  world.start();
  CHECK(world.run_until([&] { return listens_to(chip.client_topics, node.topic("set/relay")); }, 1000));
  world.run(3500);
  CHECK(is_useful(world, node));
  CHECK(count_notices(node, Notice::Paired) == 1);
}

TEST(a_power_cut_at_any_moment_of_a_pairing_is_harmless) {
  int cuts = 0;
  for (int moment = 0;; moment++) {
    World world;
    Node &node = world.node();
    world.press_pair(node);
    chip.cut_after = moment;
    world.run_until([&] { return world.works(node) && world.restarts > 0; }, 10000);
    const bool was_cut = world.restarts > 0;
    chip.cut_after = -1;
    // Nobody could remove a device from Home Assistant that the bridge does not know
    CHECK(chip.retained.count(node.discovery()) <= chip.flash.count(node.record()));
    // After the cut, the pairing went through or it did not. Then the user tries again.
    if (!world.run_until([&] { return world.works(node); }, 65000) && !world.pair(node)) {
      // The bridge has the device, which doesn't know that. Then the user reads what to do.
      CHECK(chip.retained[STATE].find("press its Forget device button first") != std::string::npos);
      world.forget(node);
      CHECK(world.pair(node));
    }
    CHECK(is_useful(world, node));
    if (!was_cut)
      break;
    cuts++;
  }
  CHECK(cuts > 10);
}

TEST(only_a_forgotten_device_can_get_a_new_key) {
  World world;
  Node &node = world.node();
  REQUIRE(world.pair(node));
  const Bytes old = chip.flash[node.record()];
  node.flash = DeviceFlash{};
  node.session.emplace(std::move(*DeviceSession::boot(node.config, node.flash)));
  CHECK(!world.pair(node));
  CHECK(chip.flash[node.record()] == old);
  world.forget(node);
  REQUIRE(world.pair(node));
  CHECK(chip.flash[node.record()] != old);
  world.start();
  world.run(3500);
  CHECK(is_useful(world, node));
}

TEST(a_retained_permit_join_opens_nothing) {
  World world;
  world.from_home(PERMIT_JOIN, "ON", true);
  world.run(100);
  world.from_home(PERMIT_JOIN, "OFF");
  world.run(100);
  CHECK(chip.retained.count(PERMIT_JOIN) == 1);

  auto is_open = [] { return chip.retained[STATE].find("\"permit_join\":\"ON\"") != std::string::npos; };
  chip.broker_up = false;
  world.run(100);
  chip.broker_up = true;
  CHECK(!world.run_until(is_open, 4000));
  chip.retained[PERMIT_JOIN] = "ON";
  world.start();
  CHECK(!world.run_until(is_open, 4000));
  CHECK(chip.retained.count(PERMIT_JOIN) == 0);

  world.from_home(PERMIT_JOIN, "ON");
  CHECK(world.run_until(is_open, 1000));
}

TEST(a_retained_forget_does_not_undo_every_pairing) {
  World world;
  Node &node = world.node();
  world.from_home(node.topic("set/e2m_forget"), "PRESS", true);
  REQUIRE(world.pair(node));
  world.run(1000);
  CHECK(world.works(node));
  CHECK(is_useful(world, node));
}

// Commands, states and events

TEST(a_command_applies_once_even_if_answers_get_lost) {
  for (bool listening : {true, false}) {
    World world(1, listening);
    Node &node = world.node();
    REQUIRE(world.pair(node));
    int frames = 0;
    world.loses_answer = [&](const Node &) { return ++frames % 3 != 0; };
    for (int i = 0; i < 10; i++) {
      world.from_home(node.topic("set/relay"), i % 2 == 0 ? "ON" : "OFF");
      world.run(200);
      if (!listening)
        node.session->poll();
      world.run(8000);
    }
    REQUIRE(node.commands.size() == 10);
    for (int i = 0; i < 10; i++)
      CHECK(node.commands[i].value == Value(i % 2 == 0));
  }
}

TEST(a_setting_waits_in_flash_until_the_device_has_it) {
  World world(1, false);
  Node &node = world.node();
  REQUIRE(world.pair(node));
  world.from_home(node.topic("set/interval"), "10");
  world.run(100);
  world.from_home(node.topic("set/interval"), "20");
  world.run(100);
  CHECK_EQ(chip.flash.count(node.waiting()), 1u);

  world.start();
  world.run(3500);
  CHECK(node.commands.empty());
  node.session->poll();
  world.run(8000);
  CHECK(node.commands == (std::vector<ReportItem>{{INTERVAL, 20.0f}}));
  CHECK_EQ(chip.flash.count(node.waiting()), 0u);

  world.start();
  world.run(3500);
  node.session->poll();
  world.run(8000);
  CHECK_EQ(node.commands.size(), 1u);
}

TEST(a_setting_that_can_not_be_saved_brings_no_old_one_back) {
  World world(1, false);
  Node &node = world.node();
  REQUIRE(world.pair(node));
  world.from_home(node.topic("set/interval"), "10");
  world.run(100);
  chip.flash_entries = chip.used_entries() + 10;
  world.from_home(node.topic("set/interval"), "20");
  world.run(100);
  CHECK_EQ(chip.flash.count(node.waiting()), 0u);
  CHECK_EQ(count_log("Can't save the settings"), 1u);
  // The device still gets it while the bridge runs
  node.session->poll();
  world.run(8000);
  CHECK(node.commands == (std::vector<ReportItem>{{INTERVAL, 20.0f}}));
  CHECK_EQ(world.restarts, 0);
}

TEST(a_forgotten_device_takes_its_settings_along) {
  World world(1, false);
  Node &node = world.node();
  REQUIRE(world.pair(node));
  world.from_home(node.topic("set/interval"), "10");
  world.run(100);
  world.from_home(node.topic("set/e2m_forget"), "PRESS");
  world.run(200);
  CHECK_EQ(chip.flash.count(node.waiting()), 0u);
}

TEST(an_event_and_a_call_reach_mqtt_once) {
  World world;
  Node &node = world.node();
  REQUIRE(world.pair(node));
  int frames = 0;
  world.loses_answer = [&](const Node &) { return ++frames % 2 != 0; };
  CHECK(node.session->add_event(BUTTON, 0).ok());
  CHECK(node.session->add_call(Call{"light.toggle", "light.desk", ""}).ok());
  CHECK(world.run_until([&] { return node.session->idle(); }, 10000));
  CHECK_EQ(count_published(node.topic("event/button"), R"({"event_type":"press"})"), 1u);
  const Message call = call_message(node.config.mac, Call{"light.toggle", "light.desk", ""});
  CHECK_EQ(count_published(call.topic, call.payload), 1u);
}

TEST(a_slow_or_broken_connection_repeats_no_event_and_no_call) {
  const Call toggle{"light.toggle", "light.desk", ""};
  for (bool Chip::*trouble : {&Chip::confirms_late, &Chip::connection_breaks, &Chip::connection_dead}) {
    if (OVER_USB && trouble != &Chip::connection_dead)
      continue;  // the computer has every message once
    for (const bool is_call : {false, true}) {
      World world;
      Node &node = world.node();
      REQUIRE(world.pair(node));
      CHECK(is_useful(world, node));  // and nothing else is on its way
      const Message message = is_call ? call_message(node.config.mac, toggle)
                                      : Message{node.topic("event/button"), R"({"event_type":"press"})"};
      CHECK((is_call ? node.session->add_call(toggle) : node.session->add_event(BUTTON, 0)).ok());
      chip.*trouble = true;
      world.run(500);
      CHECK_EQ(node.session->idle(), trouble != &Chip::connection_breaks);  // it waits for an answer
      chip.connection_dead = false;
      chip.broker_up = false;
      world.run(1000);
      chip.broker_up = true;
      world.run(5000);
      // Nobody can know that the dead connection lost it
      CHECK_EQ(count_published(message.topic, message.payload), trouble == &Chip::connection_dead ? 0u : 1u);
    }
  }
}

TEST(the_newest_value_wins_after_a_dead_connection) {
  World world;
  Node &node = world.node();
  REQUIRE(world.pair(node));
  CHECK(is_useful(world, node));
  chip.connection_dead = true;
  for (int value : {7, 8}) {
    CHECK(node.session->set_value(LEVEL, value).ok());
    world.run(500);
    CHECK(node.session->idle());
  }
  world.run(20 * 1000);
  chip.connection_dead = false;
  chip.broker_up = false;
  world.run(10 * 60 * 1000);
  chip.published.clear();
  chip.broker_up = true;
  world.run(5000);
  CHECK_EQ(chip.retained[node.topic("state/level")], std::string("8"));
  CHECK_EQ(count_published(node.topic("state/level"), "7"), 0u);
  CHECK_EQ(count_published(node.topic("state/level"), "8"), 1u);

  // The broker surely has it by now
  world.run(60 * 1000);
  chip.published.clear();
  chip.broker_up = false;
  world.run(1000);
  chip.broker_up = true;
  world.run(5000);
  CHECK_EQ(count_published(node.topic("state/level"), "8"), 0u);
}

TEST(a_power_cut_at_any_moment_of_an_event_is_never_silent) {
  int answered = 0, given_up = 0;
  for (int moment = 0;; moment++) {
    World world;
    Node &node = world.node();
    REQUIRE(world.pair(node));
    chip.cut_after = moment;
    CHECK(node.session->add_event(BUTTON, 0).ok());
    world.run_until([&] { return node.session->idle(); }, 10000);
    const size_t events = count_published(node.topic("event/button"), R"({"event_type":"press"})");
    if (count_notices(node, Notice::GaveUp) == 0) {
      if (!OVER_USB)  // on a cable, it takes a few milliseconds more
        CHECK_EQ(events, 1u);
      answered++;
    } else {
      CHECK(events <= 1);
      given_up++;
    }
    if (world.restarts == 0)
      break;
  }
  CHECK(answered > 0 && given_up > 0);
}

TEST(a_watched_state_arrives_and_follows_changes) {
  World world;
  Node &node = world.node();
  REQUIRE(world.pair(node));
  const std::string topic = "statestream/light/desk/state";
  world.from_home(topic, "on", true);
  CHECK(node.session->watch({"light.desk"}).ok());
  auto &values = node.states["light.desk"];
  auto shows = [&](const char *value) {
    return world.run_until([&] { return !values.empty() && values.back() == value; }, 5000);
  };
  CHECK(shows("on"));
  world.from_home(topic, "off", true);
  CHECK(shows("off"));

  // The broker sends what changed meanwhile
  chip.broker_up = false;
  world.run(1000);
  world.from_home(topic, "unavailable", true);
  chip.broker_up = true;
  CHECK(shows("unavailable"));
}

// Forget

TEST(forget_removes_the_device_everywhere) {
  World world;
  Node &node = world.node();
  REQUIRE(world.pair(node));
  auto keeps_values = [&] {
    return std::any_of(chip.retained.begin(), chip.retained.end(),
                       [&](const auto &retained) { return retained.first.starts_with(node.topic("state/")); });
  };
  CHECK(is_useful(world, node));
  CHECK(keeps_values());
  world.from_home(node.topic("set/e2m_forget"), "PRESS");
  world.run(200);
  auto is_gone = [&] {
    return chip.retained.count(node.discovery()) == 0 && !keeps_values() && chip.flash.count(node.record()) == 0 &&
           chip.retained.count(node.topic("watch")) == 0 &&
           !listens_to(chip.client_topics, node.topic("set/relay")) &&
           !listens_to(chip.client_topics, node.topic("set/e2m_forget"));
  };
  CHECK(is_gone());
  CHECK(!node.session->paired());
  world.start();
  world.run(3500);
  chip.published.clear();
  world.run(10000);
  CHECK(is_gone());
  CHECK(std::none_of(chip.published.begin(), chip.published.end(),
                     [&](const Chip::Message &message) { return message.topic.starts_with(node.topic("")); }));
  CHECK(world.pair(node));
}

TEST(a_failed_erase_keeps_the_device_until_the_next_forget) {
  World world;
  Node &node = world.node();
  REQUIRE(world.pair(node));
  chip.write_fails = [&](const std::string &key) { return key == node.record(); };
  world.from_home(node.topic("set/e2m_forget"), "PRESS");
  world.run(3500);
  CHECK_EQ(world.restarts, 1);
  CHECK(chip.retained.count(node.discovery()) == 1);
  CHECK(is_useful(world, node));

  chip.write_fails = [](const std::string &) { return false; };
  world.from_home(node.topic("set/e2m_forget"), "PRESS");
  world.run(200);
  CHECK(chip.retained.count(node.discovery()) == 0);
  CHECK_EQ(world.restarts, 1);
}

// MQTT comes and goes

TEST(an_event_waits_for_the_broker) {
  World world;
  Node &node = world.node();
  REQUIRE(world.pair(node));
  chip.retained.clear();  // the broker restarted without its database
  chip.broker_up = false;
  world.run(100);
  CHECK(node.session->add_event(BUTTON, 0).ok());
  world.run(1000);
  CHECK(!node.session->idle());
  chip.broker_up = true;
  CHECK(world.run_until([&] { return node.session->idle(); }, 5000));
  world.run(500);
  CHECK_EQ(count_notices(node, Notice::GaveUp), 0u);
  CHECK_EQ(count_published(node.topic("event/button"), R"({"event_type":"press"})"), 1u);
  CHECK(chip.retained.count(node.discovery()) == 1);
  CHECK(is_useful(world, node));
}

// The button of the first node sets the relay of the second one
std::string link_nodes(World &world, const char *command = kToggle) {
  const Node &from = world.node(0), &to = world.node(1);
  return links_text(
      {{from.config.mac, key_mark(from.flash.key), "button", "press", to.config.mac, "relay", command}});
}

// Presses the button. If the relay turns within a second, the device reports it.
std::optional<bool> press(World &world) {
  Node &relay = world.node(1);
  relay.commands.clear();
  CHECK(world.node(0).session->add_event(BUTTON, 0).ok());
  if (!world.run_until([&] { return !relay.commands.empty(); }, 1000))
    return std::nullopt;
  CHECK(relay.commands[0].entity_id == RELAY);
  CHECK(relay.session->set_value(RELAY, relay.commands[0].value).ok());
  world.run(1000);
  CHECK_EQ(relay.commands.size(), 1u);
  return std::get<bool>(relay.commands[0].value);
}

TEST(a_link_works_with_and_without_the_broker) {
  World world(2);
  REQUIRE(world.pair(world.node(0)));
  REQUIRE(world.pair(world.node(1)));
  world.from_home(LINKS, link_nodes(world), true);
  world.run(1000);
  CHECK(press(world) == true);
  const std::string event = world.node(0).topic("event/button");
  CHECK_EQ(count_published(event, R"({"event_type":"press"})"), 1u);

  chip.broker_up = false;
  world.run(60 * 1000);
  CHECK(press(world) == false);
  CHECK(press(world) == true);
  CHECK_EQ(count_notices(world.node(0), Notice::GaveUp), 0u);
  CHECK_EQ(count_notices(world.node(1), Notice::GaveUp), 0u);
  CHECK_EQ(chip.retained[world.node(1).topic("state/relay")], "ON");  // from before
  CHECK(press(world) == false);

  chip.broker_up = true;
  world.run(10 * 1000);
  CHECK_EQ(chip.retained[world.node(1).topic("state/relay")], "OFF");
  CHECK_EQ(count_published(event, R"({"event_type":"press"})"), 1u);
  CHECK(is_useful(world, world.node(0)));
}

TEST(a_link_works_after_a_power_cut_while_the_broker_is_still_away) {
  World world(2);
  REQUIRE(world.pair(world.node(0)));
  REQUIRE(world.pair(world.node(1)));
  world.from_home(LINKS, link_nodes(world), true);
  world.run(1000);
  chip.broker_up = false;
  world.start();
  world.run(60 * 1000);  // until the next Hello of the relay
  CHECK(press(world) == true);
  CHECK(press(world) == false);

  // The broker comes back without its database
  chip.retained.clear();
  chip.broker_up = true;
  world.run(10 * 1000);
  CHECK_EQ(chip.retained[LINKS], link_nodes(world));

  // Somebody removed the link while the bridge was off
  chip.retained[LINKS] = links_text({});
  world.start();
  world.run(60 * 1000);
  CHECK(!press(world));
  CHECK_EQ(chip.retained[LINKS], links_text({}));
}

TEST(a_light_goes_off_again_after_a_power_cut_of_the_bridge) {
  World world(2);
  REQUIRE(world.pair(world.node(0)));
  REQUIRE(world.pair(world.node(1)));
  world.from_home(LINKS, link_nodes(world, "ON+120"), true);
  world.run(1000);
  CHECK(press(world) == true);
  Node &relay = world.node(1);
  relay.commands.clear();
  chip.broker_up = false;
  world.start();
  world.run(110 * 1000);
  CHECK(relay.commands.empty());
  CHECK(world.run_until([&] { return !relay.commands.empty(); }, 20 * 1000));
  CHECK(relay.commands[0].value == Value(false));

  // Once the relay has confirmed it, the next start has nothing to do
  world.run(1000);
  relay.commands.clear();
  world.start();
  world.run(150 * 1000);
  CHECK(relay.commands.empty());
}

// Most devices measure something too, and those values are of no use when they are late
TEST(a_link_works_every_time_while_home_assistant_is_away) {
  World world(2);
  for (size_t i = 0; i < 2; i++) {
    Node &node = world.node(i);
    node.config.description.expire_after_s = 300;
    node.session.emplace(std::move(*DeviceSession::boot(node.config, node.flash)));
    REQUIRE(world.pair(node));
  }
  world.from_home(LINKS, link_nodes(world), true);
  world.run(1000);
  chip.cable = false;
  chip.broker_up = false;
  world.run(20 * 1000);
  int worked = 0;
  for (int i = 0; i < 20; i++) {
    for (size_t n = 0; n < 2; n++)
      CHECK(world.node(n).session->set_value(LEVEL, float(100 + i)).ok());
    world.run(700 * i);
    // It can have asked just before, and then waits a second
    Node &light = world.node(1);
    light.commands.clear();
    CHECK(world.node(0).session->add_event(BUTTON, 0).ok());
    worked += world.run_until([&] { return !light.commands.empty(); }, 1500);
  }
  CHECK_EQ(worked, 20);

  // The devices still have the values of that time
  chip.cable = true;
  chip.broker_up = true;
  world.run(20 * 1000);
  for (size_t n = 0; n < 2; n++) {
    CHECK_EQ(count_published(world.node(n).topic("state/level"), "119"), 1u);
    CHECK(is_useful(world, world.node(n)));
  }
}

TEST(a_bridge_with_links_does_not_restart_while_the_broker_is_away) {
  if (OVER_USB)
    return;  // the computer has the client
  constexpr uint32_t MINUTE = 60 * 1000;
  World world(2);
  REQUIRE(world.pair(world.node(0)));
  REQUIRE(world.pair(world.node(1)));
  chip.broker_up = false;
  world.run(16 * MINUTE);
  CHECK_EQ(world.restarts, 1);  // without a link, it may help and costs nothing
  chip.broker_up = true;
  world.run(MINUTE);

  world.from_home(LINKS, link_nodes(world), true);
  world.run(1000);
  chip.broker_up = false;
  world.run(MINUTE);
  CHECK(press(world) == true);
  world.run(60 * MINUTE);
  CHECK_EQ(world.restarts, 1);
  CHECK(press(world) == false);
  chip.broker_up = true;
  world.run(MINUTE);
  CHECK_EQ(chip.retained[world.node(1).topic("state/relay")], "OFF");

  chip.broker_up = false;
  world.start();  // it knows the links from its flash
  world.run(60 * MINUTE);
  CHECK_EQ(world.restarts, 1);
}

TEST(messages_that_are_stuck_do_not_hold_up_a_link) {
  if (OVER_USB)
    return;  // the computer takes every message
  World world(3);
  for (size_t i = 0; i < 3; i++)
    REQUIRE(world.pair(world.node(i)));
  world.from_home(LINKS, link_nodes(world), true);
  world.run(1000);
  chip.publish_fails = true;
  world.from_home(world.node(2).topic("set/e2m_forget"), "PRESS");
  world.run(100);
  chip.broker_up = false;
  world.run(20 * 1000);
  CHECK(press(world) == true);
  chip.publish_fails = false;
  chip.broker_up = true;
  world.run(10 * 1000);
  CHECK(chip.retained.count(world.node(2).discovery()) == 0);
}

TEST(a_forgotten_device_leaves_home_assistant_after_the_connection_is_back) {
  if (OVER_USB)
    return;  // the computer takes every message
  World world;
  Node &node = world.node();
  REQUIRE(world.pair(node));
  chip.publish_fails = true;
  world.from_home(node.topic("set/e2m_forget"), "PRESS");
  world.run(200);
  chip.broker_up = false;
  world.run(60 * 1000);
  CHECK(chip.retained.count(node.discovery()) == 1);
  chip.publish_fails = false;
  chip.broker_up = true;
  world.run(200);
  CHECK(chip.retained.count(node.discovery()) == 0);
}

TEST(an_old_event_does_not_fire_when_the_connection_is_back) {
  if (OVER_USB)
    return;  // the computer takes every message
  World world(2);
  REQUIRE(world.pair(world.node(0)));
  REQUIRE(world.pair(world.node(1)));
  world.run(1000);
  chip.publish_fails = true;
  // The removal can't expire, and the event waits behind it
  world.from_home(world.node(0).topic("set/e2m_forget"), "PRESS");
  world.run(100);
  CHECK(world.node(1).session->add_event(BUTTON, 0).ok());
  world.run(100);
  chip.broker_up = false;
  world.run(60 * 1000);
  chip.publish_fails = false;
  chip.broker_up = true;
  world.run(1000);
  CHECK(chip.retained.count(world.node(0).discovery()) == 0);
  CHECK_EQ(count_published(world.node(1).topic("event/button"), R"({"event_type":"press"})"), 0u);
}

TEST(after_a_connect_devices_are_announced_one_per_loop) {
  World world(3);
  for (size_t i = 0; i < 3; i++)
    REQUIRE(world.pair(world.node(i)));
  chip.broker_up = false;
  world.run(100);
  chip.published.clear();
  chip.broker_up = true;
  size_t most = 0;
  for (int i = 0; i < 100; i++) {
    const size_t before = chip.published.size();
    world.run(16);
    size_t announced = 0;
    for (size_t j = before; j < chip.published.size(); j++)
      announced += chip.published[j].topic.find("homeassistant/device/espnow2mqtt_02") == 0;
    most = std::max(most, announced);
  }
  CHECK_EQ(most, 1u);
  for (size_t i = 0; i < 3; i++)
    CHECK(is_useful(world, world.node(i)));
}

// Flash

TEST(a_pairing_that_can_not_be_saved_did_not_happen) {
  for (bool full : {false, true}) {
    World world;
    Node &node = world.node();
    if (full) {
      chip.flash_entries = chip.used_entries() + 20;
    } else {
      chip.write_fails = [&](const std::string &key) { return key == node.record(); };
    }
    CHECK(!world.pair(node));
    CHECK(world.restarts == 1);
    CHECK(!node.session->paired());
    CHECK(chip.flash.count(node.record()) == 0);
    chip.write_fails = [](const std::string &) { return false; };
    chip.flash_entries = Chip{}.flash_entries;
    world.run(60 * 1000);
    CHECK(world.pair(node));
    CHECK(is_useful(world, node));
  }
}

TEST(the_log_names_a_device_and_a_reason_once_a_minute) {
  const std::string closed = "\"Pair new devices\" is off", far = "too far away";
  World world;
  Node &node = world.node();
  chip.log.clear();
  CHECK(node.session->start_pairing().ok());
  world.run(20 * 1000);
  CHECK_EQ(count_log("ignored a frame: "), 1u);
  CHECK_EQ(count_log(closed), 1u);
  world.run(45 * 1000);
  CHECK_EQ(count_log("ignored a frame: "), 1u);
  CHECK_EQ(count_log(" more in the last minute: "), 1u);

  // Another reason shows at once
  chip.log.clear();
  node.rssi = -80;
  world.press_pair(node);
  world.run(6000);
  CHECK(count_log("Refused ") >= 1);
  CHECK_EQ(count_log("ignored a frame: "), 1u);

  // What happened before the pairing is not news after it
  chip.log.clear();
  node.rssi = -40;
  CHECK(world.run_until([&] { return world.works(node); }, 60000));
  world.run(70 * 1000);
  CHECK_EQ(count_log(closed), 0u);
  CHECK_EQ(count_log(far), 0u);
}

TEST(a_refused_new_pairing_leaves_the_old_one_working) {
  World world;
  Node &node = world.node();
  REQUIRE(world.pair(node));
  world.press_pair(node);
  world.run(75 * 1000);
  CHECK_EQ(world.restarts, 0);
  CHECK(is_useful(world, node));
}

TEST(a_description_that_can_not_be_saved_is_asked_for_again) {
  World world;
  Node &node = world.node();
  REQUIRE(world.pair(node));
  const Bytes before = chip.flash[node.record()];
  chip.write_fails = [&](const std::string &key) { return key == node.record(); };
  node.config.description.name = "Renamed";
  node.session.emplace(std::move(*DeviceSession::boot(node.config, node.flash)));
  CHECK(is_useful(world, node));
  CHECK_EQ(world.restarts, 0);
  CHECK(count_log("Can't save") >= 1);
  CHECK(chip.flash[node.record()] == before);

  chip.write_fails = [](const std::string &) { return false; };
  world.start();
  world.run(3500);
  CHECK(is_useful(world, node));
  CHECK(chip.flash[node.record()] != before);
  CHECK(chip.retained[node.discovery()].find("Renamed") != std::string::npos);
}

TEST(a_changed_description_repeats_no_command_and_frees_its_topics) {
  World world;
  Node &node = world.node();
  REQUIRE(world.pair(node));
  // Somebody publishes a command with the retain flag, which runs once
  world.from_home(node.topic("set/relay"), "ON", true);
  world.run(1000);
  REQUIRE(node.commands.size() == 1);

  node.config.description.entities.back().key = "pause";  // it was "interval"
  node.session.emplace(std::move(*DeviceSession::boot(node.config, node.flash)));
  CHECK(node.session->set_value(LEVEL, 7).ok());
  world.run(10000);
  CHECK(chip.retained[node.discovery()].find("/set/pause") != std::string::npos);
  CHECK_EQ(node.commands.size(), 1u);
  CHECK(chip.client_topics.count(node.topic("set/interval")) == 0);
  CHECK(listens_to(chip.client_topics, node.topic("set/pause")));
  world.from_home(node.topic("set/pause"), "5");
  world.run(1000);
  CHECK_EQ(node.commands.size(), 2u);
}

TEST(without_a_saved_epoch_the_bridge_stays_silent) {
  World world;
  Node &node = world.node();
  REQUIRE(world.pair(node));
  chip.write_fails = [](const std::string &key) { return key == EPOCH; };
  world.start();
  CHECK(world.program().component.is_failed());
  chip.published.clear();
  CHECK(node.session->add_event(BUTTON, 0).ok());
  world.run(10000);
  // Nor does it connect, or Home Assistant would show it as online
  CHECK(chip.published.empty());
  CHECK(chip.client_topics.empty());
  CHECK(count_notices(node, Notice::GaveUp) > 0);
}

TEST(a_bridge_starts_again_by_itself_after_a_start_that_failed) {
  World world;
  Node &node = world.node();
  REQUIRE(world.pair(node));
  chip.write_fails = [](const std::string &key) { return key == EPOCH; };
  world.start();
  CHECK(world.program().component.is_failed());
  world.run(59 * 1000);
  CHECK_EQ(world.restarts, 0);
  // The flash works again
  chip.write_fails = [](const std::string &) { return false; };
  world.run(2000);
  CHECK_EQ(world.restarts, 1);
  CHECK(!world.program().component.is_failed());
  CHECK(world.works(node));
  CHECK_EQ(world.restarts, 1);
}

TEST(a_bridge_with_a_broken_flash_stops_starting_again) {
  World world;
  chip.write_fails = [](const std::string &key) { return key == EPOCH; };
  world.start();
  chip.published.clear();
  // After 1, 5 and 15 minutes
  world.run(61 * 1000);
  CHECK_EQ(world.restarts, 1);
  world.run(4 * 60 * 1000);
  CHECK_EQ(world.restarts, 1);
  world.run(61 * 1000);
  CHECK_EQ(world.restarts, 2);
  world.run(15 * 60 * 1000 + 1000);
  CHECK_EQ(world.restarts, 3);
  world.run(2 * 60 * 60 * 1000);
  CHECK_EQ(world.restarts, 3);
  CHECK(world.program().component.is_failed());
  CHECK(chip.published.empty());

  // Somebody turns the power off and on, and it has its tries again
  chip.restarted_itself = false;
  world.start();
  world.run(61 * 1000);
  CHECK_EQ(world.restarts, 4);
  // A start that works sets the count back
  chip.write_fails = [](const std::string &) { return false; };
  world.run(5 * 60 * 1000 + 1000);
  CHECK_EQ(world.restarts, 5);
  CHECK(!world.program().component.is_failed());
  chip.write_fails = [](const std::string &key) { return key == EPOCH; };
  chip.restarted_itself = true;  // as after "Restart" in Home Assistant
  world.start();
  CHECK(world.program().component.is_failed());
  world.run(61 * 1000);
  CHECK_EQ(world.restarts, 6);
}

TEST(the_bridge_reserves_epochs_while_it_runs_and_is_silent_if_it_can_not) {
  World world;
  Node &node = world.node();
  REQUIRE(world.pair(node));
  const Bytes before = chip.flash.at(EPOCH);
  // Each press comes so late that the bridge wants it sealed for a new epoch
  auto press_often = [&](uint32_t times) {
    for (uint32_t i = 0; i < times && world.restarts == 0; i++) {
      chip.now += 9000;  // the USB cable stands less than ten seconds of silence
      CHECK(node.session->add_event(BUTTON, 0).ok());
      world.run_until([&] { return node.session->idle(); }, 2000);
    }
  };
  press_often(kEpochBlock);
  world.run(500);
  CHECK(chip.flash.at(EPOCH) != before);
  CHECK_EQ(world.restarts, 0);
  const uint32_t events = count_published(node.topic("event/button"), R"({"event_type":"press"})");
  CHECK_EQ(events, kEpochBlock);

  // bridge_sends_() checks that no frame has an epoch that is not in flash
  chip.write_fails = [&](const std::string &key) { return key == EPOCH && world.restarts == 0; };
  press_often(2 * kEpochBlock);
  CHECK_EQ(world.restarts, 1);
  world.run(3500);
  CHECK(is_useful(world, node));
}

TEST(the_bridge_counts_its_boots_apart_from_its_epochs) {
  World world;
  auto boots = [&](int count) {
    world.run(4000);
    return chip.retained[PREFIX + kHealthPart].find("\"boots\":" + std::to_string(count) + ",") != std::string::npos;
  };
  CHECK(boots(1));
  world.start();
  CHECK(boots(2));

  // From a version that had one epoch per boot
  chip.flash.erase("espnow2mqtt/boots");
  chip.flash[EPOCH] = {41, 0, 0, 0};
  world.start();
  CHECK(boots(42));
}

TEST(a_lost_epoch_takes_the_old_keys_with_it) {
  World world;
  Node &node = world.node();
  REQUIRE(world.pair(node));
  chip.flash.erase(EPOCH);
  world.start();
  CHECK(!world.program().component.is_failed());
  CHECK(chip.flash.count(node.record()) == 0);
  CHECK(chip.flash.count(EPOCH) == 1);
  world.run(3500);
  CHECK(chip.retained["espnow2mqtt/bridge/state"].find("The bridge lost its keys") != std::string::npos);
}

TEST(a_broken_record_costs_only_its_device) {
  World world(2);
  REQUIRE(world.pair(world.node(0)));
  REQUIRE(world.pair(world.node(1)));
  chip.flash[world.node(0).record()].resize(7);
  world.start();
  world.run(3500);
  CHECK(is_useful(world, world.node(1)));
  CHECK(world.pair(world.node(0)));
}

TEST(all_devices_with_the_largest_descriptions_fit_the_flash) {
  World world(0);
  for (uint8_t i = 0; i < kMaxDevices; i++)
    chip.flash["e2m_devices/" + mac_text({2, 0, 0, 0, 0, i})] = Bytes(16 + kMaxStoredDescription);
  chip.written = chip.flash;
  CHECK(chip.used_entries() < chip.flash_entries * 2 / 3);
}

TEST(a_device_with_64_usual_sensors_works) {
  World world(0);
  Description meter = describe("Energy meter");
  for (uint8_t i = meter.entities.size(); i < kMaxStoredEntities; i++) {
    Entity sensor;
    sensor.id = i + 1;
    sensor.kind = EntityKind::Sensor;
    sensor.name = "Phase " + std::to_string(i) + " power";
    sensor.key = "phase_" + std::to_string(i) + "_power";
    sensor.unit = "W";
    sensor.device_class = "power";
    sensor.state_class = "measurement";
    meter.entities.push_back(sensor);
  }
  const Result<Bytes> encoded = encode(meter);
  REQUIRE(encoded.ok());
  CHECK(encoded->size() > 3000);
  Node &node = world.add(meter);
  REQUIRE(world.pair(node));
  world.run(3000);
  const auto shows_all = [&] {
    const std::string &shown = chip.retained[node.discovery()];
    size_t found = 0;
    for (const Entity &entity : meter.entities)
      found += shown.find("\"" + entity.name + "\"") != std::string::npos;
    return found == meter.entities.size();
  };
  CHECK(shows_all());
  // The bridge has it in flash
  chip.retained.erase(node.discovery());
  world.start();
  world.run(8000);
  CHECK(shows_all());
  CHECK(is_useful(world, node));
}

// Backup

std::string backup_text() {
  const std::string &state = chip.retained[STATE];
  const std::string mark = "\"backup\":\"";
  const size_t start = state.find(mark) + mark.size();
  return state.substr(start, state.find('"', start) - start);
}

TEST(a_new_board_takes_over_every_device_by_itself) {
  for (bool listening : {true, false}) {
    World world(2, listening, false, BACKUP_KEY);
    CHECK_EQ(backup_text(), std::string("None yet"));
    CHECK(chip.retained.count(BACKUP) == 0);
    REQUIRE(world.pair(world.node(0)));
    REQUIRE(world.pair(world.node(1)));
    CHECK_EQ(backup_text(), std::string("2 devices"));
    CHECK(is_useful(world, world.node(0)));

    world.replace_board();
    world.run(7000);  // it restores only once it knows that no other bridge has the name
    CHECK_EQ(world.restarts, 1);  // to start with the restored keys
    CHECK_EQ(backup_text(), std::string("2 devices"));
    for (size_t i = 0; i < 2; i++) {
      Node &node = world.node(i);
      CHECK(is_useful(world, node));
      CHECK_EQ(count_notices(node, Notice::Paired), 1u);
      CHECK(node.flash.bridge == NEW_BOARD);
    }
    // Home Assistant has one bridge, the new one
    CHECK(chip.retained.count(bridge_discovery_topic(BRIDGE_MAC)) == 0);
    CHECK(chip.retained.count(bridge_discovery_topic(NEW_BOARD)) == 1);
    CHECK(chip.client_topics.count(BACKUP) == 0);

    // And once more, from the backup of the restored one
    world.replace_board();
    world.run(7000);
    CHECK(is_useful(world, world.node(1)));
  }
}

TEST(a_power_cut_at_any_moment_of_a_restore_is_harmless) {
  int cuts = 0;
  for (int moment = 0;; moment++) {
    World world(3, true, false, BACKUP_KEY);
    for (size_t i = 0; i < 3; i++)
      REQUIRE(world.pair(world.node(i)));
    world.run(1000);
    chip.cut_after = moment;
    world.replace_board();
    world.run(4000);
    const bool was_cut = chip.cut_after < 0;
    chip.cut_after = -1;
    CHECK(world.restarts >= 1 && world.restarts <= (was_cut ? 2 : 1));
    world.run(6000);
    CHECK_EQ(backup_text(), std::string("3 devices"));
    for (size_t i = 0; i < 3; i++)
      CHECK(is_useful(world, world.node(i)));
    if (!was_cut)
      break;
    // Past the restore, a cut is one of the ordinary kind
    if (++cuts > 60)
      break;
  }
  CHECK(cuts > 10);
}

TEST(a_restore_that_can_not_be_saved_starts_over) {
  World world(2, true, false, BACKUP_KEY);
  REQUIRE(world.pair(world.node(0)));
  REQUIRE(world.pair(world.node(1)));
  const std::string backup = chip.retained[BACKUP];
  chip.write_fails = [&](const std::string &key) { return key == world.node(1).record(); };
  world.replace_board();
  world.run(3500);
  CHECK_EQ(world.restarts, 0);
  CHECK(chip.flash.count(world.node(0).record()) == 0);
  CHECK(chip.retained[BACKUP] == backup);
  chip.write_fails = [](const std::string &) { return false; };
  chip.broker_up = false;
  world.run(100);
  chip.broker_up = true;
  world.run(4500);
  CHECK(is_useful(world, world.node(0)));
  CHECK(is_useful(world, world.node(1)));
}

// Moves to another bridge

namespace {

std::string last_said(const std::string &topic) {
  for (auto message = chip.published.rbegin(); message != chip.published.rend(); ++message) {
    if (message->topic == topic)
      return message->payload;
  }
  return "";
}

const std::string MOVE = "espnow2mqtt/bridge/move";

}  // namespace

TEST(a_device_leaves_for_another_bridge) {
  World world(2, true, false, BACKUP_KEY);
  Node &node = world.node();
  REQUIRE(world.pair(node));
  REQUIRE(world.pair(world.node(1)));
  world.from_home(node.topic("set/e2m_move"), "garage");
  world.run(100);
  CHECK_EQ(last_said("espnow2mqtt/garage/move"), "ask bridge " + node.id());
  // Its epoch would be too close, and its message about it may never come
  const Offer offer{{1, 2, 3}, node.config.mac, 9000, 9500};
  const std::string backup = chip.retained[BACKUP];
  world.from_home(MOVE, "ready garage " + node.id() + " " + *seal_offer(*parse_backup_key(BACKUP_KEY), offer));
  world.run(4500);
  const Result<Backup> with_epoch = open_backup(*parse_backup_key(BACKUP_KEY), chip.retained[BACKUP]);
  REQUIRE(with_epoch.ok());
  const std::string given = last_said("espnow2mqtt/garage/move");
  const std::string start = "give bridge ";
  REQUIRE(given.compare(0, start.size(), start) == 0);
  const Result<Handover> handover = open_handover(*parse_backup_key(BACKUP_KEY), given.substr(start.size()));
  REQUIRE(handover.ok());
  CHECK(handover->mac == node.config.mac);
  CHECK(handover->key.bytes == node.flash.key.bytes);
  CHECK(handover->challenge == offer.challenge);
  CHECK(handover->epoch >= offer.highest + (1u << 20));
  CHECK(with_epoch->epoch == handover->epoch);
  CHECK(chip.flash.count(node.record()) == 1);  // until the other one has it

  std::optional<Owner> owner = parse_owner(chip.retained[node.topic("owner")]);
  REQUIRE(owner.has_value());
  owner->bridge = NEW_BOARD;
  owner->epoch = handover->epoch;
  world.from_home(node.topic("owner"), owner_text(*owner), true);
  world.run(200);
  CHECK_EQ(last_said("espnow2mqtt/bridge/move_result"), node.id() + " garage moved");
  CHECK(chip.flash.count(node.record()) == 0);
  CHECK(chip.client_topics.count(node.topic("set/+")) == 0);
  CHECK(is_useful(world, world.node(1)));
}

TEST(the_epoch_of_a_move_without_an_answer_survives_a_restart) {
  World world(1, true, false, BACKUP_KEY);
  Node &node = world.node();
  REQUIRE(world.pair(node));
  const BackupKey key = *parse_backup_key(BACKUP_KEY);
  uint32_t before = 0;
  for (int i = 0; i < 2; i++) {
    world.from_home(node.topic("set/e2m_move"), "garage");
    world.run(100);
    world.from_home(MOVE, "ready garage " + node.id() + " " + *seal_offer(key, Offer{{1}, node.config.mac, 1, 9}));
    world.run(10000);
    CHECK_EQ(last_said("espnow2mqtt/bridge/move_result"), node.id() + " garage NoAnswer");
    const std::string given = last_said("espnow2mqtt/garage/move");
    const Result<Handover> handover = open_handover(key, given.substr(given.rfind(' ') + 1));
    REQUIRE(handover.ok());
    CHECK(handover->epoch >= before + (1u << 20));
    before = handover->epoch;
    world.start();
    world.run(7000);
  }
  CHECK(is_useful(world, node));
}

TEST(a_device_of_another_bridge_arrives) {
  World world(2, true, false, BACKUP_KEY);
  Node &node = world.node();
  REQUIRE(world.pair(node));
  REQUIRE(world.pair(world.node(1)));
  // What its bridge would say, which is this one with another flash
  Handover handover;
  handover.mac = node.config.mac;
  handover.key = node.flash.key;
  handover.stays_awake = true;
  handover.description = *encode(node.config.description);
  DeviceFlash flash = node.flash;
  flash.bridge = NEW_BOARD;
  world.forget(node);
  CHECK(chip.flash.count(node.record()) == 0);
  world.start();  // so that it doesn't tell the device that it forgot it
  world.run(4000);
  node.flash = flash;
  node.session.emplace(std::move(*DeviceSession::boot(node.config, node.flash)));

  world.from_home(MOVE, "ask garage " + node.id());
  world.run(100);
  const std::string ready = last_said("espnow2mqtt/garage/move");
  REQUIRE(ready.find("ready bridge " + node.id()) == 0);
  const Result<Offer> offer = open_offer(*parse_backup_key(BACKUP_KEY), ready.substr(ready.rfind(' ') + 1));
  REQUIRE(offer.ok());
  CHECK(offer->mac == node.config.mac);
  CHECK(offer->highest >= offer->epoch);
  handover.challenge = offer->challenge;
  handover.epoch = offer->highest + (1u << 20);
  world.from_home(MOVE, "give garage " + *seal_handover(*parse_backup_key(BACKUP_KEY), handover));
  world.run(200);
  REQUIRE(chip.flash.count(node.record()) == 1);
  const std::optional<Owner> owner = parse_owner(chip.retained[node.topic("owner")]);
  REQUIRE(owner.has_value());
  CHECK(owner->bridge == BRIDGE_MAC);
  CHECK(owner->epoch == handover.epoch);
  CHECK(is_useful(world, node));
  CHECK(is_useful(world, world.node(1)));
  // Everything is in the flash
  world.start();
  world.run(7000);
  CHECK(is_useful(world, node));
}

TEST(a_forgotten_device_does_not_come_back_with_the_backup) {
  World world(1, true, false, BACKUP_KEY);
  Node &node = world.node();
  REQUIRE(world.pair(node));
  // The broker misses the new backup
  const std::string old = chip.retained[BACKUP];
  world.from_home(node.topic("set/e2m_forget"), "PRESS");
  world.run(200);
  CHECK_EQ(backup_text(), std::string("0 devices"));
  chip.retained[BACKUP] = old;
  world.start();
  world.run(3500);
  CHECK_EQ(world.restarts, 0);
  CHECK(chip.flash.count(node.record()) == 0);
  CHECK(chip.retained[BACKUP] != old);
  world.replace_board();
  world.run(3500);
  CHECK(chip.flash.count(node.record()) == 0);
}

TEST(a_backup_with_another_key_is_never_lost) {
  World world(2, true, false, BACKUP_KEY);
  REQUIRE(world.pair(world.node(0)));
  const std::string backup = chip.retained[BACKUP];
  world.backup_key = OTHER_BACKUP_KEY;
  world.replace_board();
  world.run(3500);
  CHECK_EQ(backup_text(), std::string("Not readable, made with another backup key"));
  CHECK(chip.retained[BACKUP] == backup);
  world.start();
  world.run(3500);
  CHECK(chip.retained[BACKUP] == backup);
  REQUIRE(world.pair(world.node(1)));
  CHECK_EQ(backup_text(), std::string("1 device"));
  CHECK(chip.retained[BACKUP] != backup);
  CHECK(chip.retained[OLD_BACKUP] == backup);
}

TEST(a_key_from_home_assistant_restores_and_outlives_a_restart) {
  World world(1, true, false, BACKUP_KEY);
  Node &node = world.node();
  REQUIRE(world.pair(node));
  world.backup_key.clear();
  world.replace_board();
  world.run(4000);
  CHECK_EQ(world.restarts, 0);
  CHECK_EQ(backup_text(), std::string("Off"));
  auto &bridge = world.program().component;
  CHECK(!bridge.set_backup_key("too short"));
  CHECK(bridge.backup_key_error().find("32 bytes") != std::string::npos);
  chip.api_has_key = OVER_USB;  // nobody else can read what goes over a cable
  CHECK_EQ(bridge.set_backup_key(BACKUP_KEY), OVER_USB);
  CHECK_EQ(bridge.backup_key_error().find("not encrypted") != std::string::npos, !OVER_USB);
  // Sealed, it needs no key for the api
  const auto as_bytes = [](const std::string &text) { return Bytes(text.begin(), text.end()); };
  CHECK(!bridge.set_backup_key_sealed(world.sealed(kSealedMqttLogin, as_bytes(BACKUP_KEY))));
  CHECK(bridge.backup_key_error().find("can't read this secret") != std::string::npos);
  CHECK(!bridge.set_backup_key_sealed(world.sealed(kSealedBackupKey, as_bytes("too short"))));
  CHECK(bridge.backup_key_error().find("32 bytes") != std::string::npos);
  CHECK(bridge.set_backup_key_sealed(world.sealed(kSealedBackupKey, as_bytes(BACKUP_KEY))));
  CHECK(bridge.backup_key_error().empty());
  chip.api_has_key = true;
  CHECK(bridge.set_backup_key(BACKUP_KEY));
  CHECK(bridge.backup_key_error().empty());
  world.run(4500);
  CHECK_EQ(world.restarts, 1);
  CHECK_EQ(backup_text(), std::string("1 device"));
  CHECK(is_useful(world, node));

  const std::string backup = chip.retained[BACKUP];
  CHECK(world.program().component.set_backup_key(OTHER_BACKUP_KEY));
  world.run(100);
  CHECK(chip.retained[BACKUP] != backup);
  CHECK(open_backup(*parse_backup_key(OTHER_BACKUP_KEY), chip.retained[BACKUP]).ok());

  world.backup_key = BACKUP_KEY;  // now from the YAML
  world.start();
  CHECK(!world.program().component.set_backup_key(OTHER_BACKUP_KEY));
}

TEST(a_restored_device_that_never_returns_can_be_forgotten) {
  World world(1, true, false, BACKUP_KEY);
  Node &node = world.node();
  REQUIRE(world.pair(node));
  world.replace_board();
  world.loses_answer = [](const Node &) { return true; };
  CHECK(world.run_until([&] { return listens_to(chip.client_topics, node.topic("set/e2m_forget")); }, 7000));
  world.from_home(node.topic("set/e2m_forget"), "PRESS");
  world.run(200);
  CHECK(chip.retained.count(node.discovery()) == 0);
  CHECK(chip.flash.count(node.record()) == 0);
  CHECK(!listens_to(chip.client_topics, node.topic("set/e2m_forget")));
}

// More than one bridge

bool claims_name(World &world, const std::string &name) {
  // Another bridge that has had the name for long
  return world.run_until([&] { return count_published(name, claim_text({chip.mac})) > 0; }, 1000);
}

TEST(a_bridge_makes_way_for_the_one_that_has_the_name) {
  World world(1, true, !OVER_USB);
  if (OVER_USB) {
    chip.published.clear();
    chip.retained.clear();
    world.start();
  } else {
    world.open_api(BROKER_HOST);
    CHECK_EQ(world.connect_mqtt(BROKER_HOST, "", ""), std::string());
  }
  CHECK(claims_name(world, CLAIM));
  world.from_home(CLAIM, claim_text({NEW_BOARD, true}));
  CHECK(world.run_until([&] { return world.restarts == 1; }, 1000));
  // The other bridge must not look as if it were offline
  CHECK_EQ(count_published(AVAILABILITY, "offline"), 0u);
  CHECK(chip.retained.count(STATE) == 0);
  world.run(8000);
  const std::string own = "espnow2mqtt/bridge_0d0e0f/";
  CHECK_EQ(chip.retained[own + "availability"], std::string("online"));
  CHECK(chip.retained.count(own + "state") == 1);
  CHECK(chip.retained[own + "health"].find(OVER_USB || OVER_ETHERNET ? "\"channel\":1" : "\"channel\":6") != std::string::npos);
  CHECK(chip.client_topics.count(PERMIT_JOIN) == 0);
  // For good
  world.start();
  world.run(8000);
  CHECK_EQ(world.restarts, 1);
  CHECK(chip.client_topics.count(own + "set/permit_join") == 1);
}

TEST(a_name_from_the_yaml_never_changes) {
  World world(1);
  world.fixed_name = "garage";
  world.start();
  world.run(100);
  world.from_home("espnow2mqtt/garage/claim", claim_text({NEW_BOARD, true}));
  world.run(8000);
  CHECK_EQ(world.restarts, 0);
  CHECK_EQ(chip.retained["espnow2mqtt/garage/availability"], std::string("online"));
  CHECK(chip.retained.count("espnow2mqtt/garage/state") == 0);
  CHECK(count_log("has the name garage") == 1);
  CHECK(!world.program().component.rename("bridge"));
}

TEST(a_new_board_can_take_the_name_and_the_backup_of_a_dead_one) {
  World world(1, true, false, BACKUP_KEY);
  Node &node = world.node();
  auto rename = [&](const std::string &name) {
    const bool ok = world.program().component.rename(name);
    CHECK_EQ(world.program().component.rename_error().empty(), ok);
    return ok;
  };
  CHECK(!rename("Garage"));
  CHECK(rename("garage"));
  world.run(8000);
  CHECK_EQ(world.restarts, 1);
  world.from_home("espnow2mqtt/garage/set/permit_join", "ON");
  world.run(100);
  CHECK(node.session->start_pairing().ok());
  REQUIRE(world.run_until([&] { return world.works(node); }, 20000));
  CHECK(!rename("bridge"));

  world.replace_board();
  world.run(8000);
  CHECK(chip.flash.count(node.record()) == 0);
  CHECK(rename("garage"));
  world.run(8000);
  CHECK(chip.flash.count(node.record()) == 1);
  CHECK(is_useful(world, node));
}

TEST(the_broker_says_offline_when_the_bridge_is_gone) {
  World world;
  CHECK_EQ(chip.retained[AVAILABILITY], std::string("online"));
  if (OVER_USB) {
    chip.cable = false;
    world.run(100);
  } else {
    world.program().mqtt.send_last_will();
  }
  CHECK_EQ(chip.retained[AVAILABILITY], std::string("offline"));
  chip.cable = true;
  world.run(1000);
  // A late last word of another bridge doesn't stay
  world.from_home(AVAILABILITY, "offline", true);
  world.run(100);
  CHECK_EQ(chip.retained[AVAILABILITY], std::string("online"));
}

TEST(health_comes_after_a_connect_and_then_every_minute) {
  World world;
  const std::string topic = PREFIX + kHealthPart;
  auto count = [&] {
    return std::count_if(chip.published.begin(), chip.published.end(),
                         [&](const Chip::Message &message) { return message.topic == topic; });
  };
  CHECK_EQ(count(), 1);
  world.run(119 * 1000);
  CHECK_EQ(count(), 2);
}

TEST(health_has_the_chip_temperature) {
  World world;
  const std::string topic = PREFIX + kHealthPart;
  const std::string &config = chip.retained[bridge_discovery_topic(BRIDGE_MAC)];
  CHECK(config.find("\"name\":\"Chip temperature\"") != std::string::npos);
  CHECK(chip.retained[topic].find("\"temperature\":42,") != std::string::npos);
  chip.temperature = -3.4f;
  world.run(60 * 1000);
  CHECK(chip.retained[topic].find("\"temperature\":-3,") != std::string::npos);
  chip.temperature.reset();
  world.run(60 * 1000);
  CHECK(chip.retained[topic].find("temperature") == std::string::npos);

  // Without the sensor, everything else still works
  chip.temperature_fails = true;
  world.start();
  world.run(4000);
  CHECK(config.find("Chip temperature") == std::string::npos);
  CHECK(chip.retained[topic].find("\"uptime\"") != std::string::npos);
  CHECK(chip.retained[topic].find("temperature") == std::string::npos);
  CHECK_EQ(count_log("Can't measure the chip temperature"), 1u);
  CHECK_EQ(world.restarts, 0);
}

// Overload

TEST(a_stalled_broker_repeats_no_event_and_loses_none_in_silence) {
  if (OVER_USB)
    return;  // the computer takes every message
  constexpr size_t DEVICES = 3;  // the events of two fill the queue
  // Devices wait for an answer during the first stall, and give up during the second
  for (uint32_t stall : {500, 10000}) {
    World world(DEVICES);
    for (size_t i = 0; i < DEVICES; i++)
      REQUIRE(world.pair(world.node(i)));
    world.run(1000);
    chip.publish_fails = true;
    chip.published.clear();
    for (size_t i = 0; i < DEVICES; i++) {
      world.node(i).notices.clear();
      for (size_t j = 0; j < kMaxQueuedEvents; j++)
        CHECK(world.node(i).session->add_event(BUTTON, 0).ok());
    }
    world.run(200);
    for (int i = 0; i < 200; i++)
      world.from_home(world.node().topic("set/relay"), "ON");
    world.run(stall - 200);
    CHECK(count_log("the queue is full") >= 200);

    const size_t sent_before = world.frames_sent();
    chip.publish_fails = false;
    world.run(100);
    if (stall > kRequestLifetimeMs)
      CHECK_EQ(world.frames_sent(), sent_before);  // nobody waits for the old answers
    world.run(20000);
    CHECK(world.node().commands.empty());
    size_t given_up = 0;
    for (size_t i = 0; i < DEVICES; i++) {
      const Node &node = world.node(i);
      const size_t events = count_published(node.topic("event/button"), R"({"event_type":"press"})");
      const bool gave_up = count_notices(node, Notice::GaveUp) > 0;
      given_up += gave_up;
      CHECK(gave_up ? events <= kMaxQueuedEvents : events == kMaxQueuedEvents);
    }
    CHECK_EQ(given_up, stall < 1000 ? 0u : DEVICES);
    CHECK(is_useful(world, world.node()));
  }
}

namespace {

// As many devices as it takes, with 64 switches each
void fill_bridge() {
  Description large;
  large.name = "n";
  for (uint8_t id = 0; id < kMaxStoredEntities; id++) {
    Entity e;
    e.id = id;
    e.kind = EntityKind::Switch;
    e.key = "k" + std::to_string(id);
    e.name = "n";
    large.entities.push_back(e);
  }
  const Bytes encoded = *encode(large);
  for (uint8_t i = 0; i < kMaxDevices; i++) {
    Bytes record(16, i);
    record.insert(record.end(), encoded.begin(), encoded.end());
    chip.flash["e2m_devices/" + mac_text({2, 0, 0, 0, 1, i})] = record;
  }
}

}  // namespace

// The power comes back for the whole home in the same second. Over USB the bridge's queue is full then,
// and the devices send again what it dropped.
TEST(a_full_bridge_and_its_devices_come_back_after_a_power_cut) {
  World world(kMaxDevices);
  for (size_t i = 0; i < kMaxDevices; i++)
    REQUIRE(world.pair(world.node(i)));
  world.run(60 * 1000);

  world.start();
  for (size_t i = 0; i < kMaxDevices; i++) {
    Node &node = world.node(i);
    node.session.emplace(std::move(*DeviceSession::boot(node.config, node.flash)));
  }
  const auto all_work = [&] {
    for (size_t i = 0; i < kMaxDevices; i++) {
      if (!world.works(world.node(i)))
        return false;
    }
    return true;
  };
  CHECK(world.run_until(all_work, 60 * 1000));
  for (size_t i = 0; i < kMaxDevices; i++)
    CHECK(is_useful(world, world.node(i)));
  CHECK_EQ(count_log("Lost a command"), 0u);
  CHECK_EQ(world.restarts, 0);
}

TEST(a_full_bridge_listens_to_all_controls) {
  World world;
  fill_bridge();
  // None of these may run, and each has to go before the bridge listens
  for (uint8_t id = 0; id < kMaxStoredEntities; id++)
    chip.retained["espnow2mqtt/" + mac_text({2, 0, 0, 0, 1, 0}) + "/set/k" + std::to_string(id)] = "ON";
  world.start();
  world.run(120000);  // over a cable, the largest descriptions take most of that
  CHECK(chip.client_topics.count(PERMIT_JOIN) == 1);
  CHECK(chip.client_topics.size() < 4 * kMaxDevices);
  for (const auto &[topic, payload] : chip.retained)
    CHECK(topic.find("/set/k") == std::string::npos);
  for (uint8_t i = 0; i < kMaxDevices; i++)
    CHECK(listens_to(chip.client_topics, "espnow2mqtt/" + mac_text({2, 0, 0, 0, 1, i}) + "/set/k63"));
}

TEST(a_bridge_on_a_cable_listens_to_as_much_as_it_can_with_an_older_integration) {
  if (!OVER_USB)
    return;
  World world;
  world.computer.takes_filters = false;
  fill_bridge();
  world.start();
  world.run(60000);
  CHECK(chip.client_topics.count(PERMIT_JOIN) == 1);
  CHECK_EQ(chip.client_topics.size(), 352u);
  CHECK(count_log("352 topics are the limit") > 0);
}

TEST(a_bridge_on_a_cable_follows_an_update_of_the_integration_and_back) {
  if (!OVER_USB)
    return;
  World world;
  Node &node = world.node();
  REQUIRE(world.pair(node));
  const std::string all = node.topic("set/+"), one = node.topic("set/relay");
  for (const bool takes_filters : {false, true, false, true}) {
    world.computer.hang_up();
    chip.client_topics.clear();
    world.computer.takes_filters = takes_filters;
    chip.retained[one] = "ON";
    node.commands.clear();
    world.run(30000);
    CHECK_EQ(chip.client_topics.count(all), takes_filters ? 1u : 0u);
    CHECK_EQ(chip.client_topics.count(one), takes_filters ? 0u : 1u);
    CHECK(node.commands.empty());
    CHECK(is_useful(world, node));
  }
}

TEST(a_radio_that_stops_reporting_restarts_the_bridge) {
  World world;
  Node &node = world.node();
  REQUIRE(world.pair(node));
  chip.send_reports = false;
  CHECK(node.session->add_event(BUTTON, 0).ok());
  world.run(9000);
  CHECK_EQ(world.restarts, 0);
  world.run(2000);
  CHECK_EQ(world.restarts, 1);
  chip.send_reports = true;
  world.run(3500);
  CHECK(is_useful(world, node));
}

TEST(frames_of_other_projects_stay_available_to_other_handlers) {
  World world;
  const Bytes foreign = check::text("something else entirely");
  esphome::espnow::ESPNowRecvInfo::RxControl control{-40};
  const Mac from = {2, 0, 0, 0, 0, 9};
  const esphome::espnow::ESPNowRecvInfo info{from.data(), BRIDGE_MAC.data(), &control};
  CHECK(!world.program().component.on_unknown_peer(info, foreign.data(), foreign.size()));
}

// The bridge from the installer, whose MQTT login comes from Home Assistant

TEST(a_new_bridge_gets_its_mqtt_login_from_home_assistant) {
  if (OVER_USB)
    return;  // the computer has the login
  World world(1, true, true);
  chip.broker_user = USER;
  chip.broker_password = PASSWORD;
  world.open_api("192.0.2.77");
  world.run(5000);
  CHECK(chip.published.empty());
  CHECK_EQ(world.connect_mqtt(BROKER_HOST, USER, PASSWORD), "");
  world.run(100);
  CHECK_EQ(world.restarts, 0);
  CHECK(world.pair(world.node()));

  world.start();
  world.run(3500);
  CHECK(is_useful(world, world.node()));
}

TEST(a_wrong_login_says_why_and_changes_nothing) {
  if (OVER_USB)
    return;  // the computer has the login
  World world(1, true, true);
  chip.broker_user = USER;
  chip.broker_password = PASSWORD;
  CHECK_EQ(world.connect_mqtt("", USER, PASSWORD), "Enter the address of the MQTT server");
  CHECK_EQ(world.connect_mqtt("192.0.2.99", USER, PASSWORD), "Can't reach an MQTT server at 192.0.2.99, port 1883");
  CHECK_EQ(world.connect_mqtt(BROKER_HOST, USER, "wrong"), "The MQTT server refused the user name or the password");
  CHECK_EQ(world.connect_mqtt(BROKER_HOST, USER, PASSWORD, 70000), "The port must be a number from 1 to 65535");
  CHECK_EQ(world.connect_mqtt(std::string(300, 'x'), USER, PASSWORD),
           "The address, the user name or the password is too long");
  CHECK_EQ(chip.flash.count("espnow2mqtt/mqtt"), 0u);

  CHECK_EQ(world.connect_mqtt(BROKER_HOST, USER, PASSWORD), "");
  const Bytes login = chip.flash.at("espnow2mqtt/mqtt");
  CHECK_EQ(world.connect_mqtt(BROKER_HOST, USER, "wrong"), "The MQTT server refused the user name or the password");
  world.run(5000);
  CHECK(chip.flash.at("espnow2mqtt/mqtt") == login);
  CHECK_EQ(world.restarts, 0);
  CHECK(world.pair(world.node()));
}

TEST(no_login_crosses_an_open_connection) {
  if (OVER_USB)
    return;  // the computer has the login
  World world(1, true, true);
  chip.api_has_key = false;
  CHECK(world.connect_mqtt(BROKER_HOST, USER, PASSWORD).find("not encrypted") != std::string::npos);
  CHECK(chip.trials.empty());
}

TEST(a_sealed_login_crosses_an_open_connection) {
  if (OVER_USB)
    return;  // the computer has the login
  World world(1, true, true);
  chip.broker_user = USER;
  chip.broker_password = PASSWORD;
  chip.api_has_key = false;
  CHECK_EQ(world.connect_mqtt_sealed(world.sealed_login(BROKER_HOST, USER, "wrong")),
           "The MQTT server refused the user name or the password");
  CHECK_EQ(world.connect_mqtt_sealed(world.sealed_login(BROKER_HOST, USER, PASSWORD)), "");
  world.run(100);
  CHECK(world.pair(world.node()));
}

TEST(a_key_seals_one_secret_for_a_minute) {
  if (OVER_USB)
    return;  // the computer has the login
  World world(1, true, true);
  chip.broker_user = USER;
  chip.broker_password = PASSWORD;
  const auto refused = [&world](const std::string &sealed) {
    const size_t trials = chip.trials.size();
    const std::string error = world.connect_mqtt_sealed(sealed);
    CHECK_EQ(chip.trials.size(), trials);
    return error.find("can't read this secret") != std::string::npos;
  };
  // Without a key, and with a key for something else
  CHECK(refused("AAAA"));
  CHECK(refused(world.sealed(kSealedBackupKey, write_mqtt_login({BROKER_HOST, 1883, USER, PASSWORD}))));
  // What is inside is no login
  CHECK(refused(world.sealed(kSealedMqttLogin, Bytes{1, 2, 3})));
  // Too late
  std::string sealed = world.sealed_login(BROKER_HOST, USER, PASSWORD);
  world.run(61000);
  CHECK(refused(sealed));
  // A second time, also after a first one that the server refused
  sealed = world.sealed_login(BROKER_HOST, USER, "wrong");
  CHECK_EQ(world.connect_mqtt_sealed(sealed), "The MQTT server refused the user name or the password");
  CHECK(refused(sealed));
  // The key of an earlier question
  sealed = world.sealed_login(BROKER_HOST, USER, PASSWORD);
  world.program().component.seal_key();
  CHECK(refused(sealed));
  CHECK_EQ(world.connect_mqtt_sealed(world.sealed_login(BROKER_HOST, USER, PASSWORD)), "");
  // Home Assistant learns with the key which bridge has it
  const std::string mac = world.program().component.mac_address();
  CHECK_EQ(mac.size(), size_t{12});
  CHECK_EQ(mac.substr(6), "0d0e0f");
}

TEST(another_login_restarts_the_bridge_and_keeps_the_devices) {
  if (OVER_USB)
    return;  // the computer has the login
  World world(1, true, true);
  CHECK_EQ(world.connect_mqtt(BROKER_HOST, "", ""), "");
  world.run(100);
  REQUIRE(world.pair(world.node()));
  CHECK_EQ(world.connect_mqtt(BROKER_HOST, USER, PASSWORD), "");
  CHECK_EQ(world.restarts, 0);  // the answer goes out first
  world.run(1500);
  CHECK_EQ(world.restarts, 1);
  world.run(3500);
  CHECK_EQ(world.program().mqtt.username, USER);
  CHECK(is_useful(world, world.node()));
}

TEST(a_server_on_the_machine_of_home_assistant_may_move) {
  if (OVER_USB)
    return;  // the computer has the login
  World world(1, true, true);
  world.open_api("192.0.2.50", "ESPHome Logs");
  CHECK_EQ(world.connect_mqtt("", "", ""), "Enter the address of the MQTT server");
  world.open_api(BROKER_HOST);
  CHECK_EQ(world.connect_mqtt("", "", ""), "");
  world.run(100);

  // It is only a new address if the old one doesn't work any more
  world.open_api("192.0.2.51");
  world.run(2000);
  CHECK_EQ(world.restarts, 0);
  chip.broker_up = false;
  world.run(100);
  world.open_api("192.0.2.51");
  world.run(2000);
  CHECK_EQ(world.restarts, 1);
  CHECK_EQ(world.program().mqtt.host, "192.0.2.51");
}

TEST(a_named_server_stays_when_home_assistant_moves) {
  if (OVER_USB)
    return;  // the computer has the login
  World world(1, true, true);
  CHECK_EQ(world.connect_mqtt(BROKER_HOST, "", ""), "");
  world.run(100);
  chip.broker_up = false;
  world.run(100);
  world.open_api("192.0.2.51");
  world.run(2000);
  CHECK_EQ(world.restarts, 0);
}

TEST(a_power_cut_never_mixes_two_logins) {
  if (OVER_USB)
    return;  // the computer has the login
  for (int cut = 0; cut < 4; cut++) {
    World world(1, true, true);
    CHECK_EQ(world.connect_mqtt(BROKER_HOST, "", ""), "");
    world.run(100);
    const Bytes before = chip.flash.at("espnow2mqtt/mqtt");
    chip.cut_after = cut;
    world.program().component.connect_mqtt(BROKER_HOST, 1883, USER, PASSWORD);
    world.run(5000);
    const Bytes &after = chip.flash.at("espnow2mqtt/mqtt");
    CHECK(after == before || after.size() == before.size() + strlen(USER) + strlen(PASSWORD));
    CHECK(world.program().mqtt.is_connected());
  }
}

// The bridge with a USB cable

namespace {

std::string ask(World &world, UsbRequest request, const Bytes &values, uint32_t timeout_ms = 5000) {
  const uint16_t number = world.computer.ask(request, values);
  CHECK(world.run_until([&] { return world.computer.answers.count(number) > 0; }, timeout_ms));
  return world.computer.answers[number];
}

bool info_has(const World &world, const std::string &part) { return world.computer.info.find(part) != std::string::npos; }

}  // namespace

TEST(the_computer_sets_up_a_bridge_without_wifi) {
  if (!OVER_USB)
    return;
  World world;
  CHECK(info_has(world, R"("mac":"3485180d0e0f")"));
  CHECK(info_has(world, R"("name":"bridge")"));
  CHECK(info_has(world, R"("channel":1)"));
  CHECK(info_has(world, R"("works":true)"));

  CHECK(ask(world, UsbRequest::SetChannel, {0}).find("1 to 13") != std::string::npos);
  CHECK(ask(world, UsbRequest::SetChannel, {14}).find("1 to 13") != std::string::npos);
  chip.write_fails = [](const std::string &key) { return key == "espnow2mqtt/channel"; };
  CHECK(ask(world, UsbRequest::SetChannel, {11}).find("flash") != std::string::npos);
  chip.write_fails = [](const std::string &) { return false; };
  CHECK_EQ(chip.channel, 1);
  CHECK_EQ(ask(world, UsbRequest::SetChannel, {11}), "");
  world.run(100);
  CHECK_EQ(chip.channel, 11);
  CHECK(info_has(world, R"("channel":11)"));

  CHECK(ask(world, UsbRequest::SetLed, {5, 0}) == "");
  CHECK(chip.pins.count(5) == 1);
  CHECK(ask(world, UsbRequest::SetLed, {255, 0}) == "");
  CHECK(!ask(world, UsbRequest::SetLed, {12, 0}).empty());
  for (int i = 0; i < 2; i++)
    CHECK_EQ(ask(world, UsbRequest::SetAntenna, {1, 3, 10}), "");
  CHECK(chip.pins == (std::map<int, bool>{{3, false}, {10, true}}));
  world.run(100);
  CHECK(chip.retained[STATE].find(R"("antenna_low":[3],"antenna_high":[10])") != std::string::npos);
  CHECK(!ask(world, UsbRequest::SetAntenna, {0, 18}).empty());
  CHECK_EQ(ask(world, UsbRequest::SetColorLed, {8}), "");
  CHECK_EQ(chip.colors.count(8), 1u);
  CHECK(!ask(world, UsbRequest::SetColorLed, {9}).empty());  // the BOOT button
  CHECK(ask(world, UsbRequest::SetBackupKey, check::text("short")).find("32 bytes") != std::string::npos);
  CHECK_EQ(ask(world, UsbRequest::SetBackupKey, check::text(BACKUP_KEY.c_str())), "");
  world.run(100);
  CHECK_EQ(backup_text(), std::string("None yet"));
  CHECK(ask(world, static_cast<UsbRequest>(200), {}).find("too old") != std::string::npos);

  CHECK(!ask(world, UsbRequest::SetName, check::text("Garage")).empty());
  CHECK_EQ(ask(world, UsbRequest::SetName, check::text("garage")), "");
  world.run(8000);
  CHECK_EQ(world.restarts, 1);
  CHECK(info_has(world, R"("name":"garage")"));
  CHECK(info_has(world, R"("channel":11)"));
  CHECK_EQ(chip.channel, 11);
  CHECK_EQ(chip.retained["espnow2mqtt/garage/availability"], std::string("online"));
}

TEST(a_bridge_that_leaves_wifi_for_a_cable_keeps_its_channel) {
  if (OVER_USB || OVER_ETHERNET)
    return;
  const auto channel_on_a_cable = [](World &world) {
    chip.usb = true;
    world.start();
    world.run(8000);
    CHECK_EQ(chip.retained["espnow2mqtt/bridge/availability"], std::string("online"));
    return chip.channel;
  };
  const auto with_router_on = [](uint8_t channel) {
    chip.usb = false;
    chip.router_channel = channel;
  };
  World world;
  world.run(1000);
  CHECK(chip.flash.count("espnow2mqtt/channel") == 1);
  // The router moves, and the bridge notices with its next health message
  chip.router_channel = 11;
  world.run(61 * 1000);
  CHECK_EQ(channel_on_a_cable(world), 11);
  CHECK(info_has(world, R"("channel":11)"));

  // What it used last counts, not what somebody set before that
  CHECK_EQ(ask(world, UsbRequest::SetChannel, {3}), "");
  with_router_on(6);
  world.start();
  world.run(8000);
  CHECK_EQ(channel_on_a_cable(world), 6);

  with_router_on(13);
  world.start();
  world.run(8000);
  CHECK_EQ(channel_on_a_cable(world), 13);
}

TEST(a_bridge_on_a_cable_takes_channel_12_or_13_only_from_somebody) {
  if (!OVER_USB)
    return;
  World world;
  world.run(100);
  CHECK_EQ(chip.channels, 11);
  for (const uint8_t channel : {12, 13}) {
    CHECK_EQ(ask(world, UsbRequest::SetChannel, {channel}), "");
    CHECK_EQ(chip.channel, channel);
    world.start();
    world.run(8000);
    CHECK_EQ(chip.channel, channel);
  }
  CHECK(info_has(world, R"("channel":13)"));
  CHECK(chip.retained["espnow2mqtt/bridge/health"].find(R"("max_channel":13)") != std::string::npos);

  // It listens elsewhere, and comes back
  CHECK_EQ(ask(world, UsbRequest::ScanChannels, {}, 8000), "");
  CHECK_EQ(chip.channel, 13);

  // A radio that refuses it stays where it was, also after a restart
  CHECK_EQ(ask(world, UsbRequest::SetChannel, {6}), "");
  world.start();
  world.run(8000);
  chip.country_fails = true;
  CHECK(ask(world, UsbRequest::SetChannel, {13}).find("can't use this channel") != std::string::npos);
  CHECK_EQ(chip.channel, 6);
  world.start();
  world.run(8000);
  CHECK_EQ(chip.channel, 6);
  CHECK(info_has(world, R"("channel":6)"));
}

namespace {

const std::vector<Chip::Network> NEIGHBORS = {
    {{0x0A, 0, 0, 0, 0, 1}, 1, -45}, {{0x0A, 0, 0, 0, 0, 2}, 1, -80},     {{0x0A, 0, 0, 0, 0, 3}, 6, -85},
    {{0x0A, 0, 0, 0, 0, 4}, 9, -70}, {{0x0A, 0, 0, 0, 0, 5}, 11, -50, -1}, {{0x0A, 0, 0, 0, 0, 6}, 13, -75},
};
constexpr uint32_t SCAN_MS = 8000;

struct Heard {
  uint8_t networks;
  uint16_t busy;
};

std::map<uint8_t, Heard> heard(const World &world) {
  std::map<uint8_t, Heard> channels;
  Reader fields(world.computer.channels);
  for (size_t i = 0; i < world.computer.channels.size() / 4; i++) {
    const uint8_t channel = fields.u8(), networks = fields.u8();
    channels[channel] = {networks, fields.u16()};
  }
  return channels;
}

}  // namespace

TEST(a_bridge_on_a_cable_says_how_busy_the_channels_are) {
  if (!OVER_USB)
    return;
  World world;
  chip.networks = NEIGHBORS;
  CHECK_EQ(ask(world, UsbRequest::SetChannel, {6}), "");
  CHECK_EQ(ask(world, UsbRequest::ScanChannels, {}, SCAN_MS), "");
  CHECK_EQ(chip.scanned.size(), 13u);
  CHECK(!chip.away);
  CHECK_EQ(chip.channel, 6);
  auto channels = heard(world);
  CHECK_EQ(channels.size(), 3u);
  CHECK_EQ(channels[1].networks, 2);
  CHECK_EQ(channels[6].networks, 3);  // the wide one, too
  CHECK_EQ(channels[11].networks, 3);
  CHECK(channels[11].busy > channels[1].busy);

  // The bridge's own channel is always there
  CHECK_EQ(ask(world, UsbRequest::SetChannel, {4}), "");
  chip.networks.clear();
  CHECK_EQ(ask(world, UsbRequest::ScanChannels, {}, SCAN_MS), "");
  channels = heard(world);
  CHECK_EQ(channels.size(), 4u);
  CHECK_EQ(channels.count(4), 1u);
  CHECK_EQ(channels[1].networks, 0);
  CHECK_EQ(chip.channel, 4);
  CHECK_EQ(world.restarts, 0);
}

TEST(no_device_loses_a_bridge_that_listens_on_other_channels) {
  if (!OVER_USB)
    return;
  for (uint32_t offset = 0; offset < 400; offset += 37) {
    World world;
    Node &node = world.node();
    REQUIRE(world.pair(node));
    world.run(3000 + offset);
    const uint16_t number = world.computer.ask(UsbRequest::ScanChannels, {});
    size_t events = 0;
    bool searched = false;
    uint64_t away_since = 0, longest = 0;
    CHECK(world.run_until(
        [&] {
          if (node.session->idle() && chip.now % 97 == 0) {
            CHECK(node.session->add_event(BUTTON, 0).ok());
            events++;
          }
          searched |= node.channel != 6;
          if (!chip.away)
            away_since = chip.now;
          longest = std::max(longest, chip.now - away_since);
          return world.computer.answers.count(number) > 0;
        },
        2 * SCAN_MS));
    CHECK_EQ(world.computer.answers[number], "");
    CHECK_EQ(chip.scanned.size(), 13u);
    CHECK(!searched);
    CHECK(longest >= 100 && longest < 140);
    CHECK(events > 20);
    CHECK(world.run_until([&] { return node.session->idle(); }, 1000));
    world.run(500);
    CHECK_EQ(count_published(node.topic("event/button"), R"({"event_type":"press"})"), events);
    CHECK(is_useful(world, node));
  }
}

TEST(a_bridge_does_not_leave_its_channel_during_a_pairing_or_an_update) {
  if (!OVER_USB)
    return;
  World world;
  Node &node = world.node();
  world.from_home(PERMIT_JOIN, "ON");
  world.run(100);
  CHECK(ask(world, UsbRequest::ScanChannels, {}).find("new device to pair") != std::string::npos);
  CHECK(chip.scanned.empty());
  world.from_home(PERMIT_JOIN, "OFF");
  world.run(100);

  // It gives up when a pairing starts
  uint16_t number = world.computer.ask(UsbRequest::ScanChannels, {});
  CHECK(world.run_until([] { return chip.scanned.size() == 4; }, SCAN_MS));
  CHECK(ask(world, UsbRequest::ScanChannels, {}).find("already") != std::string::npos);
  REQUIRE(world.pair(node));
  CHECK(world.computer.answers[number].find("new device to pair") != std::string::npos);
  CHECK(chip.scanned.size() <= 5);
  CHECK(!chip.away);
  CHECK(world.computer.channels.empty());
  world.from_home(PERMIT_JOIN, "OFF");
  world.run(100);

  Writer values(36);
  values.u32(5000);
  values.bytes(check::text("12205a15f682aea5a35423932b763fbe"));
  const Bytes update = *std::move(values).finish();
  CHECK_EQ(ask(world, UsbRequest::StartUpdate, update), "");
  CHECK(ask(world, UsbRequest::ScanChannels, {}).find("getting an update") != std::string::npos);

  // Nor does it stay away when the computer is gone in the middle of it
  world.computer.hang_up();
  chip.cable = false;
  world.run(12 * 1000);
  chip.cable = true;
  world.run(3000);
  number = world.computer.ask(UsbRequest::ScanChannels, {});
  world.run(1000);
  chip.cable = false;
  world.run(15 * 1000);
  CHECK(!chip.away);
  chip.cable = true;
  world.run(3000);
  CHECK_EQ(world.computer.answers.count(number), 0u);
  CHECK_EQ(ask(world, UsbRequest::ScanChannels, {}, SCAN_MS), "");
  CHECK(is_useful(world, node));
}

TEST(a_bridge_is_there_for_a_computer_that_was_off_for_a_month) {
  if (!OVER_USB)
    return;
  World world;
  chip.cable = false;
  world.run(15 * 1000);
  chip.now += uint64_t{30} * 24 * 60 * 60 * 1000;
  chip.cable = true;
  world.run(5000);
  CHECK(world.program().usb.is_connected());
}

TEST(a_radio_that_can_not_listen_stays_on_its_channel) {
  if (!OVER_USB)
    return;
  World world;
  chip.scan_fails = true;
  CHECK(ask(world, UsbRequest::ScanChannels, {}, SCAN_MS).find("can't listen") != std::string::npos);
  chip.scan_fails = false;
  chip.scan_hangs = true;
  CHECK(ask(world, UsbRequest::ScanChannels, {}, SCAN_MS).find("can't listen") != std::string::npos);
  CHECK(!chip.away);
  CHECK_EQ(chip.channel, 1);
  CHECK(world.computer.channels.empty());
  REQUIRE(world.pair(world.node()));
}

TEST(a_new_bridge_on_a_cable_takes_the_quietest_channel) {
  if (!OVER_USB)
    return;
  World world;
  const auto start = [&] {
    chip.scanned.clear();
    world.start();
    world.run(SCAN_MS);
    return chip.channel;
  };
  chip.networks = NEIGHBORS;
  CHECK_EQ(start(), 1);  // not without the option
  CHECK(chip.scanned.empty());
  world.chooses_channel = true;
  CHECK_EQ(start(), 6);
  CHECK(info_has(world, R"("channel":6)"));

  // Once is enough
  chip.networks.push_back({{0x0A, 0, 0, 0, 0, 9}, 6, -30});
  CHECK_EQ(start(), 6);
  CHECK(chip.scanned.empty());

  // Somebody was faster
  const auto forget = [] { chip.flash.erase("espnow2mqtt/channel"); };
  forget();
  chip.scanned.clear();
  world.start();
  world.run(3000);
  CHECK(!chip.scanned.empty() && chip.scanned.size() < 13);
  CHECK_EQ(ask(world, UsbRequest::SetChannel, {3}), "");
  world.run(SCAN_MS);
  CHECK_EQ(chip.channel, 3);
  CHECK(!chip.away);

  // The one who looks for a channel meanwhile gets an answer from the same scan
  chip.networks.push_back({{0x0A, 0, 0, 0, 0, 10}, 1, -30});
  forget();
  chip.scanned.clear();
  world.start();
  world.run(3000);
  CHECK_EQ(ask(world, UsbRequest::ScanChannels, {}, SCAN_MS), "");
  CHECK_EQ(chip.scanned.size(), 13u);
  CHECK_EQ(chip.channel, 11);
  CHECK(!heard(world).empty());
}

TEST(a_bridge_on_a_network_cable_has_its_own_channel) {
  if (!OVER_ETHERNET)
    return;
  const auto health_has = [](const std::string &part) {
    return chip.retained[PREFIX + kHealthPart].find(part) != std::string::npos;
  };
  World world;
  chip.networks = NEIGHBORS;
  world.start();
  world.run(SCAN_MS);
  CHECK_EQ(chip.channel, 1);  // not without the option
  CHECK(chip.scanned.empty());

  world.chooses_channel = true;
  world.start();
  world.run(SCAN_MS + 61 * 1000);
  CHECK_EQ(chip.scanned.size(), 13u);
  CHECK(!chip.away);
  CHECK_EQ(chip.channel, 6);
  CHECK(health_has(R"("channel":6)"));
  CHECK(!health_has("rssi"));
  CHECK_EQ(chip.retained[AVAILABILITY], std::string("online"));

  // Once is enough
  chip.networks.push_back({{0x0A, 0, 0, 0, 0, 9}, 6, -30});
  chip.scanned.clear();
  world.start();
  world.run(SCAN_MS);
  CHECK_EQ(chip.channel, 6);
  CHECK(chip.scanned.empty());
  REQUIRE(world.pair(world.node()));
  CHECK(is_useful(world, world.node()));

  // What the page of Home Assistant asks for
  auto &bridge = world.program().component;
  world.from_home(PERMIT_JOIN, "OFF");
  world.run(100);
  bridge.scan_channels();
  bridge.scan_channels();
  CHECK(!bridge.scan_done());
  CHECK(world.run_until([&] { return bridge.scan_done(); }, SCAN_MS));
  CHECK_EQ(bridge.scan_error(), "");
  const auto loads = bridge.channel_loads();
  REQUIRE(loads.size() == 3);
  CHECK_EQ(loads[0][0], 1);
  CHECK_EQ(loads[0][1], 2);
  CHECK_EQ(loads[1][1], 4);
  CHECK(loads[1][2] > loads[0][2]);
  for (const int32_t wrong : {-1, 0, 14, 257}) {
    CHECK(!bridge.set_channel(wrong));
    CHECK(bridge.channel_error().find("1 to 13") != std::string::npos);
  }
  CHECK_EQ(chip.channel, 6);
  CHECK(bridge.set_channel(11));
  CHECK_EQ(bridge.channel_error(), "");
  CHECK_EQ(chip.channel, 11);
  world.start();
  world.run(8000);
  CHECK_EQ(chip.channel, 11);
  world.from_home(PERMIT_JOIN, "ON");
  world.run(100);
  world.program().component.scan_channels();
  CHECK(world.run_until([&] { return world.program().component.scan_done(); }, SCAN_MS));
  CHECK(world.program().component.scan_error().find("new device to pair") != std::string::npos);
}

TEST(a_bridge_that_gets_a_network_cable_keeps_the_channel_of_the_router) {
  if (OVER_USB || OVER_ETHERNET)
    return;
  World world;
  chip.router_channel = 11;
  world.run(61 * 1000);
  chip.networks = NEIGHBORS;
  chip.ethernet = world.chooses_channel = true;
  world.start();
  world.run(SCAN_MS);
  CHECK_EQ(chip.channel, 11);
  CHECK(chip.scanned.empty());
}

TEST(a_bridge_with_devices_never_changes_its_channel_by_itself) {
  if (!OVER_USB && !OVER_ETHERNET)
    return;
  World world;
  chip.networks = NEIGHBORS;
  REQUIRE(world.pair(world.node()));
  world.chooses_channel = true;
  world.start();
  world.run(SCAN_MS);
  CHECK(chip.scanned.empty());
  CHECK_EQ(chip.channel, 1);
  CHECK_EQ(chip.flash.count("espnow2mqtt/channel"), 0u);
  CHECK(is_useful(world, world.node()));

  // Not even if it gets its first one while it listens
  World other;
  chip.networks = NEIGHBORS;
  other.chooses_channel = true;
  other.start();
  CHECK(other.run_until([] { return chip.scanned.size() == 9; }, SCAN_MS));
  REQUIRE(other.pair(other.node()));
  other.run(2 * SCAN_MS);
  CHECK_EQ(chip.channel, 1);
}

TEST(packet_loss_on_another_channel_does_not_count) {
  if (!OVER_USB)
    return;
  World world;
  Node &node = world.node();
  REQUIRE(world.pair(node));
  const auto send = [&](int events) {
    for (int i = 0; i < events; i++) {
      CHECK(node.session->add_event(BUTTON, 0).ok());
      world.run_until([&] { return node.session->idle(); }, 5000);
      world.run(3000);
    }
  };
  const auto last = [&] {
    std::string payload;
    for (const Chip::Message &message : chip.published) {
      if (message.topic == node.topic("diagnostics"))
        payload = message.payload;
    }
    return payload;
  };
  send(60);
  CHECK(last().find(R"("loss":0)") != std::string::npos);
  CHECK_EQ(ask(world, UsbRequest::SetChannel, {1}), "");  // the same one
  send(25);
  CHECK(last().find(R"("loss":0)") != std::string::npos);
  CHECK_EQ(ask(world, UsbRequest::SetChannel, {6}), "");
  world.run(61 * 1000);
  send(1);
  CHECK(last().find(R"("loss":null)") != std::string::npos);
}

TEST(long_range_mode_is_for_the_devices_that_use_it) {
  const std::string topic = PREFIX + kLongRangePart;
  const auto health_has = [](const std::string &part) {
    const std::string *last = nullptr;
    for (const Chip::Message &message : chip.published) {
      if (message.topic == PREFIX + kHealthPart)
        last = &message.payload;
    }
    return last && last->find(part) != std::string::npos;
  };
  World world(2);
  Node &far = world.node(0), &near = world.node(1);
  CHECK(world.pair(far));
  CHECK(world.pair(near));
  CHECK(health_has(R"("long_range":false)"));
  CHECK(!chip.has_long_range());

  world.from_home(topic, "ON");
  world.run(5000);
  CHECK_EQ(world.restarts, 1);
  CHECK(chip.has_long_range());
  CHECK(health_has(R"("long_range":true)"));
  world.from_home(topic, "ON");
  world.run(5000);
  CHECK_EQ(world.restarts, 1);

  far.config.long_range = true;
  far.session.emplace(std::move(*DeviceSession::boot(far.config, far.flash)));
  std::map<Mac, std::set<bool>> modes;
  world.hears_bridge = [&](const Frame &frame) { modes[frame.to].insert(chip.sends_long_range(frame)); };
  world.run(60000);
  modes.clear();
  far.commands.clear();
  world.from_home(far.topic("set/relay"), "ON");
  world.from_home(near.topic("set/relay"), "ON");
  world.run(60000);
  CHECK_EQ(far.commands.size(), 1u);
  CHECK(modes[far.config.mac] == std::set<bool>{true});
  CHECK(modes[near.config.mac] == std::set<bool>{false});

  // Without it, the device finds the bridge in the normal mode
  world.from_home(topic, "OFF");
  world.run(60000);
  CHECK_EQ(world.restarts, 2);
  CHECK(!chip.has_long_range());
  far.commands.clear();
  world.from_home(far.topic("set/relay"), "OFF");
  world.run(60000);
  CHECK_EQ(far.commands.size(), 1u);
}

TEST(a_bridge_turns_long_range_mode_off_again_if_it_does_not_get_to_mqtt) {
  constexpr uint32_t MINUTE = 60 * 1000;
  const std::string topic = PREFIX + kLongRangePart;
  World world;
  bool &reaches_mqtt = OVER_USB ? chip.cable : chip.broker_up;
  world.run_until([&] { return chip.client_topics.count(topic) > 0; }, 5000);
  world.from_home(topic, "ON");
  CHECK(world.run_until([&] { return world.restarts == 1; }, 5000));
  reaches_mqtt = false;
  world.start();
  world.run(4 * MINUTE);
  CHECK(chip.has_long_range());
  world.run(2 * MINUTE);
  CHECK_EQ(world.restarts, 2);
  CHECK(!chip.has_long_range());
  reaches_mqtt = true;
  world.run(MINUTE);

  // Once it worked, a broker that is away changes nothing
  world.from_home(topic, "ON");
  world.run(MINUTE);
  CHECK_EQ(world.restarts, 3);
  reaches_mqtt = false;
  world.start();
  world.run(10 * MINUTE);
  CHECK(chip.has_long_range());
}

TEST(a_bridge_goes_back_to_wifi_if_nobody_reaches_it_over_its_new_cable) {
  constexpr uint32_t MINUTE = 60 * 1000;
  // The firmware for Wi-Fi installs the other one
  const auto switch_to_usb = [](World &world) {
    chip.usb = false;
    world.start();
    CHECK(world.program().component.prepare_switch());
    chip.usb = true;
    chip.next_app = 0x11;
    world.start();
  };
  const auto has_way_back = [] { return chip.flash.count("espnow2mqtt/way_back") == 1; };
  {
    World world;
    chip.cable = false;
    switch_to_usb(world);
    world.run(4 * MINUTE);
    world.start();  // a power cut
    CHECK_EQ(chip.app, 0x11u);
    world.run(4 * MINUTE);
    CHECK_EQ(world.restarts, 0);
    world.run(2 * MINUTE);
    CHECK_EQ(world.restarts, 1);
    CHECK_EQ(chip.app, 0x10u);

    chip.usb = false;
    world.start();
    CHECK(!has_way_back());
  }
  {
    World world;
    switch_to_usb(world);
    world.run(5000);
    CHECK(world.computer.is_open());
    CHECK(has_way_back());
    world.run(MINUTE);
    CHECK(!has_way_back());
    chip.cable = false;
    world.run(20 * MINUTE);
    world.start();
    world.run(20 * MINUTE);
    CHECK_EQ(world.restarts, 0);
    CHECK_EQ(chip.app, 0x11u);
  }
  {  // The computer is there, but not Home Assistant's broker
    World world;
    chip.broker_up = false;
    switch_to_usb(world);
    world.run(4 * MINUTE);
    chip.broker_up = true;
    world.run(3 * MINUTE);
    CHECK_EQ(chip.app, 0x11u);
    CHECK(!has_way_back());
  }
  {  // Somebody has installed the firmware from the browser meanwhile
    World world;
    chip.cable = false;
    switch_to_usb(world);
    chip.next_app = 0x10;
    world.start();
    world.run(20 * MINUTE);
    CHECK_EQ(world.restarts, 0);
    CHECK(!has_way_back());
  }
  {
    World world;
    chip.cable = false;
    chip.other_app_works = false;
    switch_to_usb(world);
    world.run(20 * MINUTE);
    CHECK_EQ(world.restarts, 0);
    CHECK_EQ(chip.app, 0x11u);
  }
}

TEST(a_bridge_goes_back_to_its_cable_if_it_does_not_get_to_mqtt_over_wifi) {
  if (!OVER_USB)
    return;
  constexpr uint32_t MINUTE = 60 * 1000;
  const auto has_way_back = [] { return chip.flash.count("espnow2mqtt/way_back") == 1; };
  const auto switch_to_wifi = [](World &world) {
    CHECK_EQ(ask(world, UsbRequest::LeaveUsb, {}), "");
    chip.usb = false;
    chip.next_app = 0x11;
    world.start();
  };
  {
    World world;
    chip.broker_up = false;
    switch_to_wifi(world);
    world.run(4 * MINUTE);
    CHECK_EQ(chip.app, 0x11u);
    world.run(2 * MINUTE);
    CHECK_EQ(world.restarts, 1);
    CHECK_EQ(chip.app, 0x10u);

    chip.usb = true;
    chip.broker_up = true;
    world.start();
    CHECK(!has_way_back());
    world.run(5000);
    CHECK(world.computer.is_open());
  }
  {
    World world;
    switch_to_wifi(world);
    world.run(10 * 1000);
    chip.broker_up = false;  // a new Wi-Fi with a wrong password
    world.run(2 * MINUTE);
    CHECK(has_way_back());
    chip.broker_up = true;
    world.run(70 * 1000);
    CHECK(!has_way_back());
    chip.broker_up = false;
    world.run(20 * MINUTE);
    CHECK_EQ(chip.app, 0x11u);
  }
}

TEST(a_bridge_that_can_not_save_its_way_back_stays_on_wifi) {
  if (OVER_USB)
    return;
  World world;
  chip.write_fails = [](const std::string &key) { return key == "espnow2mqtt/way_back"; };
  CHECK(!world.program().component.prepare_switch());
  CHECK_EQ(world.program().component.switch_error(), std::string("The bridge can't write to its flash"));
  chip.write_fails = [](const std::string &) { return false; };
  CHECK(world.program().component.prepare_switch());
  world.program().component.cancel_switch();  // the download failed
  CHECK(chip.flash.count("espnow2mqtt/way_back") == 0);
}

TEST(a_bridge_that_needed_low_power_on_wifi_keeps_it_on_a_cable) {
  if (!OVER_USB)
    return;
  World world;
  CHECK_EQ(int{chip.max_tx_power}, 80);
  for (const auto &[saved, power] : {std::pair<uint8_t, int>{1, 80}, {2, 34}}) {
    chip.flash["espnow2mqtt/wifi_power"] = {saved};
    world.start();
    CHECK_EQ(int{chip.max_tx_power}, power);
  }
}

TEST(a_new_bridge_on_a_cable_finds_out_that_its_board_needs_low_power) {
  if (!OVER_USB)
    return;
  World world(2);
  int answers = 0;
  world.hears_bridge = [&](const Frame &) { answers++; };
  chip.loses = [](const Frame &) { return chip.max_tx_power > 34; };
  CHECK(world.pair(world.node(0)));
  CHECK(world.pair(world.node(1)));
  CHECK_EQ(int{chip.max_tx_power}, 34);
  CHECK(count_log("only at low power") == 1);
  CHECK(chip.flash["espnow2mqtt/wifi_power"] == Bytes{2});

  // From now on, the first answer arrives
  world.start();
  CHECK_EQ(int{chip.max_tx_power}, 34);
  world.run(5000);
  int lost = 0;
  chip.loses = [&](const Frame &) {
    lost += chip.max_tx_power > 34;
    return chip.max_tx_power > 34;
  };
  answers = 0;
  world.run(60000);
  CHECK(answers > 0);
  CHECK_EQ(lost, 0);
}

TEST(a_bridge_on_a_cable_with_a_good_board_stays_at_full_power) {
  if (!OVER_USB)
    return;
  World world;
  CHECK(world.pair(world.node()));
  Node &node = world.node();
  // Now and then something disturbs the radio for a moment, and some answers are lost for longer
  int low = 0;
  uint32_t random = 1;
  chip.loses = [&](const Frame &) {
    low += chip.max_tx_power < 80;
    random = random * 1103515245 + 12345;
    return (random >> 16) % 4 == 0;
  };
  for (int i = 0; i < 200; i++) {
    REQUIRE(node.session->set_value(LEVEL, static_cast<float>(i)).ok());
    world.run(1000);
  }
  CHECK(low > 0);
  CHECK_EQ(int{chip.max_tx_power}, 80);
  CHECK(chip.flash.count("espnow2mqtt/wifi_power") == 0);
}

TEST(a_bridge_on_a_cable_tries_full_power_again_on_another_channel) {
  if (!OVER_USB)
    return;
  World world;
  CHECK(world.pair(world.node()));
  chip.flash["espnow2mqtt/wifi_power"] = {2};
  world.start();
  CHECK_EQ(int{chip.max_tx_power}, 34);
  world.program().component.changed_channel();
  CHECK_EQ(int{chip.max_tx_power}, 80);
  CHECK(chip.flash["espnow2mqtt/wifi_power"] == Bytes{0});
}

TEST(the_health_of_a_bridge_says_that_it_sends_with_low_power) {
  World world;
  const auto says_low = [] { return chip.retained[PREFIX + kHealthPart].find(R"("low_power":true)") != std::string::npos; };
  world.run(61000);
  CHECK(!says_low());
  if (OVER_USB || OVER_ETHERNET) {
    chip.flash["espnow2mqtt/wifi_power"] = {2};
    world.start();
  } else {
    chip.max_tx_power = 34;  // as WifiPower does it
  }
  world.run(61000);
  CHECK(says_low());
}

TEST(the_other_power_has_to_win_more_often) {
  using esphome::espnow2mqtt::Power;
  esphome::espnow2mqtt::AnswerPower power;
  CHECK(!power.confirmed(Power::LOW));
  CHECK(!power.confirmed(Power::LOW));
  CHECK(!power.confirmed(Power::FULL));
  CHECK(!power.confirmed(Power::LOW));
  CHECK(power.confirmed(Power::LOW));
  CHECK(power.usual() == Power::LOW);
  // And back
  CHECK(!power.confirmed(Power::FULL));
  CHECK(!power.confirmed(Power::FULL));
  CHECK(power.confirmed(Power::FULL));
  CHECK(power.usual() == Power::FULL);
}

TEST(a_bridge_on_wifi_writes_its_channel_only_when_it_changes) {
  if (OVER_USB)
    return;
  World world;
  world.run(1000);
  int writes = 0;
  chip.write_fails = [&](const std::string &key) {
    writes += key == "espnow2mqtt/channel";
    return false;
  };
  world.run(5 * 60 * 1000);
  CHECK_EQ(writes, 0);
}

TEST(a_bridge_without_its_cable_answers_no_device) {
  if (!OVER_USB)
    return;
  World world;
  Node &node = world.node();
  REQUIRE(world.pair(node));
  chip.cable = false;
  world.run(12 * 1000);
  CHECK_EQ(chip.retained[AVAILABILITY], std::string("offline"));
  CHECK(node.session->add_event(BUTTON, 0).ok());
  world.run(1000);
  CHECK(!node.session->idle());
  chip.cable = true;
  CHECK(world.run_until([&] { return node.session->idle(); }, 5000));
  world.run(500);
  CHECK_EQ(chip.retained[AVAILABILITY], std::string("online"));
  CHECK_EQ(count_published(node.topic("event/button"), R"({"event_type":"press"})"), 1u);
  CHECK(is_useful(world, node));
  CHECK_EQ(world.restarts, 0);
}

TEST(a_computer_that_does_not_read_blocks_no_device) {
  if (!OVER_USB)
    return;
  for (const uint32_t pause : {3000, 30000}) {
    World world(2);
    REQUIRE(world.pair(world.node(0)));
    REQUIRE(world.pair(world.node(1)));
    world.from_home(LINKS, link_nodes(world), true);
    world.run(1000);
    chip.computer_reads = false;
    world.run(pause);
    CHECK(press(world) == true);
    chip.computer_reads = true;
    world.run(5000);
    CHECK_EQ(world.restarts, 0);
    CHECK(is_useful(world, world.node(1)));
    CHECK_EQ(chip.retained[AVAILABILITY], std::string("online"));
  }
}

TEST(a_device_forgotten_just_before_the_broker_goes_does_not_stay) {
  if (!OVER_USB)
    return;
  World world;
  Node &node = world.node();
  REQUIRE(world.pair(node));
  world.run(1000);
  world.from_home(node.topic("set/e2m_forget"), "PRESS");
  REQUIRE(world.run_until([&] { return chip.flash.count(node.record()) == 0; }, 1000));
  chip.broker_up = false;
  world.run(5000);
  CHECK(chip.retained.count(node.discovery()) == 1);
  chip.broker_up = true;
  world.run(2000);
  CHECK(chip.retained.count(node.discovery()) == 0);
}

TEST(a_noisy_cable_loses_and_repeats_nothing) {
  if (!OVER_USB)
    return;
  World world;
  Node &node = world.node();
  REQUIRE(world.pair(node));
  world.run(1000);
  chip.published.clear();
  constexpr size_t PRESSES = 30;
  uint32_t ms = 0;
  for (size_t i = 0; i < PRESSES; i++) {
    CHECK(node.session->add_event(BUTTON, 0).ok());
    for (int j = 0; j < 500; j++) {
      world.run(1);
      if (++ms % 7 == 0 && !chip.usb_to_computer.empty())
        chip.usb_to_computer[ms % chip.usb_to_computer.size()] ^= 1 << (ms % 8);
      if (ms % 11 == 0 && !chip.usb_to_bridge.empty())
        chip.usb_to_bridge.erase(chip.usb_to_bridge.begin() + ms % chip.usb_to_bridge.size());
    }
  }
  world.run(5000);
  CHECK_EQ(count_notices(node, Notice::GaveUp), 0u);
  CHECK_EQ(count_published(node.topic("event/button"), R"({"event_type":"press"})"), PRESSES);
  CHECK_EQ(world.restarts, 0);
}

TEST(a_board_that_fails_at_full_power_joins_the_wifi_at_low_power) {
  using esphome::espnow2mqtt::Power;
  esphome::espnow2mqtt::PowerChoice choice;
  CHECK(choice.current() == Power::FULL);
  // The install page gives up after the second attempt, so the second one has low power
  CHECK(choice.failed());
  CHECK(choice.current() == Power::LOW);
  choice.joined();
  // After a restart, the first attempt has it
  esphome::espnow2mqtt::PowerChoice restarted;
  restarted.set_proven(Power::LOW);
  CHECK(restarted.current() == Power::LOW);
  CHECK(!restarted.restart());
  CHECK(restarted.current() == Power::LOW);
}

TEST(a_wrong_password_does_not_leave_a_board_at_low_power) {
  using esphome::espnow2mqtt::Power;
  esphome::espnow2mqtt::PowerChoice choice;
  CHECK(choice.failed());
  CHECK(choice.restart());
  CHECK(choice.current() == Power::FULL);
}

TEST(a_router_that_refuses_for_a_moment_does_not_cost_range) {
  using esphome::espnow2mqtt::Power;
  esphome::espnow2mqtt::PowerChoice choice;
  choice.joined();
  CHECK(!choice.failed());
  CHECK(!choice.failed());
  choice.joined();
  CHECK(!choice.failed());
  CHECK(!choice.failed());
  // But a board that got worse still gets its chance, and goes back if that doesn't help
  CHECK(choice.failed());
  CHECK(choice.current() == Power::LOW);
  CHECK(choice.failed());
  CHECK(choice.current() == Power::FULL);
}

TEST(the_led_is_off_at_first_and_keeps_its_state_after_a_restart) {
  World world;
  CHECK(!world.program().led.is_output);
  CHECK(chip.client_topics.count(LED) == 0);
  CHECK(chip.retained[STATE].find("\"led\"") == std::string::npos);

  world.has_led = true;
  world.start();
  CHECK(world.program().led.is_output);
  CHECK(world.program().led.on == false);
  world.run(4000);
  CHECK(chip.retained[STATE].find("\"led\":\"OFF\"") != std::string::npos);

  for (const bool on : {true, false}) {
    const std::string text = on ? "ON" : "OFF";
    world.from_home(LED, text);
    world.run(100);
    CHECK(world.program().led.on == on);
    CHECK(chip.retained[STATE].find("\"led\":\"" + text + "\"") != std::string::npos);
    world.start();
    CHECK(world.program().led.on == on);
    world.run(4000);
    CHECK(chip.retained[STATE].find("\"led\":\"" + text + "\"") != std::string::npos);
  }

  // Also after a lost connection, an old retained command does nothing
  chip.broker_up = false;
  world.run(100);
  chip.retained[LED] = "ON";
  chip.broker_up = true;
  world.run(4000);
  CHECK(world.program().led.on == false);
  CHECK_EQ(world.restarts, 0);
}

TEST(the_led_works_without_flash_until_a_restart) {
  World world;
  world.has_led = true;
  world.start();
  world.run(4000);
  chip.write_fails = [](const std::string &key) { return key == "espnow2mqtt/led"; };
  world.from_home(LED, "ON");
  world.run(100);
  CHECK(world.program().led.on == true);
  CHECK_EQ(count_log("Can't save the state of the LED"), 1u);
  CHECK_EQ(world.restarts, 0);
}

namespace {

// Runs the action set_led, and returns what it says
std::string set_led(World &world, int pin, bool inverted = false) {
  world.program().component.set_led(pin, inverted);
  CHECK(world.run_until([&] { return world.program().component.led_done(); }, 5000));
  world.run(500);
  return world.program().component.led_error();
}

bool state_has(const std::string &part) { return chip.retained[STATE].find(part) != std::string::npos; }

}  // namespace

TEST(home_assistant_sets_the_pin_of_the_led) {
  World world(1, true, !OVER_USB);
  if (!OVER_USB)
    CHECK_EQ(world.connect_mqtt(BROKER_HOST, USER, PASSWORD), "");
  world.run(4000);
  CHECK(chip.pins.empty());

  // An LED that lights up when its pin is low
  int blinks = 0;
  bool lit = false;
  world.program().component.set_led(8, true);
  while (!world.program().component.led_done()) {
    world.run(20);
    const bool now_lit = !chip.pins.at(8);
    blinks += now_lit && !lit;
    lit = now_lit;
  }
  world.run(500);
  CHECK_EQ(blinks, 3);
  CHECK_EQ(world.program().component.led_error(), "");
  CHECK(chip.pins.at(8));
  CHECK(state_has(R"("led":"OFF","led_pin":8,"led_inverted":true)"));
  world.from_home(LED, "ON");
  world.run(100);
  CHECK(!chip.pins.at(8));

  world.start();
  CHECK(!chip.pins.at(8));
  world.run(5000);
  CHECK(state_has(R"("led":"ON","led_pin":8)"));

  // Another pin leaves the first one alone
  CHECK_EQ(set_led(world, 2), "");
  CHECK(chip.pins == (std::map<int, bool>{{2, false}}));
  CHECK(state_has(R"("led":"OFF","led_pin":2,"led_inverted":false)"));

  CHECK_EQ(set_led(world, -1), "");
  CHECK(chip.pins.empty());
  CHECK(!state_has("led"));
  CHECK(chip.client_topics.count(LED) == 0);
  CHECK_EQ(set_led(world, -1), "");
  world.start();
  CHECK(chip.pins.empty());
  CHECK_EQ(world.restarts, 0);
}

TEST(the_pin_of_the_led_can_be_set_again) {
  World world;
  CHECK_EQ(set_led(world, 8), "");
  CHECK(!chip.pins.at(8));
  // The other way round, before and after a restart
  world.program().component.set_led(8, true);
  world.run(3000);
  CHECK_EQ(world.program().component.led_error(), "");
  CHECK(chip.pins.at(8));
  world.start();
  CHECK(chip.pins.at(8));
  CHECK_EQ(set_led(world, 8), "");
  CHECK(!chip.pins.at(8));
  // Back to it after another pin, and after no pin
  CHECK_EQ(set_led(world, 2), "");
  CHECK_EQ(set_led(world, 8), "");
  CHECK_EQ(set_led(world, -1), "");
  CHECK_EQ(set_led(world, 8), "");
  CHECK(chip.pins == (std::map<int, bool>{{8, false}}));
}

namespace {

std::string set_color_led(World &world, int pin) {
  world.program().component.set_color_led(pin);
  CHECK(world.run_until([&] { return world.program().component.led_done(); }, 5000));
  world.run(500);
  return world.program().component.led_error();
}

const std::map<int, std::vector<uint8_t>> DARK = {{8, {0, 0, 0}}};
const std::map<int, std::vector<uint8_t>> WHITE = {{8, {16, 16, 16}}};

}  // namespace

TEST(home_assistant_sets_the_pin_of_a_color_led) {
  World world(1, true, !OVER_USB);
  if (!OVER_USB)
    CHECK_EQ(world.connect_mqtt(BROKER_HOST, USER, PASSWORD), "");
  world.run(4000);
  int blinks = 0;
  bool lit = false;
  world.program().component.set_color_led(8);
  while (!world.program().component.led_done()) {
    world.run(20);
    const bool now_lit = chip.colors == WHITE;
    blinks += now_lit && !lit;
    lit = now_lit;
  }
  world.run(500);
  CHECK_EQ(blinks, 3);
  CHECK_EQ(world.program().component.led_error(), "");
  CHECK(chip.colors == DARK);
  CHECK(chip.pins.empty());
  CHECK(state_has(R"("led":"OFF","led_pin":8,"led_inverted":false,"led_color":true)"));
  world.from_home(LED, "ON");
  world.run(100);
  CHECK(chip.colors == WHITE);

  // The LED keeps its color during a restart, and then shows its switch
  world.start();
  CHECK(chip.colors == WHITE);
  world.run(5000);
  CHECK(state_has(R"("led":"ON","led_pin":8)"));
  CHECK(state_has(R"("led_color":true)"));
  world.from_home(LED, "OFF");
  world.run(100);
  CHECK(chip.colors == DARK);

  // The power was off, so the LED must get its color again
  world.from_home(LED, "ON");
  world.run(100);
  chip.colors = DARK;
  world.start();
  CHECK(chip.colors == WHITE);
  world.run(5000);
  world.from_home(LED, "OFF");
  world.run(100);

  // The pin is free again for a plain LED, and the other way around
  CHECK_EQ(set_led(world, 8), "");
  CHECK(chip.pins == (std::map<int, bool>{{8, false}}));
  CHECK(!state_has("led_color"));
  CHECK_EQ(set_color_led(world, 8), "");
  CHECK(chip.pins.empty());

  world.from_home(LED, "ON");
  world.run(100);
  CHECK(chip.colors == WHITE);
  CHECK_EQ(set_led(world, -1), "");
  CHECK(chip.colors == DARK);
  CHECK(!state_has("led"));
  CHECK(set_color_led(world, 9).find("BOOT") != std::string::npos);
  CHECK_EQ(world.restarts, 0);
}

TEST(a_color_led_that_can_not_start) {
  World world;
  CHECK_EQ(set_led(world, 2), "");
  chip.rmt_fails = true;
  CHECK(set_color_led(world, 8).find("log says why") != std::string::npos);
  CHECK(!state_has("led"));
  CHECK_EQ(count_log("Can't use the color LED"), 1u);
  // The last one that worked is still in flash
  world.start();
  world.run(5000);
  CHECK(state_has(R"("led_pin":2)"));
}

TEST(a_color_led_from_the_yaml) {
  World world;
  world.color_led_pin = 8;
  world.start();
  world.run(5000);
  CHECK(chip.colors == DARK);
  CHECK(state_has(R"("led":"OFF")"));
  CHECK(!state_has("led_pin"));
  CHECK(set_led(world, 2).find("YAML") != std::string::npos);
  world.from_home(PERMIT_JOIN, "ON");
  int blinks = 0;
  bool lit = false;
  for (int i = 0; i < 500; i++) {
    world.run(20);
    const bool now_lit = chip.colors == WHITE;
    blinks += now_lit && !lit;
    lit = now_lit;
  }
  CHECK_EQ(blinks, 5);
}

TEST(the_led_can_not_be_on_a_pin_that_the_board_needs) {
  World world;
  CHECK_EQ(set_led(world, 8), "");
  for (const auto &[pin, part] : std::map<int, std::string>{
           {9, "BOOT"}, {11, "flash"}, {14, "flash"}, {18, "USB"}, {19, "USB"}, {20, "serial"}, {21, "serial"},
           {22, "no pin"}, {264, "no pin"}}) {
    CHECK(set_led(world, pin).find(part) != std::string::npos);
    CHECK(chip.pins == (std::map<int, bool>{{8, false}}));
  }
  world.has_led = true;
  world.start();
  CHECK(set_led(world, 8).find("YAML") != std::string::npos);
  CHECK(chip.pins.empty());
}

TEST(a_pin_that_stops_the_bridge_is_gone_after_the_restart) {
  World world;
  CHECK_EQ(set_led(world, 8), "");
  world.program().component.set_led(5, false);
  world.run(900);
  CHECK(chip.pins.count(5) == 1);
  world.start();
  CHECK(chip.pins == (std::map<int, bool>{{8, false}}));
}

namespace {

using Pins = std::vector<int>;

// Runs the action set_antenna, and returns what it says
std::string set_antenna(World &world, const Pins &low, const Pins &high) {
  auto &component = world.program().component;
  CHECK_EQ(component.set_antenna(low, high), component.antenna_error().empty());
  world.run(500);
  return component.antenna_error();
}

}  // namespace

TEST(home_assistant_chooses_the_antenna) {
  World world(1, true, !OVER_USB);
  if (!OVER_USB)
    CHECK_EQ(world.connect_mqtt(BROKER_HOST, USER, PASSWORD), "");
  world.run(4000);
  const std::map<int, bool> external{{3, false}, {10, true}}, built_in{{3, false}, {10, false}};
  CHECK(!state_has("antenna"));

  // It isn't kept before the second time
  CHECK_EQ(set_antenna(world, {3}, {10}), "");
  CHECK(chip.pins == external);
  CHECK(!state_has("antenna"));
  world.run(50000);
  CHECK_EQ(set_antenna(world, {3}, {10}), "");
  CHECK(state_has(R"("antenna_low":[3],"antenna_high":[10])"));
  world.run(120000);
  CHECK(chip.pins == external);
  world.start();
  CHECK(chip.pins == external);
  world.run(5000);
  CHECK(state_has(R"("antenna_low":[3],"antenna_high":[10])"));

  // Without a second time, it goes back
  CHECK_EQ(set_antenna(world, {3, 10}, {}), "");
  CHECK(chip.pins == built_in);
  CHECK(state_has(R"("antenna_high":[10])"));
  world.run(61000);
  CHECK(chip.pins == external);
  // Now it is the first time again
  CHECK_EQ(set_antenna(world, {3, 10}, {}), "");
  world.start();
  CHECK(chip.pins == external);

  CHECK_EQ(set_antenna(world, {3, 10}, {}), "");
  CHECK_EQ(set_antenna(world, {3, 10}, {}), "");
  CHECK(chip.pins == built_in);
  world.start();
  CHECK(chip.pins == built_in);

  for (int i = 0; i < 2; i++)
    CHECK_EQ(set_antenna(world, {}, {}), "");
  CHECK(chip.pins.empty());
  world.run(5000);
  CHECK(!state_has("antenna"));
  world.start();
  CHECK(chip.pins.empty());
  CHECK_EQ(world.restarts, 0);
}

TEST(another_antenna_starts_its_own_minute) {
  World world;
  CHECK_EQ(set_antenna(world, {3}, {10}), "");
  world.run(40000);
  CHECK_EQ(set_antenna(world, {}, {4}), "");
  CHECK(chip.pins == (std::map<int, bool>{{4, true}}));
  world.run(40000);
  CHECK(chip.pins == (std::map<int, bool>{{4, true}}));
  // Back to the one from flash, which needs no second time
  CHECK_EQ(set_antenna(world, {}, {}), "");
  CHECK(chip.pins.empty());
  world.run(61000);
  CHECK(chip.pins.empty());
}

TEST(the_antenna_can_not_be_on_a_pin_that_the_board_needs) {
  World world;
  CHECK_EQ(set_led(world, 8), "");
  const std::map<int, bool> led{{8, false}};
  for (const auto &[pin, part] : std::map<int, std::string>{
           {-1, "no pin"}, {8, "already"}, {9, "BOOT"}, {14, "flash"}, {18, "USB"}, {20, "serial"}, {259, "no pin"}}) {
    CHECK(set_antenna(world, {3, pin}, {}).find(part) != std::string::npos);
    CHECK(set_antenna(world, {3}, {pin}).find(part) != std::string::npos);
    CHECK(chip.pins == led);
  }
  CHECK(set_antenna(world, {3}, {3}).find("same time") != std::string::npos);
  CHECK(set_antenna(world, {2, 3, 4}, {5, 6}).find("at most") != std::string::npos);
  CHECK(chip.pins == led);

  // Neither can the LED be on a pin of the antenna, until the antenna lets go of it
  CHECK_EQ(set_antenna(world, {3}, {}), "");
  CHECK(set_led(world, 3).find("already") != std::string::npos);
  CHECK_EQ(set_antenna(world, {}, {}), "");
  CHECK_EQ(set_led(world, 3), "");

  chip.write_fails = [](const std::string &key) { return key == "espnow2mqtt/antenna"; };
  CHECK_EQ(set_antenna(world, {4}, {}), "");
  CHECK(set_antenna(world, {4}, {}).find("flash") != std::string::npos);
  CHECK(chip.pins.count(4) == 0);
}

namespace {

// How often the LED on this pin goes on within 10 seconds
int flashes(World &world, int pin) {
  int count = 0;
  bool lit = chip.pins.at(pin);
  for (int i = 0; i < 500; i++) {
    world.run(20);
    count += chip.pins.at(pin) && !lit;
    lit = chip.pins.at(pin);
  }
  return count;
}

}  // namespace

TEST(the_led_shows_what_is_wrong_and_then_its_switch_again) {
  World world;
  CHECK_EQ(set_led(world, 8), "");
  for (const bool on : {false, true}) {
    world.from_home(LED, on ? "ON" : "OFF");
    world.run(100);
    CHECK_EQ(flashes(world, 8), 0);

    chip.broker_up = false;
    world.run(14000);
    CHECK_EQ(chip.pins.at(8), on);
    world.run(2000);
    CHECK_EQ(flashes(world, 8), 10);
    chip.wifi_up = chip.cable = false;
    world.run(OVER_USB ? 10000 : 100);  // until the silence tells
    CHECK_EQ(flashes(world, 8), 40);

    chip.wifi_up = chip.cable = chip.broker_up = true;
    world.run(5000);
    CHECK_EQ(flashes(world, 8), 0);
    CHECK_EQ(chip.pins.at(8), on);
  }

  world.from_home(PERMIT_JOIN, "ON");
  world.run(100);
  CHECK_EQ(flashes(world, 8), 5);
  // The switch still works, but shows only afterwards
  world.from_home(LED, "OFF");
  CHECK_EQ(flashes(world, 8), 5);
  CHECK(state_has(R"("led":"OFF")"));
  world.from_home(PERMIT_JOIN, "OFF");
  world.run(100);
  CHECK_EQ(flashes(world, 8), 0);
  CHECK(!chip.pins.at(8));

  // Without an LED there is nothing to show
  CHECK_EQ(set_led(world, -1), "");
  chip.wifi_up = false;
  world.run(20000);
  CHECK(chip.pins.empty());
}

TEST(an_update_over_the_cable) {
  if (!OVER_USB)
    return;
  World world;
  CHECK(world.computer.info.find(std::string("\"manifest\":\"") + MANIFEST + "\"") != std::string::npos);
  Node &node = world.node();
  CHECK(world.pair(node));

  const auto ask = [&](UsbRequest request, const Bytes &values) {
    const uint16_t number = world.computer.ask(request, values);
    CHECK(world.run_until([&] { return world.computer.answers.count(number) > 0; }, 5000));
    return world.computer.answers[number];
  };
  const auto start = [&](uint32_t size, const std::string &md5) {
    Writer values(4 + md5.size());
    values.u32(size);
    values.bytes(check::text(md5));
    return ask(UsbRequest::StartUpdate, *std::move(values).finish());
  };
  const auto write = [&](uint32_t offset, const std::string &data) {
    Writer values(4 + data.size());
    values.u32(offset);
    values.bytes(check::text(data));
    return ask(UsbRequest::WriteUpdate, *std::move(values).finish());
  };

  const std::string firmware = "firmware 1.3.0 " + std::string(4985, 'x');
  const std::string md5 = "12205a15f682aea5a35423932b763fbe", other_md5(32, '0');
  CHECK_EQ(start(1000000, md5), "The firmware is too big for the bridge");
  CHECK_EQ(start(5000, "short"), "The bridge can't install the update");
  CHECK_EQ(write(0, "firmware"), "The bridge can't install the update");
  CHECK_EQ(start(5000, md5), "");
  CHECK_EQ(write(0, "a picture"), "This is no firmware for this chip");

  // Not all of it, a part that is missing, and more than all
  CHECK_EQ(start(5000, md5), "");
  CHECK_EQ(ask(UsbRequest::FinishUpdate, {}), "The bridge can't install the update");
  CHECK_EQ(start(5000, md5), "");
  CHECK_EQ(write(4096, firmware.substr(4096)), "The bridge can't install the update");
  CHECK_EQ(start(100, md5), "");
  CHECK_EQ(write(0, firmware.substr(0, 4096)), "The bridge can't install the update");

  CHECK_EQ(start(5000, other_md5), "");
  CHECK_EQ(write(0, firmware.substr(0, 4096)), "");
  CHECK_EQ(write(4096, firmware.substr(4096)), "");
  CHECK_EQ(ask(UsbRequest::FinishUpdate, {}), "The firmware arrived damaged");
  world.run(1000);
  CHECK_EQ(world.restarts, 0);

  // The way back is only for a firmware that arrives
  const auto has_way_back = [] { return chip.flash.count("espnow2mqtt/way_back") == 1; };
  CHECK_EQ(ask(UsbRequest::LeaveUsb, {}), "");
  CHECK(has_way_back());
  CHECK_EQ(start(5000, md5), "");
  CHECK(has_way_back());
  CHECK_EQ(write(4096, firmware.substr(4096)), "The bridge can't install the update");
  CHECK(!has_way_back());
  CHECK_EQ(ask(UsbRequest::LeaveUsb, {}), "");

  // Without the computer, it can't go on
  CHECK_EQ(start(5000, md5), "");
  CHECK_EQ(write(0, firmware.substr(0, 4096)), "");
  world.computer.hang_up();
  CHECK(world.run_until([&] { return world.computer.is_open(); }, 20000));
  world.run(1000);
  CHECK_EQ(write(4096, firmware.substr(4096)), "The bridge can't install the update");
  CHECK(!has_way_back());

  // The devices keep working during the update
  CHECK_EQ(ask(UsbRequest::LeaveUsb, {}), "");
  CHECK_EQ(start(5000, md5), "");
  CHECK_EQ(write(0, firmware.substr(0, 4096)), "");
  CHECK(node.session->add_event(BUTTON, 0).ok());
  CHECK_EQ(write(4096, firmware.substr(4096)), "");
  world.run(100);
  CHECK_EQ(count_published(node.topic("event/button"), R"({"event_type":"press"})"), 1u);
  CHECK_EQ(ask(UsbRequest::FinishUpdate, {}), "");
  world.computer.hang_up();
  world.run(100);
  CHECK_EQ(world.restarts, 0);
  CHECK(has_way_back());
  CHECK(world.run_until([&] { return world.restarts == 1; }, 2000));
  CHECK_EQ(chip.new_firmware, firmware);
  world.run(5000);
  CHECK(world.computer.info.find("\"version\":\"1.3.0\"") != std::string::npos);
  CHECK_EQ(chip.retained[AVAILABILITY], "online");
  CHECK(node.session->paired());
}

// The firmware as the website has it, with the project's signature
std::string signed_firmware(const Signer &project, const std::string &version) {
  const Bytes image = check::text("firmware " + version + " " + std::string(5000, 'x') + "\n");
  const Bytes all = sealed(image, bridge_manifest(image, version), project);
  return {all.begin(), all.end()};
}

// Returns what the bridge says at the end
std::string install(World &world, const std::string &firmware) {
  const std::string md5 = esphome::ota::md5_of(firmware);
  Writer start(4 + md5.size());
  start.u32(firmware.size());
  start.bytes(check::text(md5));
  CHECK_EQ(ask(world, UsbRequest::StartUpdate, *std::move(start).finish()), "");
  for (size_t at = 0; at < firmware.size(); at += 4096) {
    const std::string part = firmware.substr(at, 4096);
    Writer write(4 + part.size());
    write.u32(at);
    write.bytes(Bytes(part.begin(), part.end()));
    CHECK_EQ(ask(world, UsbRequest::WriteUpdate, *std::move(write).finish()), "");
  }
  return ask(world, UsbRequest::FinishUpdate, {});
}

TEST(a_bridge_with_a_signed_firmware_takes_only_signed_updates) {
  if (!OVER_USB)
    return;
  const Signer project, stranger;
  esphome::espnow2mqtt::trust_update_key(project.public_key());
  const std::string unsigned_firmware = "firmware 9.0.0 " + std::string(5000, 'x') + "\n";
  World world;
  chip.apps[0x10] = signed_firmware(project, kLibraryVersion);
  world.start();
  world.run(5000);

  CHECK_EQ(ask(world, UsbRequest::LeaveUsb, {}), "");
  CHECK_EQ(install(world, unsigned_firmware), "The firmware isn't signed, so the bridge doesn't install it");
  CHECK_EQ(chip.flash.count("espnow2mqtt/way_back"), 0u);
  CHECK_EQ(chip.next_app, 0x10u);
  CHECK(!chip.apps[0x11].starts_with("firmware"));
  CHECK_EQ(install(world, signed_firmware(stranger, "9.0.0")),
           "The firmware isn't signed with a key that the bridge trusts");
  std::string changed = signed_firmware(project, "9.0.0");
  changed[100]++;
  CHECK_EQ(install(world, changed), "Somebody changed the firmware after it was signed, or it arrived damaged");
  CHECK_EQ(install(world, signed_firmware(project, "0.1.0")), "The firmware is older than the one on the bridge");
  // Also if the bridge can't check its own firmware any more
  const std::string own = std::exchange(chip.apps[0x10], "");
  CHECK_EQ(install(world, unsigned_firmware), "The firmware isn't signed, so the bridge doesn't install it");
  chip.apps[0x10] = own;
  world.run(10000);
  CHECK_EQ(world.restarts, 0);

  // A refused one doesn't stand in the way of the next one, and that can get another one again
  for (const char *version : {kLibraryVersion, "9.0.0", "9.0.1"}) {
    const int restarts = world.restarts;
    CHECK_EQ(install(world, signed_firmware(project, version)), "");
    CHECK(world.run_until([&] { return world.restarts == restarts + 1; }, 2000));
    world.run(5000);
    CHECK(world.computer.info.find(std::string("\"version\":\"") + version + "\"") != std::string::npos);
  }
}

TEST(a_bridge_without_a_signature_of_its_own_takes_any_firmware) {
  if (!OVER_USB)
    return;
  const Signer project, stranger;
  esphome::espnow2mqtt::trust_update_key(project.public_key());
  // Somebody built it, or signed it with a key that it doesn't trust
  for (const std::string &own : {std::string("firmware 1.2.3 x\n"), signed_firmware(stranger, "1.2.3")}) {
    for (const std::string &next : {std::string("firmware 1.3.0 x\n"), signed_firmware(project, "1.3.0")}) {
      World world;
      chip.apps[0x10] = own;
      world.start();
      world.run(5000);
      CHECK_EQ(install(world, next), "");
      CHECK(world.run_until([&] { return world.restarts == 1; }, 2000));
      CHECK_EQ(chip.app, 0x11u);
    }
  }
}

TEST(a_bridge_starts_and_gets_updates_even_if_its_check_crashes) {
  if (!OVER_USB)
    return;
  const Signer project;
  esphome::espnow2mqtt::trust_update_key(project.public_key());
  World world;
  chip.apps[0x10] = signed_firmware(project, "1.2.3");
  chip.crashes_on_read = true;
  world.start();
  CHECK_EQ(world.restarts, 1);
  world.run(5000);
  CHECK(world.computer.is_open());
  CHECK_EQ(install(world, "firmware 9.0.0 x\n"), "");
  CHECK(world.run_until([&] { return chip.app == 0x11; }, 2000));

  // It tries again at each start, so a crash from something else doesn't turn the check off for good
  World other;
  chip.apps[0x10] = signed_firmware(project, "1.2.3");
  chip.crashes_on_read = true;
  other.start();
  chip.crashes_on_read = false;
  other.start();
  other.run(5000);
  CHECK_EQ(install(other, "firmware 9.0.0 x\n"), "The firmware isn't signed, so the bridge doesn't install it");

  // A brownout or the reset button in the middle of it is no crash
  chip.loses_power_on_read = true;
  other.start();
  CHECK_EQ(other.restarts, 2);
  other.run(5000);
  CHECK_EQ(install(other, "firmware 9.0.0 x\n"), "The firmware isn't signed, so the bridge doesn't install it");
}

TEST(a_bridge_goes_back_to_a_firmware_from_before_the_signatures) {
  if (!OVER_USB)
    return;
  const Signer project;
  esphome::espnow2mqtt::trust_update_key(project.public_key());
  World world;
  chip.apps[0x10] = "firmware 0.43.1 x\n";
  CHECK_EQ(ask(world, UsbRequest::LeaveUsb, {}), "");
  CHECK_EQ(install(world, signed_firmware(project, "9.0.0")), "");
  chip.usb = false;  // the new one is for Wi-Fi
  chip.broker_up = false;
  CHECK(world.run_until([&] { return world.restarts == 1; }, 2000));
  CHECK_EQ(chip.app, 0x11u);
  CHECK(world.run_until([&] { return world.restarts == 2; }, 6 * 60 * 1000));
  CHECK_EQ(chip.app, 0x10u);
}

TEST(a_bridge_does_not_go_back_to_what_it_downloaded_over_the_old_firmware) {
  if (!OVER_USB)
    return;
  const auto has_way_back = [] { return chip.flash.count("espnow2mqtt/way_back") == 1; };
  World world;
  chip.usb = false;
  world.start();
  CHECK(world.program().component.prepare_switch());
  world.program().component.begin_update();  // of the firmware for USB, which goes to the other half
  CHECK(has_way_back());
  chip.usb = true;
  chip.next_app = 0x11;
  world.start();
  world.run(5000);
  CHECK(has_way_back());
  // The next one goes to where the old firmware is
  Writer start(4 + 32);
  start.u32(5000);
  start.bytes(check::text(std::string(32, '0')));
  CHECK_EQ(ask(world, UsbRequest::StartUpdate, *std::move(start).finish()), "");
  CHECK(!has_way_back());
  chip.cable = false;
  world.start();  // a power cut
  world.run(20 * 60 * 1000);
  CHECK_EQ(world.restarts, 0);
  CHECK_EQ(chip.app, 0x11u);
}

TEST(a_bridge_can_change_back_at_once) {
  if (!OVER_USB)
    return;
  World world;
  chip.usb = false;
  world.start();
  CHECK(world.program().component.prepare_switch());
  chip.usb = true;
  chip.next_app = 0x11;
  world.start();
  world.run(5000);
  // Before it is sure of the cable. This one is the old firmware now
  CHECK_EQ(ask(world, UsbRequest::LeaveUsb, {}), "");
  CHECK_EQ(install(world, "firmware 1.3.0 x\n"), "");
  CHECK_EQ(chip.flash.count("espnow2mqtt/way_back"), 1u);
  chip.usb = false;
  chip.broker_up = false;
  CHECK(world.run_until([&] { return world.restarts == 1; }, 2000));
  CHECK_EQ(chip.app, 0x10u);
  CHECK(world.run_until([&] { return world.restarts == 2; }, 6 * 60 * 1000));
  CHECK_EQ(chip.app, 0x11u);
}

TEST(devices_get_their_answers_at_once) {
  // The loop runs every 16 ms by itself, and a device on a battery keeps its radio on until the answer
  World world(5);
  for (size_t i = 0; i < 5; i++)
    REQUIRE(world.pair(world.node(i)));
  world.run(3000);
  const auto time_to_answer = [&](size_t devices) {
    for (size_t i = 0; i < devices; i++)
      CHECK(world.node(i).session->add_event(BUTTON, 0).ok());
    const uint64_t start = chip.now;
    CHECK(world.run_until(
        [&] {
          for (size_t i = 0; i < devices; i++) {
            if (!world.node(i).session->idle())
              return false;
          }
          return true;
        },
        1000));
    return chip.now - start;
  };
  time_to_answer(5);  // the first event after a while takes another exchange
  CHECK(time_to_answer(1) < 16);
  CHECK(time_to_answer(5) < 16);
}

// Says how many milliseconds an update of 100 KB takes. hears_bridge gets each frame of it.
uint64_t update_a_device(bool takes_long_frames, const std::string &report, std::function<void(const Frame &)> hears_bridge,
                         int highest_rate = WIFI_PHY_RATE_11M_L) {
  const Signer owner;
  World world;
  Node &node = world.node(0);
  node.config.description.product = "node";
  node.config.description.build = 1;
  node.config.update_key = owner.public_key();
  node.config.takes_long_frames = takes_long_frames;
  node.session.emplace(std::move(*DeviceSession::boot(node.config, node.flash)));
  CHECK(world.pair(node));

  const Bytes image(100000, 0x5a);
  Manifest manifest;
  manifest.product = "node";
  manifest.version = "2.0.0";
  manifest.build = 2;
  manifest.size = image.size();
  Sha256 hash;
  hash.add(image);
  manifest.sha256 = *hash.finish();
  const Bytes unsigned_manifest = *encode(manifest);
  manifest.signature =
      owner.sign(ByteView(unsigned_manifest).first(unsigned_manifest.size() - manifest.signature.size()));
  const auto put = [&](const std::string &topic, ByteView data) {
    world.from_home(topic, std::string(data.begin(), data.end()), true);
  };
  for (uint32_t i = 0; i * kFirmwareBlock < image.size(); i++)
    put(block_topic("node", 2, i), ByteView(image).skip(i * kFirmwareBlock).first(kFirmwareBlock));
  put(manifest_topic("node"), *encode(manifest));
  world.run(3000);

  world.from_home(node.topic("set/e2m_update"), "INSTALL");
  world.hears_bridge = std::move(hears_bridge);
  chip.highest_rate = highest_rate;
  const uint64_t start = chip.now;
  CHECK(world.run_until([&] { return node.updated; }, 60000));
  CHECK(node.firmware == image);
  const uint64_t took = chip.now - start;
  world.run(1000);
  // The fake radio needs a millisecond for each frame
  const auto says = [&](const std::string &part) {
    return std::any_of(chip.published.begin(), chip.published.end(), [&](const Chip::Message &message) {
      return message.topic == node.topic("download") && message.payload.find(part) != std::string::npos;
    });
  };
  CHECK(says(report));
  CHECK(chip.rates.empty());
  return took;
}

TEST(the_frames_of_an_update_follow_each_other_without_a_pause) {
  size_t with_data = 0;
  const uint64_t took = update_a_device(false, R"("fast":100,"normal":0,"again":0,"relayed":0,"mbit_11":4)", [&](const Frame &frame) {
    CHECK(frame.bytes.size() <= kMaxFrame);
    const bool has_data = frame.bytes.size() == kMaxLongFrame - kLongFirmwareChunk + kFirmwareChunk;
    with_data += has_data;
    CHECK_EQ(chip.rates.count(frame.to) > 0, has_data);
  });
  CHECK_EQ(with_data, 500u);
  // 500 frames in 100 answers. With a pause between any two, it would take 1000 ms. The blocks come slower over a cable.
  if (!OVER_USB)
    CHECK(took < 800);
}

TEST(only_the_data_of_an_update_goes_in_long_frames_and_at_a_high_rate) {
  size_t long_frames = 0;
  const uint64_t took = update_a_device(true, R"("long_fast":50,)", [&](const Frame &frame) {
    const bool is_long = frame.bytes.size() > kMaxFrame;
    long_frames += is_long;
    CHECK_EQ(chip.rates.count(frame.to) > 0, is_long);
  });
  CHECK_EQ(long_frames, 100u);
  if (!OVER_USB)
    CHECK(took < 500);
}

TEST(an_update_goes_at_the_highest_rate_that_gets_through) {
  std::map<int, size_t> long_frames, short_frames;
  const auto count = [&](const Frame &frame) {
    const bool is_long = frame.bytes.size() > kMaxFrame;
    if (is_long || frame.bytes.size() == kMaxLongFrame - kLongFirmwareChunk + kFirmwareChunk)
      ++(is_long ? long_frames : short_frames)[chip.rates.count(frame.to) ? chip.rates.at(frame.to) : WIFI_PHY_RATE_1M_L];
  };
  update_a_device(true, R"("mbit_11":0,)", count, WIFI_PHY_RATE_5M_L);
  CHECK(long_frames[WIFI_PHY_RATE_5M_L] >= 90);

  // At the lowest rate, a long frame only goes to a device that asks for a single one
  long_frames.clear();
  short_frames.clear();
  update_a_device(true, R"("mbit_11":0,"mbit_5":0,)", count, WIFI_PHY_RATE_1M_L);
  CHECK(long_frames[WIFI_PHY_RATE_1M_L] < 10);
  CHECK(short_frames[WIFI_PHY_RATE_1M_L] >= 450);
}

TEST(the_bridge_repeats_the_last_frame_of_an_answer_that_the_radio_does_not_confirm) {
  // The first try of the last frame of each fifth answer gets lost. So the device never has to ask
  // again, and the rate stays.
  Bytes lost;
  int long_frames = 0, repeats = 0;
  const auto lose = [&](const Frame &) {
    chip.loses = [&](const Frame &frame) {
      if (frame.bytes.size() <= kMaxFrame)
        return false;
      if (frame.bytes == lost) {
        ++repeats;
        return false;
      }
      if (++long_frames % 10 != 0)
        return false;
      lost = frame.bytes;
      return true;
    };
  };
  update_a_device(true, R"("again":0,)", lose);
  CHECK_EQ(repeats, 10);
}
