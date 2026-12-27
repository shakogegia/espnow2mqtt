// Lights, covers, valves, locks, fans, thermostats, sirens, humidifiers, water heaters and robots:
// entities with several values.

#include <cmath>

#include "check.h"
#include "espnow2mqtt/attributes.h"
#include "espnow2mqtt/command_queue.h"
#include "espnow2mqtt/discovery.h"

using namespace e2m;

namespace {

const Mac kDevice = {0x24, 0x6f, 0x28, 0xa1, 0xb2, 0xc3};
const Mac kBridge = {0x34, 0x85, 0x18, 0x0d, 0x0e, 0x0f};

Entity make(EntityKind kind, std::vector<AttrSpec> attributes = {},
            std::optional<Range> range = std::nullopt) {
  Entity e;
  e.id = 1;
  e.kind = kind;
  e.key = "thing";
  e.name = "Thing";
  e.attributes = std::move(attributes);
  e.range = range;
  return e;
}

Entity light() {
  return make(EntityKind::Light,
              {{Attr::Brightness}, {Attr::ColorTemp}, {Attr::Color}, {Attr::Transition},
               {Attr::Effect, {"None", "Rainbow, slow"}}},
              Range{153, 500, 1});
}

Entity cover() {
  return make(EntityKind::Cover, {{Attr::Position}, {Attr::Tilt}, {Attr::Motion}});
}

Entity fan() {
  return make(EntityKind::Fan,
              {{Attr::Speed}, {Attr::Oscillating}, {Attr::Direction}, {Attr::Preset, {"auto"}}},
              Range{1, 4, 1});
}

Entity thermostat() {
  return make(EntityKind::Climate,
              {{Attr::Mode, {"off", "heat"}}, {Attr::Action}, {Attr::CurrentTemperature},
               {Attr::TargetTemperature}, {Attr::Preset, {"eco"}}},
              Range{5, 30, 0.5f});
}

Entity siren() {
  return make(EntityKind::Siren, {{Attr::Tone, {"Fire", "Doorbell, short"}}, {Attr::Volume}, {Attr::Duration}});
}

Entity humidifier() {
  return make(EntityKind::Humidifier,
              {{Attr::TargetHumidity}, {Attr::CurrentHumidity}, {Attr::Mode, {"Quiet, slow"}}, {Attr::Action}},
              Range{35, 75, 1});
}

Entity boiler() {
  return make(EntityKind::WaterHeater,
              {{Attr::On}, {Attr::Mode, {"off", "eco", "gas"}}, {Attr::CurrentTemperature}, {Attr::TargetTemperature}},
              Range{35, 65, 1});
}

Entity vacuum() {
  return make(EntityKind::Vacuum, {{Attr::Task, {"start", "pause", "stop", "dock", "clean_spot", "locate"}},
                                   {Attr::FanMode, {"quiet", "Turbo, loud"}}});
}

Entity mower() { return make(EntityKind::LawnMower, {{Attr::Task, {"dock", "start"}}}); }

Description with(Entity entity) {
  Description d;
  d.name = "Node";
  d.entities.push_back(std::move(entity));
  return d;
}

std::string state(const Entity& entity, Value value) {
  Result<std::vector<Message>> messages =
      report_messages(kDevice, with(entity), Report{{{1, std::move(value)}}});
  if (!messages || messages->size() != 1) return "(not one message)";
  CHECK(messages->front().retain && messages->front().is_value);
  return messages->front().payload;
}

bool gives(const Entity& entity, const char* text, const Attributes& expected) {
  Result<Value> value = parse_command(entity, text);
  return value && std::get<Attributes>(*value) == expected;
}

Error refusal(const Entity& entity) {
  Result<Bytes> encoded = encode(with(entity));
  return encoded ? Error::Truncated : encoded.error();
}

}  // namespace

TEST(attributes_encode_to_the_spec_layout) {
  Result<Bytes> report = encode(Report{{{9, Attributes{{Attr::On, true}, {Attr::Color, 0xFF8000}}}}});
  REQUIRE_OK(report);
  CHECK_EQ(*report, check::hex("01 09 06 02 01 0000803F 04 00807F4B"));

  Entity e = make(EntityKind::Light, {{Attr::Brightness}, {Attr::Effect, {"a", "b"}}});
  Description d = with(e);
  d.name = "";
  Result<Bytes> encoded = encode(d);
  REQUIRE_OK(encoded);
  CHECK_EQ(*encoded, check::hex("00 00 00 0000 01"
                                "01 09 05 7468696E67 05 5468696E67 80"
                                "02 02 00 05 02 01 61 01 62"));
}

