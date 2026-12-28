// Runs the ESPHome component of a device on a simulated chip, against the library's real bridge.

#include <cstdarg>

#include "espnow2mqtt_device.h"
#include "world.h"

using namespace esphome;
using espnow2mqtt_device::Espnow2MqttDevice;

namespace {

/// One start of the chip, with the YAML's entities
struct Boot {
  sensor::Sensor temperature;
  binary_sensor::BinarySensor contact;
  switch_::Switch relay;
  switch_::Switch saves_battery;
  number::Number level;
  event::Event button;
  deep_sleep::DeepSleepComponent sleep;
  logger::Logger log;
  Espnow2MqttDevice device;

  explicit Boot(e2m::WakeReason reason = e2m::WakeReason::Reset, bool live_log = false) {
    world->started_at = world->now;
    world->reason = reason;
    world->radio = false;
    world->to_device.clear();
    logged.clear();
    App.restarts = false;
    this->button.types = {"press", "hold"};
    logger::global_logger = &this->log;
    this->device.listen_to_log(true, live_log);
  }
  ~Boot() { logger::global_logger = nullptr; }

  void add_all() {
    this->device.add("temperature", &this->temperature);
    this->device.add("contact", &this->contact);
    this->device.add("relay", &this->relay);
    this->device.add("level", &this->level);
    this->device.add("button", &this->button);
  }
  void sleep_when_delivered() {
    this->device.set_deep_sleep(&this->sleep, 6 * 60 * 60000);
    this->device.set_sleep_when_delivered(true);
  }

  /// Returns how long it took until the device wants to sleep, or all of the time
  uint32_t run(uint32_t limit_ms) {
    const uint64_t since = world->now;
    while (world->now - since < limit_ms && !this->sleep.sleeps && !App.restarts) {
      world->keep(world->bridge->tick(world->now));
      this->device.loop();
      this->sleep.loop();
      ++world->now;
    }
    return static_cast<uint32_t>(world->now - since);
  }
  /// What ESPHome does before deep sleep. False if it ran out of time
  bool shut_down() {
    bool done = false;
    for (int i = 0; i < 5000 && !(done = this->device.teardown()); ++i)
      ++world->now;
    this->device.on_powerdown();
    CHECK(!world->radio);
    return done;
  }
};

/// Pairs a device that is always on, or one that sleeps
void pair(bool sleeps) {
  world->mqtt("espnow2mqtt/bridge/set/permit_join", "ON");
  Boot boot;
  boot.add_all();
  if (sleeps)
    boot.sleep_when_delivered();
  boot.device.setup();
  boot.temperature.publish_state(20);
  boot.contact.publish_state(false);
  boot.run(sleeps ? 60000 : 5000);
  CHECK_EQ(world->states("temperature").size(), size_t{1});
  CHECK_EQ(boot.sleep.sleeps, sleeps);
  boot.shut_down();
  world->published.clear();
}

struct Test {
  World here;
  Test() { world = &this->here; }
  ~Test() { world = nullptr; }
};

}  // namespace

uint32_t esphome::millis() { return static_cast<uint32_t>(world->now - world->started_at); }

void esphome::log(const char *format, ...) {
  char line[256];
  va_list args;
  va_start(args, format);
  vsnprintf(line, sizeof line, format, args);
  va_end(args);
  logged.emplace_back(line);
}

void esphome::warn(const char *tag, const char *format, ...) {
  char line[256];
  va_list args;
  va_start(args, format);
  vsnprintf(line, sizeof line, format, args);
  va_end(args);
  logged.emplace_back(line);
  if (logger::global_logger != nullptr)
    logger::global_logger->write(ESPHOME_LOG_LEVEL_WARN, tag, line);
}

TEST(states_from_before_and_after_the_start_arrive) {
  Test test;
  pair(false);
  Boot boot;
  boot.add_all();
  boot.contact.publish_state(true);  // before setup(), as from a restored state
  boot.temperature.publish_state(21.4567f);
  boot.device.setup();
  boot.run(2000);
  CHECK(world->states("contact") == Strings{"ON"});
  CHECK(world->states("temperature") == Strings{"21.5"});  // as accurate as the YAML says
  boot.temperature.publish_state(22);
  boot.run(2000);
  CHECK_EQ(world->state("temperature"), std::string("22"));
  boot.temperature.publish_state(NAN);
  boot.run(2000);
  CHECK_EQ(world->states("temperature").size(), size_t{3});  // unknown is a state, too
  CHECK(!boot.sleep.sleeps);
}