TEST(descriptions_with_attributes_round_trip) {
  for (const Entity& e : {light(), cover(), fan(), thermostat(), siren(), humidifier(), boiler(), vacuum(), mower(),
                          make(EntityKind::Lock),
                          make(EntityKind::Valve, {{Attr::Motion}}),
                          make(EntityKind::Text, {}, Range{1, 20, 0})}) {
    Result<Bytes> encoded = encode(with(e));
    REQUIRE_OK(encoded);
    Result<Description> decoded = decode_description(*encoded);
    REQUIRE_OK(decoded);
    CHECK(*decoded == with(e));
  }
}

TEST(a_report_refuses_an_attribute_twice) {
  CHECK_ERROR(decode_report(check::hex("01 09 06 02 01 0000803F 01 00000000")), Error::BadValue);
}

TEST(descriptions_refuse_what_home_assistant_would) {
  CHECK(refusal(make(EntityKind::Light, {{Attr::Speed}}, Range{1, 4, 1})) == Error::BadAttribute);
  CHECK(refusal(make(EntityKind::Light, {{Attr::Brightness}, {Attr::Brightness}})) ==
        Error::BadAttribute);
  CHECK(refusal(make(EntityKind::Light, {{Attr::Brightness, {"a"}}})) == Error::BadAttribute);
  CHECK(refusal(make(EntityKind::Light, {{Attr::Effect}})) == Error::MissingOptions);
  CHECK(refusal(make(EntityKind::Light, {{Attr::ColorTemp}})) == Error::MissingRange);
  CHECK(refusal(make(EntityKind::Light, {{Attr::ColorTemp}}, Range{0, 500, 1})) ==
        Error::MissingRange);
  CHECK(refusal(make(EntityKind::Fan, {{Attr::Speed}}, Range{1, 1, 1})) == Error::MissingRange);
  CHECK(refusal(make(EntityKind::Fan, {{Attr::Preset, {"none"}}})) == Error::BadAttribute);
  CHECK(refusal(make(EntityKind::Climate)) == Error::MissingOptions);
  CHECK(refusal(make(EntityKind::Climate, {{Attr::Mode, {"warm"}}})) == Error::BadAttribute);
  CHECK(refusal(make(EntityKind::Climate, {{Attr::Mode, {"heat"}}, {Attr::TargetTemperature}},
                     Range{5, NAN, 1})) == Error::MissingRange);
  CHECK(refusal(make(EntityKind::Text, {}, Range{0, 64, 0})) == Error::MissingRange);
  CHECK(refusal(make(EntityKind::Sensor, {{Attr::Brightness}})) == Error::BadAttribute);
  CHECK(refusal(make(EntityKind::Siren, {{Attr::Tone, {"1"}}})) == Error::BadAttribute);
  CHECK(refusal(make(EntityKind::Humidifier)) == Error::BadAttribute);
  CHECK(refusal(make(EntityKind::Humidifier, {{Attr::TargetHumidity}})) == Error::MissingRange);
  CHECK(refusal(make(EntityKind::Humidifier, {{Attr::TargetHumidity}}, Range{30, 101, 1})) ==
        Error::MissingRange);
  CHECK(refusal(make(EntityKind::Humidifier, {{Attr::TargetHumidity}, {Attr::Mode, {"None"}}},
                     Range{30, 80, 1})) == Error::BadAttribute);
  CHECK(refusal(make(EntityKind::WaterHeater)) == Error::MissingOptions);
  CHECK(refusal(make(EntityKind::WaterHeater, {{Attr::Mode, {"heat"}}})) == Error::BadAttribute);
  CHECK(refusal(make(EntityKind::WaterHeater, {{Attr::Mode, {"on"}}, {Attr::TargetTemperature}})) ==
        Error::MissingRange);
  CHECK(refusal(make(EntityKind::Vacuum)) == Error::MissingOptions);
  CHECK(refusal(make(EntityKind::LawnMower, {{Attr::Task}})) == Error::MissingOptions);
  CHECK(refusal(make(EntityKind::Vacuum, {{Attr::Task, {"mop"}}})) == Error::BadAttribute);
  CHECK(refusal(make(EntityKind::LawnMower, {{Attr::Task, {"start", "locate"}}})) == Error::BadAttribute);
  CHECK(refusal(make(EntityKind::LawnMower, {{Attr::Task, {"start"}}, {Attr::FanMode, {"low"}}})) ==
        Error::BadAttribute);
  // Its command would be the one that starts the robot
  CHECK(refusal(make(EntityKind::Vacuum, {{Attr::Task, {"pause"}}, {Attr::FanMode, {"START"}}})) ==
        Error::BadAttribute);
  Entity misplaced = make(EntityKind::Light);
  misplaced.options = {"Rainbow"};
  CHECK(refusal(misplaced) == Error::BadAttribute);
}