TEST(a_command_reports_what_the_entity_made_of_it) {
  Test test;
  pair(false);
  Boot boot;
  boot.add_all();
  boot.relay.publish_state(false);
  boot.level.publish_state(30);
  boot.level.traits.max = 50;
  boot.device.setup();
  boot.run(2000);
  world->published.clear();

  world->mqtt(PREFIX + "set/relay", "ON");
  boot.run(2000);
  CHECK(boot.relay.state);
  CHECK_EQ(world->state("relay"), std::string("ON"));

  boot.relay.write_state = [](bool) {};  // for example an interlock
  world->mqtt(PREFIX + "set/relay", "OFF");
  boot.run(2000);
  CHECK(boot.relay.state);
  CHECK_EQ(world->state("relay"), std::string("ON"));

  world->mqtt(PREFIX + "set/level", "40");
  boot.run(2000);
  CHECK_EQ(world->state("level"), std::string("40"));
}

TEST(a_sleeping_device_measures_before_it_starts_the_radio) {
  Test test;
  pair(true);
  Boot boot(e2m::WakeReason::Timer);
  boot.add_all();
  boot.sleep_when_delivered();
  boot.device.setup();
  boot.contact.publish_state(true);
  boot.run(1000);
  CHECK(!world->radio);
  CHECK(!boot.sleep.sleeps);

  boot.temperature.publish_state(19);
  CHECK(boot.run(5000) < 300);
  CHECK(boot.sleep.sleeps);
  CHECK(world->states("temperature") == Strings{"19"});
  CHECK(world->states("contact") == Strings{"ON"});
  CHECK(boot.shut_down());
}

TEST(a_sleeping_device_turns_the_radio_off_when_all_has_arrived) {
  Test test;
  pair(true);
  world->radio_start_ms = 60;
  const auto wake = [](Boot &boot) {
    boot.add_all();
    boot.sleep_when_delivered();
    boot.device.setup();
    boot.temperature.publish_state(19);
    boot.contact.publish_state(true);
  };
  {
    Boot boot(e2m::WakeReason::Timer);
    wake(boot);
    CHECK(boot.run(5000) < 70);
    CHECK(boot.shut_down());
  }
  // What a command does can publish something a moment later
  world->mqtt(PREFIX + "set/relay", "ON");
  Boot boot(e2m::WakeReason::Timer);
  wake(boot);
  CHECK(boot.run(5000) >= 60 + 50);
  CHECK(boot.relay.state);
}

TEST(a_contact_that_wakes_the_device_does_not_wait_for_a_slow_sensor) {
  Test test;
  pair(true);
  Boot boot(e2m::WakeReason::Pin);
  boot.add_all();
  boot.sleep_when_delivered();
  boot.device.setup();
  boot.run(20);
  CHECK(!world->radio);
  boot.contact.publish_state(true);
  boot.run(300);
  CHECK_EQ(world->state("contact"), std::string("ON"));
  CHECK(!boot.sleep.sleeps);

  boot.temperature.publish_state(19);
  CHECK(boot.run(5000) < 300);
  CHECK(boot.sleep.sleeps);
  CHECK(world->states("temperature") == Strings{"19"});
  CHECK(world->states("contact") == Strings{"ON"});
}

TEST(home_assistant_gets_an_optional_entity_after_its_first_value) {
  Test test;
  saved_preferences.clear();
  const auto start = [](Boot &boot) {
    boot.device.add("temperature", &boot.temperature);
    boot.device.make_optional();
    boot.device.add("contact", &boot.contact);
    boot.device.make_optional();
    boot.device.add("relay", &boot.relay);
    boot.device.setup();
  };
  const auto is_known = [](const std::string &key) {
    const std::string topic = "homeassistant/device/espnow2mqtt_246f28a1b2c3/config";
    const Strings all = world->on(topic);
    return !all.empty() && all.back().find("state/" + key) != std::string::npos;
  };

  world->mqtt("espnow2mqtt/bridge/set/permit_join", "ON");
  {
    Boot boot;
    start(boot);
    boot.run(1000);
    CHECK(!world->radio);  // so that it pairs with the right entities
    boot.temperature.publish_state(NAN);
    boot.relay.publish_state(false);
    boot.run(1000);
    CHECK(!world->radio);
    boot.temperature.publish_state(21);
    boot.run(5000);
    CHECK(is_known("temperature"));
    CHECK(is_known("relay"));
    CHECK(!is_known("contact"));
    CHECK_EQ(world->state("temperature"), std::string("21"));
    CHECK_EQ(world->state("relay"), std::string("OFF"));
    world->mqtt(PREFIX + "set/relay", "ON");  // the ids fit, though one entity is missing
    boot.run(3000);
    CHECK(boot.relay.state);

    boot.contact.publish_state(true);
    CHECK(boot.run(5000) < 3000);
    CHECK(App.restarts);
    boot.shut_down();
  }
  {
    Boot boot;
    start(boot);
    boot.run(3000);
    CHECK(is_known("temperature"));  // also without a value, once it had one
    CHECK(is_known("contact"));
    boot.contact.publish_state(false);
    boot.run(3000);
    CHECK_EQ(world->state("contact"), std::string("OFF"));
    CHECK(!App.restarts);

    // Somebody took the temperature sensor off. The bridge still has the device, so it isn't paired again
    boot.device.pair();
    boot.run(50000);
    CHECK(!App.restarts);
    boot.run(20000);
    CHECK(App.restarts);
    boot.shut_down();
  }
  // After that, it looks at what is connected now
  Boot boot;
  start(boot);
  boot.run(1000);
  CHECK(!world->radio);
  boot.contact.publish_state(true);
  boot.run(10000);
  CHECK(is_known("contact"));
  CHECK(!is_known("temperature"));
  CHECK_EQ(world->state("contact"), std::string("ON"));
  CHECK(!App.restarts);
}

TEST(a_device_can_pair_before_it_knows_its_entities) {
  Test test;
  saved_preferences.clear();
  pair(false);
  const auto pairings = [] {
    return std::count_if(logged.begin(), logged.end(),
                         [](const std::string &line) { return line.find("looking for a bridge") != std::string::npos; });
  };
  Boot boot;
  boot.device.add("temperature", &boot.temperature);
  boot.device.make_optional();
  boot.device.setup();
  boot.run(1000);
  boot.device.pair();
  CHECK_EQ(pairings(), 0);
  boot.temperature.publish_state(21);
  boot.run(4000);
  CHECK_EQ(pairings(), 1);
}

TEST(a_device_without_any_optional_entity_starts_anyway) {
  Test test;
  saved_preferences.clear();
  world->mqtt("espnow2mqtt/bridge/set/permit_join", "ON");
  Boot boot;
  boot.device.add("temperature", &boot.temperature);
  boot.device.make_optional();
  boot.device.add("relay", &boot.relay);
  boot.device.setup();
  boot.device.dump_config();
  boot.relay.publish_state(true);
  boot.run(12000);
  CHECK_EQ(world->state("relay"), std::string("ON"));
}

TEST(a_switch_decides_if_the_device_sleeps) {
  Test test;
  const auto start = [](Boot &boot, bool on) {
    boot.device.add("temperature", &boot.temperature);
    boot.device.add("relay", &boot.relay);
    boot.sleep_when_delivered();
    boot.device.set_sleep_switch(&boot.relay);
    boot.relay.publish_state(on);  // ESPHome restores it before
    boot.device.setup();
  };
  world->mqtt("espnow2mqtt/bridge/set/permit_join", "ON");
  {
    Boot boot;
    start(boot, false);
    boot.temperature.publish_state(20);
    CHECK_EQ(boot.run(20000), 20000u);
    CHECK(boot.sleep.prevent);
    world->mqtt(PREFIX + "set/relay", "ON");
    boot.run(3000);
    CHECK(App.restarts);
    CHECK(boot.shut_down());
    CHECK_EQ(world->state("relay"), std::string("ON"));
  }
  {
    Boot boot;
    start(boot, true);
    boot.temperature.publish_state(21);
    boot.run(20000);
    CHECK(boot.sleep.sleeps);
    CHECK(!App.restarts);
    boot.shut_down();
  }
  // The command waits until it wakes
  world->mqtt(PREFIX + "set/relay", "OFF");
  Boot boot(e2m::WakeReason::Timer);
  start(boot, true);
  boot.temperature.publish_state(22);
  boot.run(20000);
  CHECK(App.restarts);
  CHECK(!boot.sleep.sleeps);
  CHECK(boot.shut_down());
  CHECK_EQ(world->state("relay"), std::string("OFF"));
}

TEST(a_device_can_send_in_long_range_mode) {
  Test test;
  pair(false);
  for (const bool long_range : {false, true}) {
    Boot boot;
    boot.add_all();
    boot.device.set_long_range(long_range);
    boot.device.setup();
    boot.run(2000);
    CHECK_EQ(world->long_range, long_range);
    CHECK_EQ(world->sent_long_range, long_range);
  }
}