TEST(states_become_one_json_object) {
  CHECK_EQ(state(light(), Attributes{{Attr::On, 1}, {Attr::Brightness, 128}, {Attr::Color, 0xFF8001},
                                     {Attr::Effect, 1}}),
           std::string(R"({"state":"ON","brightness":128,"color":[255,128,1],"effect":"Rainbow, slow"})"));
  CHECK_EQ(state(light(), Unknown()), std::string("{}"));
  CHECK_EQ(state(cover(), Attributes{{Attr::Position, 0}}), std::string(R"({"state":"closed","position":0})"));
  CHECK_EQ(state(cover(), Attributes{{Attr::Position, 40}, {Attr::Motion, Motion::Closing}, {Attr::Tilt, 5}}),
           std::string(R"({"state":"closing","position":40,"tilt":5})"));
  CHECK_EQ(state(make(EntityKind::Lock), Attributes{{Attr::Lock, LockState::Jammed}}),
           std::string(R"({"state":"JAMMED"})"));
  CHECK_EQ(state(fan(), Attributes{{Attr::On, 0}, {Attr::Direction, 1}, {Attr::Preset, kNoOption}}),
           std::string(R"({"state":"OFF","direction":"reverse"})"));
  CHECK_EQ(state(thermostat(), Attributes{{Attr::Mode, 1}, {Attr::Action, ClimateAction::Heating},
                                          {Attr::CurrentTemperature, 19.4f}, {Attr::TargetTemperature, 21}}),
           std::string(R"({"mode":"heat","action":"heating","current_temperature":19.4,"temperature":21})"));
}

TEST(a_state_of_a_siren_has_what_it_does_now) {
  CHECK_EQ(state(siren(), Attributes{{Attr::On, 1}, {Attr::Volume, 40}, {Attr::Tone, 0}}),
           std::string(R"({"state":"ON","volume":40,"tone":"Fire"})"));
}

TEST(a_state_of_a_humidifier_has_what_it_does_now) {
  CHECK_EQ(state(humidifier(), Attributes{{Attr::On, 1}, {Attr::TargetHumidity, 50}, {Attr::CurrentHumidity, 43.5f},
                                          {Attr::Mode, 0}, {Attr::Action, HumidifierAction::Drying}}),
           std::string(R"({"state":"ON","humidity":50,"current_humidity":43.5,"mode":"Quiet, slow","action":"drying"})"));
}

TEST(a_state_of_a_water_heater_has_what_it_does_now) {
  CHECK_EQ(state(boiler(), Attributes{{Attr::Mode, 1}, {Attr::CurrentTemperature, 48.5f}, {Attr::TargetTemperature, 55}}),
           std::string(R"({"mode":"eco","current_temperature":48.5,"temperature":55})"));
}

TEST(a_state_of_a_robot_has_what_it_does_now) {
  CHECK_EQ(state(vacuum(), Attributes{{Attr::Action, RobotState::Working}, {Attr::FanMode, 1}}),
           std::string(R"({"state":"cleaning","fan_speed":"Turbo, loud"})"));
  // Home Assistant would keep the last value of what is missing
  CHECK_EQ(state(vacuum(), Unknown()), std::string(R"({"state":null,"fan_speed":null})"));
  CHECK_EQ(state(mower(), Attributes{{Attr::Action, RobotState::Working}}), std::string(R"({"state":"mowing"})"));
  CHECK_EQ(state(mower(), Attributes{{Attr::Action, RobotState::Error}}), std::string(R"({"state":"error"})"));
  CHECK_EQ(state(mower(), Unknown()), std::string("{}"));
  CHECK_EQ(state(mower(), Attributes{{Attr::Task, 0}}), std::string("{}"));  // that is only a command
}

TEST(a_water_heater_goes_on_in_one_mode) {
  Attributes waiting{{Attr::TargetTemperature, 50}, {Attr::Mode, 1}};
  update_command(EntityKind::WaterHeater, waiting, {{Attr::On, 1}});
  CHECK(waiting == (Attributes{{Attr::TargetTemperature, 50}, {Attr::On, 1}}));
  update_command(EntityKind::WaterHeater, waiting, {{Attr::Mode, 2}});
  CHECK(waiting == (Attributes{{Attr::TargetTemperature, 50}, {Attr::Mode, 2}}));
  update_command(EntityKind::WaterHeater, waiting, {{Attr::On, 0}});
  CHECK(waiting == (Attributes{{Attr::On, 0}}));
}

TEST(values_must_fit_the_entity) {
  auto bad = [](const Entity& e, Value value) {
    return !check_item(with(e), ReportItem{1, std::move(value)});
  };
  CHECK(bad(light(), true));
  CHECK(bad(light(), Attributes{{Attr::On, 2}}));
  CHECK(bad(light(), Attributes{{Attr::Brightness, 256}}));
  CHECK(bad(light(), Attributes{{Attr::Brightness, 1.5f}}));
  CHECK(bad(light(), Attributes{{Attr::Brightness, NAN}}));
  CHECK(bad(light(), Attributes{{Attr::Color, 16777216.0f}}));
  CHECK(bad(light(), Attributes{{Attr::Effect, 2}}));
  CHECK(bad(light(), Attributes{{Attr::Speed, 1}}));
  CHECK(bad(light(), Attributes{{static_cast<Attr>(99), 1}}));
  CHECK(bad(make(EntityKind::Lock), Attributes{{Attr::Lock, 7}}));
  CHECK(bad(mower(), Attributes{{Attr::Action, 6}}));
  CHECK(bad(vacuum(), Attributes{{Attr::FanMode, 2}}));
  CHECK(bad(make(EntityKind::Switch), Attributes{{Attr::On, 1}}));
}