TEST(a_switch_decides_if_the_device_is_a_relay) {
  Test test;
  const auto start = [](Boot &boot, bool relays, bool sleeps) {
    boot.device.add("relay", &boot.relay);
    boot.sleep_when_delivered();
    boot.device.set_sleep_switch(&boot.saves_battery);
    boot.device.set_relay_switch(&boot.relay);
    boot.relay.publish_state(relays);
    boot.saves_battery.publish_state(sleeps);
    boot.device.setup();
    logged.clear();
    boot.device.dump_config();
    return std::count(logged.begin(), logged.end(), "  Relay: YES") == 1;
  };
  world->mqtt("espnow2mqtt/bridge/set/permit_join", "ON");
  {
    Boot boot;
    CHECK(!start(boot, false, false));
    boot.run(5000);
    // Somebody changes both, and one of them back before the restart
    world->mqtt(PREFIX + "set/relay", "ON");
    for (int i = 0; i < 3000 && !boot.relay.state; i++)
      boot.run(1);
    CHECK(boot.relay.state);
    boot.saves_battery.publish_state(true);
    boot.saves_battery.publish_state(false);
    CHECK(!App.restarts);
    boot.run(3000);
    CHECK(App.restarts);
    CHECK(boot.shut_down());
  }
  {
    Boot boot;
    CHECK(start(boot, true, false));
    CHECK_EQ(boot.run(20000), 20000u);
    CHECK(!App.restarts);
    CHECK(boot.shut_down());
  }
  Boot boot;
  CHECK(!start(boot, true, true));  // it has to be on all the time
}

TEST(a_press_from_before_the_start_does_not_wait_for_the_readings) {
  Test test;
  pair(true);
  Boot boot(e2m::WakeReason::Pin);
  boot.add_all();
  boot.sleep_when_delivered();
  boot.button.trigger("press");  // from deep_sleep's on_wake, which runs before setup()
  boot.device.setup();
  boot.run(500);
  CHECK(world->on(PREFIX + "event/button") == Strings{"{\"event_type\":\"press\"}"});
  CHECK(!boot.sleep.sleeps);  // it still has to measure
}

TEST(a_button_alone_sends_its_press_and_sleeps) {
  Test test;
  const auto start = [](Boot &boot) {
    boot.device.add("button", &boot.button);
    boot.sleep_when_delivered();
    boot.device.setup();
  };
  world->mqtt("espnow2mqtt/bridge/set/permit_join", "ON");
  Boot first;
  start(first);
  first.run(60000);
  CHECK(first.sleep.sleeps);
  CHECK(first.shut_down());
  CHECK(world->on(PREFIX + "event/button").empty());

  Boot pressed(e2m::WakeReason::Pin);
  pressed.button.trigger("press");
  start(pressed);
  CHECK(pressed.run(5000) < 300);
  CHECK(pressed.sleep.sleeps);
  CHECK(pressed.shut_down());
  CHECK_EQ(world->on(PREFIX + "event/button").size(), size_t{1});
}

TEST(a_broken_sensor_does_not_hold_back_the_others) {
  Test test;
  pair(true);
  Boot boot(e2m::WakeReason::Timer);
  boot.add_all();
  boot.sleep_when_delivered();
  boot.device.setup();
  boot.contact.publish_state(true);
  boot.run(20000);
  CHECK(!boot.sleep.sleeps);
  boot.sleep.begin_sleep();  // run_duration is over
  CHECK(boot.shut_down());
  CHECK(world->states("contact") == Strings{"ON"});
  CHECK(world->states("temperature").empty());
}

TEST(home_assistant_gets_the_warnings_and_errors_of_the_log) {
  Test test;
  pair(false);
  Boot boot;
  // A sensor that fails in its setup(), which runs before the one of the device
  boot.log.write(ESPHOME_LOG_LEVEL_ERROR, "component", "sht4x was marked as failed");
  boot.add_all();
  boot.device.setup();
  boot.run(5000);
  // ESPHome says this after every slow step, and nobody needs it without a cable
  boot.log.write(ESPHOME_LOG_LEVEL_WARN, "component", "sht4x took a long time for an operation (63 ms), max is 30 ms");
  boot.log.write(ESPHOME_LOG_LEVEL_WARN, "sht4x", "No answer");
  boot.log.write(ESPHOME_LOG_LEVEL_WARN, "component", "sht4x cleared Warning flag");
  boot.log.write(3, "sht4x", "For the cable only");
  // What ESPHome hides from a terminal, also in a line that was cut off
  boot.log.write(ESPHOME_LOG_LEVEL_WARN, "wifi", "No network '\033[8mhall\033[28m' (\033[8mkey\033[28m) here");
  boot.log.write(ESPHOME_LOG_LEVEL_WARN, "wifi", "Too long: \033[8mhal");
  boot.run(70000);
  CHECK(world->on(PREFIX + "log") == (Strings{R"({"level":"error","text":"component: sht4x was marked as failed"})",
                                             R"({"level":"warning","text":"sht4x: No answer"})",
                                             R"({"level":"warning","text":"wifi: No network '(hidden)' ((hidden)) here"})",
                                             R"x({"level":"warning","text":"wifi: Too long: (hidden)"})x"}));

  // What the device says about a bridge that doesn't answer is no reason for another packet
  world->in_range = false;
  const size_t before = logged.size();
  boot.temperature.publish_state(21);
  boot.run(3 * 60000);
  CHECK(logged.size() > before);
  world->in_range = true;
  boot.run(3 * 60000);
  CHECK_EQ(world->on(PREFIX + "log").size(), size_t{4});
}

TEST(the_whole_log_arrives_while_its_switch_is_on) {
  Test test;
  world->mqtt("espnow2mqtt/bridge/set/permit_join", "ON");
  Boot boot(e2m::WakeReason::Reset, true);
  boot.add_all();
  boot.device.setup();
  boot.temperature.publish_state(20);
  boot.run(5000);
  CHECK(world->states("live_log") == Strings{"OFF"});
  boot.log.write(ESPHOME_LOG_LEVEL_DEBUG, "sensor", "'Temperature': Sending state 20.0");
  boot.run(61000);
  CHECK(world->on(PREFIX + "log").empty());

  world->mqtt(PREFIX + "set/live_log", "ON");
  boot.run(3000);
  boot.log.write(3, "app", "Running");
  boot.log.write(4, "sht4x", "Address: 0x44");
  boot.log.write(ESPHOME_LOG_LEVEL_DEBUG, "sensor", "'Temperature': Sending state 20.0");
  boot.log.write(6, "i2c", "Too much for anybody");
  boot.log.write(ESPHOME_LOG_LEVEL_WARN, "component", "sht4x took a long time for an operation (63 ms), max is 30 ms");
  boot.run(2000);
  CHECK(world->on(PREFIX + "log") ==
        (Strings{R"({"level":"info","text":"app: Running"})", R"({"level":"info","text":"sht4x: Address: 0x44"})",
                 R"({"level":"debug","text":"sensor: 'Temperature': Sending state 20.0"})",
                 R"({"level":"warning","text":"component: sht4x took a long time for an operation (63 ms), max is 30 ms"})"}));

  world->mqtt(PREFIX + "set/live_log", "OFF");
  boot.run(3000);
  boot.log.write(3, "app", "Running");
  boot.run(61000);
  CHECK_EQ(world->on(PREFIX + "log").size(), size_t{4});
}

TEST(a_sleeping_device_says_a_warning_before_it_sleeps) {
  Test test;
  pair(true);
  for (int wake = 0; wake < 3; ++wake) {
    Boot boot(e2m::WakeReason::Timer);
    boot.log.write(ESPHOME_LOG_LEVEL_WARN, "sht4x", "No answer");
    boot.add_all();
    boot.sleep_when_delivered();
    boot.device.setup();
    boot.temperature.publish_state(20 + wake);
    boot.contact.publish_state(false);
    boot.run(60000);
    CHECK(boot.sleep.sleeps);
    CHECK(boot.shut_down());
    // Once, and not after every wake
    CHECK(world->on(PREFIX + "log") == Strings{R"({"level":"warning","text":"sht4x: No answer"})"});
    world->now += 60000;
  }
}

TEST(a_device_without_an_answer_sleeps_anyway) {
  Test test;
  pair(true);
  world->in_range = false;
  Boot boot(e2m::WakeReason::Timer);
  boot.add_all();
  boot.sleep_when_delivered();
  boot.device.setup();
  boot.temperature.publish_state(19);
  boot.contact.publish_state(true);
  CHECK(boot.run(20000) < 20000);
  CHECK(boot.sleep.sleeps);
  boot.shut_down();
}

TEST(a_device_wakes_sooner_if_home_assistant_does_not_have_its_values) {
  Test test;
  pair(true);
  // 0 if it is that of the YAML
  const auto sleep_minutes = [](bool in_time = true) {
    Boot boot(e2m::WakeReason::Timer);
    boot.add_all();
    boot.sleep_when_delivered();
    boot.device.setup();
    boot.contact.publish_state(true);
    if (in_time)
      boot.temperature.publish_state(19);
    boot.run(20000);
    boot.shut_down();
    return boot.sleep.duration_ms.value_or(0) / 60000;
  };
  world->in_range = false;
  CHECK_EQ(sleep_minutes(), 1u);
  CHECK_EQ(sleep_minutes(false), 2u);  // run_duration is over before the device can try
  world->in_range = true;
  CHECK_EQ(sleep_minutes(), 0u);
  CHECK_EQ(world->state("contact"), std::string("ON"));
}