TEST(commands_become_attributes) {
  CHECK(gives(light(), "ON", {{Attr::On, 1}}));
  CHECK(gives(light(), "ON,brightness=128,color=ff8001", {{Attr::On, 1}, {Attr::Brightness, 128}, {Attr::Color, 0xFF8001}}));
  CHECK(gives(light(), "ON,color_temp=152,effect=Rainbow, slow",
              {{Attr::On, 1}, {Attr::ColorTemp, 153}, {Attr::Effect, 1}}));
  CHECK(gives(light(), "OFF,transition=2.5", {{Attr::On, 0}, {Attr::Transition, 2.5f}}));
  CHECK(gives(cover(), "OPEN", {{Attr::Position, 100}}));
  CHECK(gives(cover(), "STOP", {{Attr::Motion, 0}}));
  CHECK(gives(cover(), "tilt=30", {{Attr::Tilt, 30}}));
  CHECK(gives(fan(), "speed=3", {{Attr::On, 1}, {Attr::Speed, 3}}));
  CHECK(gives(fan(), "speed=0", {{Attr::On, 0}}));
  CHECK(gives(fan(), "preset=auto", {{Attr::On, 1}, {Attr::Preset, 0}}));
  CHECK(gives(fan(), "oscillating=OFF", {{Attr::Oscillating, 0}}));
  CHECK(gives(fan(), "direction=reverse", {{Attr::Direction, 1}}));
  CHECK(gives(thermostat(), "mode=heat", {{Attr::Mode, 1}}));
  CHECK(gives(thermostat(), "temperature=21.5", {{Attr::TargetTemperature, 21.5f}}));
  CHECK(gives(thermostat(), "preset=none", {{Attr::Preset, kNoOption}}));
  CHECK(gives(siren(), "ON,volume=40,duration=5,tone=Doorbell, short",
              {{Attr::On, 1}, {Attr::Volume, 40}, {Attr::Duration, 5}, {Attr::Tone, 1}}));
  CHECK(gives(make(EntityKind::Siren), "OFF", {{Attr::On, 0}}));
  CHECK(gives(humidifier(), "ON", {{Attr::On, 1}}));
  CHECK(gives(humidifier(), "humidity=45.4", {{Attr::TargetHumidity, 45}}));
  CHECK(gives(humidifier(), "mode=Quiet, slow", {{Attr::Mode, 0}}));
  CHECK(gives(make(EntityKind::Lock), "UNLOCK", {{Attr::Lock, LockState::Unlocked}}));
  CHECK(gives(make(EntityKind::Lock, {{Attr::Latch}}), "OPEN", {{Attr::Latch, 1}}));

  Entity flashing = light();
  flashing.hints = kHintFlash;
  CHECK(gives(flashing, "ON,color=ff0000,flash=2", {{Attr::On, 1}, {Attr::Color, 0xFF0000}, {Attr::Flash, 2}}));
  CHECK_ERROR(parse_command(flashing, "ON,flash=-1"), Error::BadValue);
  CHECK_ERROR(parse_command(light(), "ON,flash=2"), Error::BadValue);  // an older device can't

  for (const char* text : {"", ",", "=", "on", "ON,", "TOGGLE", "ON,speed=1", "brightness=", "brightness=-1",
                           "brightness=256", "brightness=x", "color=fff", "color=ff80zz", "effect=", "effect=Fire",
                           "transition=-1", "color=-f8001"}) {
    CHECK_ERROR(parse_command(light(), text), Error::BadValue);
  }
  for (const char* text : {"mode=cool", "temperature=4", "temperature=31", "temperature=nan",
                           "action=heating", "current_temperature=20", "ON"}) {
    CHECK_ERROR(parse_command(thermostat(), text), Error::BadValue);
  }
  for (const char* text : {"volume=101", "duration=-1", "duration=86401", "tone=Water"}) {
    CHECK_ERROR(parse_command(siren(), text), Error::BadValue);
  }
  CHECK_ERROR(parse_command(make(EntityKind::Siren), "ON,volume=5"), Error::BadValue);
  for (const char* text : {"humidity=101", "current_humidity=40", "mode=Fast", "action=drying"}) {
    CHECK_ERROR(parse_command(humidifier(), text), Error::BadValue);
  }
  CHECK_ERROR(parse_command(thermostat(), "humidity=50"), Error::BadValue);
  CHECK(gives(boiler(), "OFF", {{Attr::On, 0}}));
  CHECK(gives(boiler(), "mode=gas", {{Attr::Mode, 2}}));
  CHECK_ERROR(parse_command(boiler(), "mode=electric"), Error::BadValue);
  CHECK_ERROR(parse_command(boiler(), "temperature=70"), Error::BadValue);
  CHECK_ERROR(parse_command(make(EntityKind::WaterHeater, {{Attr::Mode, {"on"}}}), "ON"), Error::BadValue);
  CHECK(gives(vacuum(), "START", {{Attr::Task, 0}}));
  CHECK(gives(vacuum(), "CLEAN_SPOT", {{Attr::Task, 4}}));
  CHECK(gives(vacuum(), "Turbo, loud", {{Attr::FanMode, 1}}));
  CHECK(gives(mower(), "START", {{Attr::Task, 1}}));
  CHECK(gives(mower(), "DOCK", {{Attr::Task, 0}}));
  for (const char* text : {"", "start", "CLEAN-SPOT", "MOP", "Quiet", "state=cleaning", "START,quiet"}) {
    CHECK_ERROR(parse_command(vacuum(), text), Error::BadValue);
  }
  for (const char* text : {"PAUSE", "LOCATE", "state=mowing", ""}) {
    CHECK_ERROR(parse_command(mower(), text), Error::BadValue);
  }
  CHECK_ERROR(parse_command(fan(), "speed=5"), Error::BadValue);
  CHECK_ERROR(parse_command(cover(), "motion=opening"), Error::BadValue);
  CHECK_ERROR(parse_command(make(EntityKind::Lock), "OPEN"), Error::BadValue);
  CHECK_ERROR(parse_command(make(EntityKind::Lock, {{Attr::Lock}}), "state=JAMMED"), Error::BadValue);
  CHECK_ERROR(parse_command(make(EntityKind::Cover), "STOP"), Error::BadValue);
  CHECK_ERROR(parse_command(make(EntityKind::Cover), "position=50"), Error::BadValue);

  Result<Value> text = parse_command(make(EntityKind::Text), "a=b, c");
  REQUIRE_OK(text);
  CHECK(*text == Value(std::string("a=b, c")));
  CHECK_ERROR(parse_command(make(EntityKind::Text), std::string(64, 'x')), Error::BadString);
}