TEST(pairing_keeps_a_device_awake) {
  Test test;
  Boot boot;
  boot.add_all();
  boot.sleep_when_delivered();
  boot.device.setup();
  boot.run(1000);
  CHECK(boot.sleep.prevent);
  boot.sleep.begin_sleep();  // run_duration is over, but it still looks for a bridge
  boot.run(10000);
  CHECK(!boot.sleep.sleeps);
  world->mqtt("espnow2mqtt/bridge/set/permit_join", "ON");
  boot.run(10000);
  CHECK(!boot.sleep.prevent);
  CHECK(boot.sleep.sleeps);
  boot.temperature.publish_state(18);
  boot.contact.publish_state(false);
  CHECK(boot.shut_down());
  CHECK(world->states("temperature") == Strings{"18"});
}

TEST(the_area_of_the_config_reaches_home_assistant) {
  const auto device_of = [](const char *area) -> std::string {
    Test test;
    world->mqtt("espnow2mqtt/bridge/set/permit_join", "ON");
    Boot boot;
    boot.add_all();
    if (area)
      boot.device.set_area(area);
    boot.device.setup();
    boot.run(3000);
    const Strings configs = world->on("homeassistant/device/espnow2mqtt_246f28a1b2c3/config");
    CHECK(!configs.empty());
    return configs.empty() ? "" : configs.back().substr(0, configs.back().find("\"origin\""));
  };
  CHECK(device_of("Kitchen").find(R"("suggested_area":"Kitchen")") != std::string::npos);
  CHECK(device_of(nullptr).find("suggested_area") == std::string::npos);
}

TEST(an_action_from_before_the_start_still_runs) {
  Test test;
  pair(false);
  Boot boot;
  boot.add_all();
  espnow2mqtt_device::CallAction<> action;
  action.set_parent(&boot.device);
  action.set_action("light.toggle");
  action.set_entity_id("light.desk");
  action.play();
  boot.device.setup();
  boot.run(2000);
  const Strings calls = world->on(PREFIX + "call");
  REQUIRE(calls.size() == 1);
  CHECK(calls[0].find("light.toggle") != std::string::npos);
  CHECK(calls[0].find("light.desk") != std::string::npos);
}

TEST(an_action_takes_its_data_and_its_templates_along) {
  Test test;
  pair(false);
  Boot boot;
  boot.add_all();
  boot.device.setup();
  boot.run(2000);
  espnow2mqtt_device::CallAction<> action;
  action.set_parent(&boot.device);
  action.set_action("notify.phone");
  action.add_json("title", "\"Air\"");
  action.add_data("level", [] { return 3; });
  action.add_template("message", "It is {{ humidity }} % in the {{ room }}");
  action.add_template("lambda", [] { return std::string("{{ room }}"); });
  action.add_variable("humidity", [] { return 45.5f; });
  action.add_variable("room", [] { return "hall"; });
  action.play();
  boot.run(2000);
  const Strings calls = world->on(PREFIX + "call");
  REQUIRE(calls.size() == 1);
  // The data is a text inside the message, so its quotes have a backslash
  std::string data;
  for (const char c : calls[0]) {
    if (c != '\\')
      data += c;
  }
  const std::string templates = R"("data_template":[{"message":"It is {{ humidity }} % in the {{ room }}",)"
                                R"("lambda":"{{ room }}"},{"humidity":45.5,"room":"hall"}])";
  CHECK(data.find(R"({"title":"Air","level":3,)" + templates + "}") != std::string::npos);
}

TEST(a_siren_sounds_as_long_as_it_should) {
  Test test;
  world->mqtt("espnow2mqtt/bridge/set/permit_join", "ON");
  Boot boot;
  espnow2mqtt_device::Siren siren("Siren", "");
  siren.add_tone("alarm");
  siren.add_tone("chime");
  siren.set_has_volume(true);
  Trigger<std::string, float> turn_on;
  Trigger<> turn_off;
  Strings heard;
  turn_on.on_trigger = [&](const std::string &tone, float volume) {
    heard.push_back(tone + " " + std::to_string(std::lround(volume * 100)));
  };
  turn_off.on_trigger = [&] { heard.push_back("off"); };
  siren.set_triggers(&turn_on, &turn_off);
  boot.device.add("siren", &siren);
  boot.device.setup();
  const auto run = [&](int ms) {
    for (; ms > 0; --ms) {
      boot.run(1);
      siren.run_timeouts();
    }
  };
  run(5000);
  CHECK_EQ(world->state("siren"), std::string(R"({"state":"OFF","tone":"alarm","volume":100})"));

  world->mqtt(PREFIX + "set/siren", "ON,volume=50,duration=3,tone=chime");
  run(2000);
  CHECK(heard == Strings{"chime 50"});
  CHECK(world->state("siren").find(R"("state":"ON")") != std::string::npos);
  run(2000);
  CHECK((heard == Strings{"chime 50", "off"}));
  CHECK(world->state("siren").find(R"("state":"OFF")") != std::string::npos);

  // A new command without a duration ends the old one
  world->mqtt(PREFIX + "set/siren", "ON,duration=3");
  run(1000);
  world->mqtt(PREFIX + "set/siren", "ON,tone=alarm");
  run(5000);
  CHECK((heard == Strings{"chime 50", "off", "chime 50", "alarm 50"}));
}

TEST(a_robot_does_its_tasks_and_says_what_it_does) {
  Test test;
  world->mqtt("espnow2mqtt/bridge/set/permit_join", "ON");
  Boot boot;
  espnow2mqtt_device::Vacuum vacuum("Robot", "");
  Trigger<> start, dock, locate;
  Trigger<std::string> speed;
  Strings heard;
  start.on_trigger = [&] { heard.push_back("start"); vacuum.set_state("cleaning"); };
  dock.on_trigger = [&] { heard.push_back("dock"); };
  locate.on_trigger = [&] { heard.push_back("locate"); };
  speed.on_trigger = [&](const std::string &name) { heard.push_back(name); };
  vacuum.add_task("start", &start);
  vacuum.add_task("dock", &dock);
  vacuum.add_task("locate", &locate);
  vacuum.add_fan_speed("Quiet");
  vacuum.add_fan_speed("Turbo");
  vacuum.set_fan_speed_trigger(&speed);
  boot.device.add("robot", &vacuum);
  espnow2mqtt_device::LawnMower mower("Mower", "");
  Trigger<> mow;
  mow.on_trigger = [&] { heard.push_back("mow"); };
  mower.add_task("start", &mow);
  boot.device.add("mower", &mower);
  boot.device.setup();
  boot.run(5000);
  CHECK_EQ(world->state("robot"), std::string(R"({"state":null,"fan_speed":null})"));

  world->mqtt(PREFIX + "set/robot", "START");
  boot.run(2000);
  world->mqtt(PREFIX + "set/robot", "Turbo");
  world->mqtt(PREFIX + "set/robot", "CLEAN_SPOT");  // it can't
  boot.run(2000);
  CHECK_EQ(world->state("robot"), std::string(R"({"state":"cleaning","fan_speed":"Turbo"})"));
  world->mqtt(PREFIX + "set/robot", "LOCATE");
  boot.run(2000);
  world->mqtt(PREFIX + "set/robot", "DOCK");
  boot.run(2000);
  CHECK((heard == Strings{"start", "Turbo", "locate", "dock"}));
  // Only the robot knows if it returns
  CHECK_EQ(world->state("robot"), std::string(R"({"state":"cleaning","fan_speed":"Turbo"})"));
  vacuum.set_state("mowing");  // it can't
  vacuum.set_fan_speed("Loud");
  vacuum.set_state("docked");
  vacuum.set_fan_speed("Quiet");
  boot.run(2000);
  CHECK_EQ(world->state("robot"), std::string(R"({"state":"docked","fan_speed":"Quiet"})"));

  heard.clear();
  world->mqtt(PREFIX + "set/mower", "START");
  boot.run(2000);
  CHECK(heard == Strings{"mow"});
  mower.set_state("mowing");
  boot.run(2000);
  CHECK_EQ(world->state("mower"), std::string(R"({"state":"mowing"})"));
}

TEST(automations_get_states_and_messages_of_home_assistant) {
  Test test;
  world->mqtt("espnow2mqtt/bridge/set/permit_join", "ON");
  Boot boot;
  Trigger<std::string> on_state;
  Trigger<std::string> on_message;
  Strings states;
  Strings messages;
  on_state.on_trigger = [&](const std::string &state) { states.push_back(state); };
  on_message.on_trigger = [&](const std::string &message) { messages.push_back(message); };
  espnow2mqtt_device::Notifier notifier("Messages", "");
  notifier.set_trigger(&on_message);
  boot.device.add("messages", &notifier);
  boot.device.add_watch("weather.home", &on_state);
  boot.device.setup();
  boot.run(5000);
  CHECK(states == Strings{"unknown"});  // nobody shares it yet

  world->mqtt("statestream/weather/home/state", "sunny");
  boot.run(2000);
  world->mqtt("statestream/weather/home/state", "sunny");
  boot.run(2000);
  CHECK((states == Strings{"unknown", "sunny"}));

  const std::string story(1000, 'x');  // more than one packet can have
  world->mqtt(PREFIX + "set/messages", "Dinner is ready");
  world->mqtt(PREFIX + "set/messages", story);
  boot.run(2000);
  CHECK((messages == Strings{"Dinner is ready", story}));
}