TEST(waiting_commands_add_up) {
  auto after = [](const Entity& e, std::vector<const char*> texts) {
    CommandQueue queue;
    for (const char* text : texts) queue.push(e.kind, ReportItem{1, *parse_command(e, text)}, {});
    queue.freeze(Seq{1, 1});
    CHECK_EQ(queue.batch()->commands.size(), size_t{1});
    return std::get<Attributes>(queue.batch()->commands[0].item.value);
  };
  CHECK(after(thermostat(), {"mode=heat", "temperature=21", "temperature=22"}) ==
        (Attributes{{Attr::Mode, 1}, {Attr::TargetTemperature, 22}}));
  CHECK(after(light(), {"ON,brightness=9,color=ff0000", "ON,color_temp=200"}) ==
        (Attributes{{Attr::On, 1}, {Attr::Brightness, 9}, {Attr::ColorTemp, 200}}));
  CHECK(after(light(), {"ON,brightness=9", "OFF"}) == (Attributes{{Attr::On, 0}}));
  // A light is as before after a flash, so it must not take something else with it
  Entity flashing = light();
  flashing.hints = kHintFlash;
  const Attributes flash{{Attr::On, 1}, {Attr::Brightness, 9}, {Attr::Flash, 2}};
  CHECK(after(flashing, {"ON,brightness=9,flash=2"}) == flash);
  CHECK(after(flashing, {"ON,flash=10", "ON,brightness=9,flash=2"}) == flash);
  CHECK(after(flashing, {"ON,color=ff0000,flash=2", "ON,brightness=9"}) ==
        (Attributes{{Attr::On, 1}, {Attr::Brightness, 9}}));
  CHECK(after(flashing, {"ON,brightness=9", "ON,flash=2"}) ==
        (Attributes{{Attr::On, 1}, {Attr::Brightness, 9}}));
  CHECK(after(flashing, {"ON,flash=2", "OFF"}) == (Attributes{{Attr::On, 0}}));
  CHECK(after(fan(), {"ON", "speed=2", "preset=auto"}) == (Attributes{{Attr::On, 1}, {Attr::Preset, 0}}));
  CHECK(after(cover(), {"position=30", "tilt=10"}) == (Attributes{{Attr::Position, 30}, {Attr::Tilt, 10}}));
  CHECK(after(cover(), {"OPEN", "STOP"}) == (Attributes{{Attr::Motion, 0}}));
  CHECK(after(cover(), {"STOP", "CLOSE"}) == (Attributes{{Attr::Position, 0}}));
  CHECK(after(vacuum(), {"START", "quiet", "DOCK"}) == (Attributes{{Attr::Task, 3}, {Attr::FanMode, 0}}));
  CHECK(after(make(EntityKind::Lock, {{Attr::Latch}}), {"OPEN", "LOCK"}) ==
        (Attributes{{Attr::Lock, LockState::Locked}}));
}

TEST(a_state_keeps_what_did_not_change) {
  Attributes state{{Attr::Position, 40}, {Attr::Motion, Motion::Closing}};
  update_state(state, Attributes{{Attr::Motion, Motion::Stopped}});
  CHECK(state == (Attributes{{Attr::Position, 40}, {Attr::Motion, 0}}));
  update_state(state, Attributes{{Attr::Position, NAN}});
  CHECK(state == (Attributes{{Attr::Motion, 0}}));
}

// The bridge has to build the message at every connect, as in test_discovery.cpp.
TEST(attributes_count_as_entities) {
  Entity large = make(EntityKind::Climate,
                      {{Attr::Mode, {"off", "heat", "cool", "heat_cool"}}, {Attr::Action},
                       {Attr::CurrentTemperature}, {Attr::CurrentHumidity}, {Attr::TargetTemperature},
                       {Attr::TargetLow}, {Attr::TargetHigh}, {Attr::FanMode, {"low"}},
                       {Attr::SwingMode, {"both"}}, {Attr::Preset, {"eco"}}},
                      Range{5, 30, 0.5f});
  Description d;
  auto add = [&](Entity e) {
    e.id = static_cast<uint8_t>(d.entities.size() + 1);
    e.key = "entity_with_a_long_key_" + std::to_string(e.id);
    d.entities.push_back(std::move(e));
  };
  auto storable = [&] { return check_storable(*encode(d), d); };
  for (int i = 0; i < 5; ++i) add(large);
  for (int i = 0; i < 9; ++i) add(make(EntityKind::Lock));
  REQUIRE_OK(storable());
  CHECK(discovery_payload(kDevice, kBridge, d).size() < 24000);
  add(make(EntityKind::Lock));
  CHECK_ERROR(storable(), Error::TooLarge);
}