TEST(automations_know_if_the_bridge_answers) {
  Test test;
  pair(false);
  Boot boot;
  Trigger<> on_connect;
  Trigger<> on_disconnect;
  Strings heard;
  on_connect.on_trigger = [&] { heard.push_back("there"); };
  on_disconnect.on_trigger = [&] { heard.push_back("gone"); };
  boot.device.set_on_connect(&on_connect);
  boot.device.set_on_disconnect(&on_disconnect);
  espnow2mqtt_device::ConnectedCondition<> connected;
  connected.set_parent(&boot.device);
  boot.add_all();
  CHECK(!connected.check());
  boot.device.setup();
  CHECK(boot.device.warns);
  boot.run(2000);
  CHECK(heard == Strings{"there"});
  CHECK(connected.check());
  CHECK(!boot.device.warns);

  // It asks at least once a minute, so it notices by itself
  world->in_range = false;
  boot.run(70000);
  CHECK((heard == Strings{"there", "gone"}));
  CHECK(!connected.check());
  CHECK(boot.device.warns);

  world->in_range = true;
  boot.run(70000);
  CHECK((heard == Strings{"there", "gone", "there"}));
  CHECK(!boot.device.warns);
}

TEST(the_id_of_a_tag_arrives) {
  Test test;
  world->mqtt("espnow2mqtt/bridge/set/permit_join", "ON");
  Boot boot;
  boot.device.set_scans_tags(true);
  boot.device.setup();
  boot.run(5000);
  boot.device.tag_scanned("04-A1-B2-C3");
  boot.run(2000);
  CHECK(world->on(PREFIX + "event/tag_scanner") == Strings{"{\"tag\":\"04-A1-B2-C3\"}"});
}

TEST(a_camera_sends_only_the_pictures_that_somebody_asked_for) {
  Test test;
  world->mqtt("espnow2mqtt/bridge/set/permit_join", "ON");
  Boot boot;
  camera::Camera camera;
  boot.device.add("camera", &camera);
  boot.device.setup();
  boot.run(5000);
  const auto pieces = [] { return world->on(PREFIX + "picture/camera").size(); };
  const std::string picture(5000, 'x');
  CHECK(camera.take(picture));  // it does that by itself
  boot.run(1000);
  CHECK_EQ(pieces(), size_t{0});

  boot.device.send_picture(&camera);
  CHECK(camera.asked());
  CHECK(camera.take(picture));
  boot.run(3);
  CHECK(!camera.take(picture));  // not while the last one is on its way
  boot.run(1000);
  CHECK_EQ(pieces(), size_t{25});
  CHECK(camera.take(picture));
  boot.run(1000);
  CHECK_EQ(pieces(), size_t{25});

  boot.device.send_picture(&camera);
  CHECK(camera.take(std::string(e2m::kMaxPicture + 1, 'x')));
  CHECK(logged.back().find("only 64 fit") != std::string::npos);
  boot.run(1000);
  CHECK_EQ(pieces(), size_t{25});
}

TEST(a_camera_on_a_battery_sleeps_after_its_picture) {
  Test test;
  world->mqtt("espnow2mqtt/bridge/set/permit_join", "ON");
  for (int start = 0; start < 2; ++start) {  // the first one pairs
    world->published.clear();
    Boot boot;
    camera::Camera camera;
    boot.device.add("camera", &camera);
    boot.sleep_when_delivered();
    boot.device.setup();
    boot.device.send_picture(&camera);
    boot.run(3000);
    CHECK(!boot.sleep.sleeps);  // the sensor needs a moment
    CHECK(camera.take(std::string(5000, 'x')));
    boot.run(10000);
    CHECK(boot.sleep.sleeps);
    CHECK_EQ(world->on(PREFIX + "picture/camera").size(), size_t{25});
    boot.shut_down();
  }
}

TEST(a_device_with_presence_is_home_until_its_time_is_over) {
  Test test;
  world->mqtt("espnow2mqtt/bridge/set/permit_join", "ON");
  Boot boot;
  espnow2mqtt_device::Presence presence("Car", "", 20);
  boot.device.add("car", &presence);
  boot.device.setup();
  boot.run(120000);
  CHECK(world->states("car") == Strings{"home"});  // although it has nothing to say
  world->in_range = false;
  boot.run(30000);
  CHECK((world->states("car") == Strings{"home", "not_home"}));
}

TEST(a_device_that_can_not_start_says_why_and_does_nothing) {
  Test test;
  Boot boot;
  boot.device.add("Not a key", &boot.temperature);
  boot.device.setup();
  CHECK(boot.device.is_failed());
  bool names_it = false;
  for (const std::string &line : logged)
    names_it = names_it || line.find("'Not a key'") != std::string::npos;
  CHECK(names_it);
  // ESPHome still calls these for a failed component
  boot.temperature.publish_state(1);
  boot.device.pair();
  CHECK(boot.device.teardown());
  boot.device.on_powerdown();
  boot.device.dump_config();
}
