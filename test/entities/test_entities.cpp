// Runs the lights, covers, thermostats and so on of ESPHome's own code on this computer, with the component and the
// library's real bridge. A command goes in as Home Assistant sends it, and the state comes out as Home Assistant gets it.

#include "esphome/components/host/preferences.h"
#include "esphome/components/light/light_effect.h"
#include "esphome/components/light/light_output.h"
#include "esphome/core/application.h"
#include "binary_sensor/home_assistant_binary_sensor.h"
#include "button/home_assistant_button.h"
#include "espnow2mqtt_device.h"
#include "number/home_assistant_number.h"
#include "select/home_assistant_select.h"
#include "sensor/home_assistant_sensor.h"
#include "switch/home_assistant_switch.h"
#include "text/home_assistant_text.h"
#include "text_sensor/home_assistant_text_sensor.h"

#include "../device_component/world.h"

using namespace esphome;
using espnow2mqtt_device::ActionTrigger;
using espnow2mqtt_device::Espnow2MqttDevice;
using espnow2mqtt_device::Humidifier;
using espnow2mqtt_device::Siren;
using light::ColorMode;

namespace {

/// The entity that setup() gives its name, because only the setup() of a real build can do that
EntityBase *unnamed;
/// Its settings besides the name, as ESPHome packs them
uint32_t settings = 0;
/// Its sub-device, if it has one
Device *room = nullptr;

template<typename E> struct Named : E {
  template<typename... Ts> explicit Named(Ts &&...args) : E(std::forward<Ts>(args)...) {
    unnamed = this;
    ::setup();
  }
};

struct Light : light::LightOutput {
  light::LightTraits traits;
  Named<light::LightState> state{this};
  light::LightColorValues shown;

  explicit Light(std::initializer_list<ColorMode> modes) {
    this->traits.set_supported_color_modes(modes);
    this->traits.set_min_mireds(153.8f);
    this->traits.set_max_mireds(500);
    this->state.set_default_transition_length(0);
    this->state.setup();
  }
  light::LightTraits get_traits() override { return this->traits; }
  void write_state(light::LightState *state) override { this->shown = state->current_values; }
};

struct Effect : light::LightEffect {
  using LightEffect::LightEffect;
  void apply() override {}
};

struct Cover : Named<cover::Cover> {
  cover::CoverTraits traits;
  bool stopped = false;
  cover::CoverTraits get_traits() override { return this->traits; }
  void control(const cover::CoverCall &call) override {
    this->stopped = call.get_stop();
    this->position = call.get_position().value_or(this->position);
    this->tilt = call.get_tilt().value_or(this->tilt);
    this->publish_state();
  }
};

struct Valve : Named<valve::Valve> {
  valve::ValveTraits traits;
  bool stopped = false;
  valve::ValveTraits get_traits() override { return this->traits; }
  void control(const valve::ValveCall &call) override {
    this->stopped = call.get_stop();
    this->position = call.get_position().value_or(this->position);
    this->publish_state();
  }
};

struct Lock : Named<lock::Lock> {
  int opened = 0;
  void control(const lock::LockCall &call) override { this->publish_state(*call.get_state()); }
  void open_latch() override { this->opened++; }
};

struct Fan : Named<fan::Fan> {
  fan::FanTraits traits{true, true, true, 3};
  fan::FanTraits get_traits() override {
    fan::FanTraits traits = this->traits;
    this->wire_preset_modes_(traits);
    return traits;
  }
  void control(const fan::FanCall &call) override {
    this->state = call.get_state().value_or(this->state);
    this->speed = call.get_speed().value_or(this->speed);
    this->oscillating = call.get_oscillating().value_or(this->oscillating);
    this->direction = call.get_direction().value_or(this->direction);
    this->apply_preset_mode_(call);
    this->publish_state();
  }
};

struct Thermostat : Named<climate::Climate> {
  climate::ClimateTraits what;
  climate::ClimateTraits traits() override { return this->what; }
  void control(const climate::ClimateCall &call) override {
    this->mode = call.get_mode().value_or(this->mode);
    this->target_temperature = call.get_target_temperature().value_or(this->target_temperature);
    this->target_temperature_low = call.get_target_temperature_low().value_or(this->target_temperature_low);
    this->target_temperature_high = call.get_target_temperature_high().value_or(this->target_temperature_high);
    this->target_humidity = call.get_target_humidity().value_or(this->target_humidity);
    this->swing_mode = call.get_swing_mode().value_or(this->swing_mode);
    if (call.get_fan_mode().has_value())
      this->set_fan_mode_(*call.get_fan_mode());
    if (call.has_custom_fan_mode())
      this->set_custom_fan_mode_(call.get_custom_fan_mode());
    if (call.get_preset().has_value())
      this->set_preset_(*call.get_preset());
    if (call.has_custom_preset())
      this->set_custom_preset_(call.get_custom_preset());
    this->publish_state();
  }
};

struct Heater : Named<water_heater::WaterHeater> {
  water_heater::WaterHeaterTraits what;
  water_heater::WaterHeaterTraits traits() override { return this->what; }
  water_heater::WaterHeaterCallInternal make_call() override { return water_heater::WaterHeaterCallInternal(this); }
  void control(const water_heater::WaterHeaterCall &call) override {
    if (call.get_mode().has_value())
      this->set_mode_(*call.get_mode());
    if (!std::isnan(call.get_target_temperature()))
      this->set_target_temperature_(call.get_target_temperature());
    this->set_state_(call.get_on().value_or(this->is_on()) ? uint32_t{water_heater::WATER_HEATER_STATE_ON} : 0);
    this->publish_state();
  }
};

struct Switch : Named<switch_::Switch> {
  bool assumed = false;
  bool assumed_state() override { return this->assumed; }
  void write_state(bool state) override { this->publish_state(state); }
};
struct Text : Named<text::Text> {
  void control(const std::string &value) override { this->publish_state(value); }
};
struct Number : Named<number::Number> {
  void control(float value) override { this->publish_state(value); }
};
struct Select : Named<select::Select> {
  void control(size_t index) override { this->publish_state(index); }
};
struct Radio : Named<radio_frequency::RadioFrequency> {
  uint32_t frequency = 0;
  uint32_t times = 0;
  std::vector<int32_t> sent;
  explicit Radio(uint32_t min_hz = 0, uint32_t max_hz = 0, bool hears = false) {
    this->get_traits().set_frequency_min_hz(min_hz);
    this->get_traits().set_frequency_max_hz(max_hz);
    this->set_supports_transmitter(!hears);
    this->set_supports_receiver(hears);
  }
  bool control(const radio_frequency::RadioFrequencyCall &call) override {
    this->frequency = call.get_frequency().value_or(0);
    this->times = call.get_repeat_count();
    this->sent = call.get_raw_timings();
    return true;
  }
};
struct BinarySensor : Named<binary_sensor::BinarySensor> {
  // ESPHome sets it for every one whose YAML doesn't ask for something else
  BinarySensor() { this->set_trigger_on_initial_state(false); }
};

/// A device that is always on, with one entity. Its key is "it"
struct Board {
  World here;
  Espnow2MqttDevice device;
  std::function<void()> loop = [] {};

  template<typename E> explicit Board(E *entity, bool flash_lights = false) : Board() {
    this->device.set_flash_lights(flash_lights);
    this->device.add("it", entity);
    if constexpr (requires { entity->light::LightState::loop(); })
      this->loop = [entity] { entity->loop(); };
    this->pair();
  }
  ~Board() { world = nullptr; }

 protected:
  Board() {
    world = &this->here;
    host::setup_preferences();
    new (&App) Application();  // as the code that ESPHome generates
  }
  void pair() {
    world->mqtt("espnow2mqtt/bridge/set/permit_join", "ON");
    this->device.setup();
    this->run(4000);
  }

 public:

  void run(uint32_t ms) {
    for (; ms > 0; --ms) {
      world->keep(world->bridge->tick(world->now));
      this->device.loop();
      this->loop();
      App.scheduler.call(millis());
      ++world->now;
    }
  }
  std::string state() {
    this->run(3000);
    return world->state("it");
  }
  /// Sends a command, and returns the state after it
  std::string set(const std::string &command) {
    world->mqtt(PREFIX + "set/it", command);
    return this->state();
  }
  bool describes(const std::string &json) const {
    const Strings all = world->on("homeassistant/device/espnow2mqtt_246f28a1b2c3/config");
    return !all.empty() && all.back().find(json) != std::string::npos;
  }
};

/// A device that is always on, with nothing to show, which follows states of Home Assistant
struct Follower : Board {
  using Watched = std::pair<const char *, espnow2mqtt_device::StateListener *>;
  explicit Follower(std::initializer_list<Watched> watched) {
    for (const auto &[path, listener] : watched)
      this->device.add_watch(path, listener);
    this->pair();
  }
  /// What Home Assistant shares with mqtt_statestream
  void share(const std::string &topic, const std::string &state) {
    world->mqtt("statestream/" + topic, state);
    this->run(2000);
  }
  /// The actions that the device has asked Home Assistant for
  Strings calls() {
    this->run(2000);
    return world->on(PREFIX + "call");
  }
};

/// An entity that controls something in Home Assistant, on a device that is paired
template<typename E> struct Control {
  E entity;
  Follower panel;
  explicit Control(const char *entity_id, const char *action = nullptr) : panel{{entity_id, &this->entity}} {
    this->entity.set_parent(&this->panel.device);
    this->entity.set_entity_id(entity_id);
    if constexpr (requires { this->entity.set_action(action); })
      this->entity.set_action(action);
  }
  /// The last action that the device has asked Home Assistant for
  std::string asked() {
    const Strings calls = this->panel.calls();
    return calls.empty() ? "(none)" : calls.back();
  }
  void share(const std::string &topic, const std::string &state) { this->panel.share(topic, state); }
};

}  // namespace

void setup() {
  if (room != nullptr)
    unnamed->set_device_(room);
  unnamed->configure_entity_("It", fnv1_hash("It"), settings);
}

uint32_t esphome::millis() { return static_cast<uint32_t>(world ? world->now : 0); }
uint64_t esphome::millis_64() { return world ? world->now : 0; }
uint32_t esphome::micros() { return millis() * 1000; }
void esphome::delay(uint32_t) {}
void esphome::delayMicroseconds(uint32_t) {}
void esphome::arch_restart() { abort(); }
uint32_t esphome::arch_get_cpu_cycle_count() { return micros(); }

using std::string;

TEST(a_light_with_colors) {
  Light light({ColorMode::RGB});
  Board device(&light.state);
  CHECK_EQ(device.state(), string(R"({"state":"OFF","brightness":255,"color":[255,255,255]})"));
  CHECK_EQ(device.set("ON,brightness=128,color=ff8000"),
           string(R"({"state":"ON","brightness":128,"color":[255,128,0]})"));
  CHECK_EQ(std::lround(light.shown.get_green() * 255), 128L);
  CHECK_EQ(device.set("ON,brightness=3"), string(R"({"state":"ON","brightness":3,"color":[255,128,0]})"));
  CHECK_EQ(device.set("OFF"), string(R"({"state":"OFF","brightness":3,"color":[255,128,0]})"));
  CHECK_EQ(device.set("ON"), string(R"({"state":"ON","brightness":3,"color":[255,128,0]})"));
}

TEST(a_light_with_whites) {
  Light light({ColorMode::COLD_WARM_WHITE});
  Board device(&light.state);
  // Only whole mireds, and none that the light can't do
  CHECK(device.describes(R"("min_mireds":154,"max_mireds":500)"));
  CHECK_EQ(device.set("ON,color_temp=300"), string(R"({"state":"ON","brightness":255,"color_temp":300})"));
  CHECK_EQ(light.shown.get_color_temperature(), 300.0f);
  CHECK_EQ(device.set("ON,color_temp=154"), string(R"({"state":"ON","brightness":255,"color_temp":154})"));
}

TEST(a_light_with_colors_and_whites) {
  for (const ColorMode mode : {ColorMode::RGB_COLD_WARM_WHITE, ColorMode::RGB_COLOR_TEMPERATURE}) {
    Light light({mode});
    Board device(&light.state);
    CHECK_EQ(device.set("ON,color=0000ff"), string(R"({"state":"ON","brightness":255,"color":[0,0,255]})"));
    CHECK_EQ(device.set("ON,color_temp=250"), string(R"({"state":"ON","brightness":255,"color_temp":250})"));
    CHECK_EQ(light.shown.get_color_brightness(), 0.0f);
    CHECK_EQ(device.set("ON,color=ff0000"), string(R"({"state":"ON","brightness":255,"color":[255,0,0]})"));
    CHECK_EQ(light.shown.get_red() * light.shown.get_color_brightness(), 1.0f);
  }
  Light light({ColorMode::RGB, ColorMode::COLD_WARM_WHITE});
  Board device(&light.state);
  CHECK_EQ(device.set("ON,color_temp=250"), string(R"({"state":"ON","brightness":255,"color_temp":250})"));
  CHECK_EQ(device.set("ON,color=00ff00"), string(R"({"state":"ON","brightness":255,"color":[0,255,0]})"));
}

TEST(a_light_with_colors_and_one_white) {
  Light light({ColorMode::RGB_WHITE});
  Board device(&light.state);
  for (const char *color : {"ffffff", "ff0000", "ff8040", "ffc8c8", "10ff90"}) {
    const uint32_t rgb = strtoul(color, nullptr, 16);
    const string list = std::to_string(rgb >> 16) + "," + std::to_string(rgb >> 8 & 255) + "," + std::to_string(rgb & 255);
    CHECK_EQ(device.set(string("ON,color=") + color), R"({"state":"ON","brightness":255,"color":[)" + list + "]}");
  }
  device.set("ON,color=ffffff");
  CHECK_EQ(light.shown.get_white(), 1.0f);  // not mixed from three colors
  CHECK_EQ(light.shown.get_color_brightness(), 0.0f);
}

TEST(a_light_with_a_white_of_its_own) {
  Light light({ColorMode::RGB, ColorMode::WHITE});
  Board device(&light.state);
  CHECK_EQ(device.set("ON,color=ffffff"), string(R"({"state":"ON","brightness":255,"color":[255,255,255]})"));
  CHECK(light.shown.get_color_mode() == ColorMode::WHITE);
  CHECK_EQ(device.set("ON,color=0000ff"), string(R"({"state":"ON","brightness":255,"color":[0,0,255]})"));
  CHECK(light.shown.get_color_mode() == ColorMode::RGB);
  device.set("ON,color=000000");  // black is no color, so nothing changes
  CHECK_EQ(light.shown.get_blue(), 1.0f);
}

TEST(a_light_with_effects) {
  Light light({ColorMode::BRIGHTNESS});
  Effect rainbow("Rainbow"), fire("Fire");
  light::LightEffect *const effects[] = {&rainbow, &fire};
  light.state.add_effects(effects, 2);
  Board device(&light.state);
  CHECK(device.describes(R"("effect_list":["None","Rainbow","Fire"])"));
  CHECK_EQ(device.set("ON,effect=Fire"), string(R"({"state":"ON","brightness":255,"effect":"Fire"})"));
  CHECK_EQ(device.set("ON,effect=None"), string(R"({"state":"ON","brightness":255,"effect":"None"})"));
  device.set("ON,effect=Rainbow");
  CHECK_EQ(device.set("OFF"), string(R"({"state":"OFF","brightness":255,"effect":"None"})"));
}

TEST(a_light_that_changes_slowly) {
  Light light({ColorMode::BRIGHTNESS});
  Board device(&light.state);
  world->mqtt(PREFIX + "set/it", "ON,transition=2");
  device.run(600);
  CHECK_EQ(world->state("it"), string(R"({"state":"ON","brightness":255})"));  // where it goes, as in ESPHome's own API
}

TEST(a_light_that_flashes) {
  Light light({ColorMode::RGB});
  {
    Board device(&light.state);
    CHECK(!device.describes("flash"));
  }
  Light lamp({ColorMode::RGB});
  Board device(&lamp.state, true);
  CHECK(device.describes("flash={{ 10 if flash == 'long' else 2 }}"));
  const string before = device.set("ON,brightness=128,color=0000ff");
  world->mqtt(PREFIX + "set/it", "ON,brightness=255,color=ff0000,flash=2");
  device.run(1000);
  CHECK_EQ(lamp.shown.get_red(), 1.0f);
  CHECK_EQ(lamp.shown.get_blue(), 0.0f);
  device.run(2000);
  CHECK_EQ(lamp.shown.get_red(), 0.0f);
  CHECK_EQ(lamp.shown.get_blue(), 1.0f);
  CHECK_EQ(device.state(), before);
  // Off again too, if it was off
  device.set("OFF");
  world->mqtt(PREFIX + "set/it", "ON,flash=2");
  device.run(1000);
  CHECK(lamp.shown.is_on());
  CHECK(device.state().find(R"("state":"OFF")") != string::npos);
  CHECK(!lamp.shown.is_on());
}

TEST(a_light_that_is_only_on_or_off) {
  Light light({ColorMode::ON_OFF});
  Board device(&light.state);
  CHECK(!device.describes("brightness"));
  CHECK_EQ(device.set("ON"), string(R"({"state":"ON"})"));
  CHECK_EQ(device.set("OFF"), string(R"({"state":"OFF"})"));
}

TEST(a_cover_with_everything) {
  Cover cover;
  cover.traits.set_supports_position(true);
  cover.traits.set_supports_tilt(true);
  cover.traits.set_supports_stop(true);
  cover.position = 0.253f;
  Board device(&cover);
  CHECK_EQ(device.state(), string(R"({"state":"open","position":25,"tilt":100})"));
  CHECK_EQ(device.set("position=40"), string(R"({"state":"open","position":40,"tilt":100})"));
  CHECK_EQ(device.set("tilt=0"), string(R"({"state":"open","position":40,"tilt":0})"));
  CHECK_EQ(device.set("CLOSE"), string(R"({"state":"closed","position":0,"tilt":0})"));
  device.set("STOP");
  CHECK(cover.stopped);
  cover.current_operation = cover::COVER_OPERATION_OPENING;
  cover.publish_state();
  CHECK_EQ(device.state(), string(R"({"state":"opening","position":0,"tilt":0})"));
  cover.current_operation = cover::COVER_OPERATION_CLOSING;
  cover.publish_state();
  CHECK_EQ(device.state(), string(R"({"state":"closing","position":0,"tilt":0})"));
}

TEST(a_cover_that_does_not_know_where_it_is) {
  Cover cover;
  cover.traits.set_is_assumed_state(true);
  Board device(&cover);
  CHECK_EQ(device.set("OPEN"), string("{}"));
  CHECK_EQ(cover.position, 1.0f);
  CHECK_EQ(device.set("CLOSE"), string("{}"));
  CHECK_EQ(cover.position, 0.0f);
}

TEST(a_valve) {
  Valve valve;
  valve.traits.set_supports_position(true);
  valve.traits.set_supports_stop(true);
  Board device(&valve);
  CHECK_EQ(device.set("position=70"), string(R"({"state":"open","position":70})"));
  CHECK_EQ(device.set("CLOSE"), string(R"({"state":"closed","position":0})"));
  device.set("STOP");
  CHECK(valve.stopped);
  valve.current_operation = valve::VALVE_OPERATION_OPENING;
  valve.publish_state();
  CHECK_EQ(device.state(), string(R"({"state":"opening","position":0})"));
  valve.current_operation = valve::VALVE_OPERATION_CLOSING;
  valve.publish_state();
  CHECK_EQ(device.state(), string(R"({"state":"closing","position":0})"));
}

TEST(a_lock_with_a_latch) {
  Lock lock;
  lock.traits.set_supports_open(true);
  Board device(&lock);
  CHECK_EQ(device.set("LOCK"), string(R"({"state":"LOCKED"})"));
  CHECK_EQ(device.set("UNLOCK"), string(R"({"state":"UNLOCKED"})"));
  device.set("OPEN");
  CHECK_EQ(lock.opened, 1);
  const std::pair<lock::LockState, const char *> states[] = {
      {lock::LOCK_STATE_JAMMED, "JAMMED"},       {lock::LOCK_STATE_LOCKING, "LOCKING"},
      {lock::LOCK_STATE_UNLOCKING, "UNLOCKING"}, {lock::LOCK_STATE_OPENING, "OPENING"},
      {lock::LOCK_STATE_OPEN, "OPEN"},
  };
  for (const auto &[state, name] : states) {
    lock.publish_state(state);
    CHECK_EQ(device.state(), string(R"({"state":")") + name + "\"}");
  }
}

TEST(a_fan_with_everything) {
  Fan fan;
  fan.set_supported_preset_modes({"None", "Night", "Turbo"});  // Home Assistant refuses the first name
  Board device(&fan);
  CHECK(device.describes(R"("preset_modes":["Night","Turbo"])"));
  CHECK_EQ(device.set("speed=2"), string(R"({"state":"ON","speed":2,"oscillating":"OFF","direction":"forward"})"));
  CHECK_EQ(device.set("preset=Turbo"),
           string(R"({"state":"ON","oscillating":"OFF","direction":"forward","preset":"Turbo","speed":2})"));
  CHECK_EQ(device.set("speed=3"), string(R"({"state":"ON","oscillating":"OFF","direction":"forward","speed":3})"));
  CHECK_EQ(device.set("oscillating=ON"), string(R"({"state":"ON","oscillating":"ON","direction":"forward","speed":3})"));
  CHECK_EQ(device.set("direction=reverse"),
           string(R"({"state":"ON","oscillating":"ON","direction":"reverse","speed":3})"));
  CHECK_EQ(device.set("OFF"), string(R"({"state":"OFF","oscillating":"ON","direction":"reverse","speed":3})"));
}

TEST(a_fan_with_one_speed) {
  Fan fan;
  fan.traits = fan::FanTraits(false, true, false, 1);
  Board device(&fan);
  CHECK(!device.describes("speed"));
  CHECK_EQ(device.set("ON"), string(R"({"state":"ON"})"));
}

TEST(a_thermostat_with_one_target) {
  Thermostat thermostat;
  climate::ClimateTraits &what = thermostat.what;
  what.set_supported_modes({climate::CLIMATE_MODE_OFF, climate::CLIMATE_MODE_HEAT, climate::CLIMATE_MODE_FAN_ONLY});
  what.add_feature_flags(climate::CLIMATE_SUPPORTS_ACTION | climate::CLIMATE_SUPPORTS_CURRENT_TEMPERATURE |
                         climate::CLIMATE_SUPPORTS_TARGET_HUMIDITY);
  what.set_supported_fan_modes({climate::CLIMATE_FAN_AUTO, climate::CLIMATE_FAN_HIGH});
  what.set_supported_swing_modes({climate::CLIMATE_SWING_OFF, climate::CLIMATE_SWING_VERTICAL});
  what.set_supported_presets({climate::CLIMATE_PRESET_NONE, climate::CLIMATE_PRESET_ECO});
  thermostat.set_supported_custom_fan_modes({"Whisper"});
  thermostat.set_supported_custom_presets({"Guests"});
  thermostat.current_temperature = 19.4499f;
  thermostat.target_temperature = 20;
  thermostat.target_humidity = 50;
  Board device(&thermostat);
  CHECK(device.describes(R"("modes":["off","heat","fan_only"])"));
  CHECK(device.describes(R"("fan_modes":["auto","high","Whisper"])"));
  CHECK(device.describes(R"("preset_modes":["eco","Guests"])"));
  const string start = R"("action":"off","current_temperature":19.4,"humidity":50,"temperature":)";
  CHECK_EQ(device.state(), R"({"mode":"off",)" + start + R"(20,"swing_mode":"off"})");
  CHECK_EQ(device.set("mode=heat"), R"({"mode":"heat",)" + start + R"(20,"swing_mode":"off"})");
  CHECK_EQ(device.set("temperature=21.5"), R"({"mode":"heat",)" + start + R"(21.5,"swing_mode":"off"})");
  CHECK_EQ(device.set("fan_mode=high"), R"({"mode":"heat",)" + start + R"(21.5,"fan_mode":"high","swing_mode":"off"})");
  CHECK_EQ(device.set("fan_mode=Whisper"),
           R"({"mode":"heat",)" + start + R"(21.5,"fan_mode":"Whisper","swing_mode":"off"})");
  CHECK_EQ(device.set("swing_mode=vertical"),
           R"({"mode":"heat",)" + start + R"(21.5,"fan_mode":"Whisper","swing_mode":"vertical"})");
  CHECK_EQ(device.set("preset=eco"),
           R"({"mode":"heat",)" + start + R"(21.5,"fan_mode":"Whisper","swing_mode":"vertical","preset":"eco"})");
  CHECK_EQ(device.set("preset=Guests"),
           R"({"mode":"heat",)" + start + R"(21.5,"fan_mode":"Whisper","swing_mode":"vertical","preset":"Guests"})");
  CHECK_EQ(device.set("preset=none"),
           R"({"mode":"heat",)" + start + R"(21.5,"fan_mode":"Whisper","swing_mode":"vertical"})");
  CHECK(thermostat.preset == climate::CLIMATE_PRESET_NONE);
}

TEST(a_thermostat_with_two_targets) {
  Thermostat thermostat;
  thermostat.what.set_supported_modes({climate::CLIMATE_MODE_OFF, climate::CLIMATE_MODE_HEAT_COOL});
  thermostat.what.add_feature_flags(climate::CLIMATE_SUPPORTS_TWO_POINT_TARGET_TEMPERATURE);
  thermostat.target_temperature_low = 18;
  thermostat.target_temperature_high = 24;
  Board device(&thermostat);
  CHECK_EQ(device.set("mode=heat_cool"), string(R"({"mode":"heat_cool","temperature_low":18,"temperature_high":24})"));
  CHECK_EQ(device.set("temperature_low=19.5,temperature_high=25"),
           string(R"({"mode":"heat_cool","temperature_low":19.5,"temperature_high":25})"));
}

TEST(what_a_thermostat_is_doing) {
  Thermostat thermostat;
  thermostat.what.set_supported_modes({climate::CLIMATE_MODE_OFF, climate::CLIMATE_MODE_AUTO});
  thermostat.what.add_feature_flags(climate::CLIMATE_SUPPORTS_ACTION | climate::CLIMATE_SUPPORTS_CURRENT_HUMIDITY |
                                    climate::CLIMATE_SUPPORTS_TARGET_HUMIDITY);
  thermostat.what.set_visual_min_humidity(40);
  thermostat.what.set_visual_max_humidity(60);
  thermostat.what.set_temperature_unit(TemperatureUnit::FAHRENHEIT);
  thermostat.mode = climate::CLIMATE_MODE_AUTO;
  thermostat.target_temperature = 70;
  thermostat.current_humidity = 47.6f;
  Board device(&thermostat);
  CHECK(device.describes(R"("temperature_unit":"F")"));
  device.set("humidity=99");  // Home Assistant offers more than this one can do
  CHECK_EQ(thermostat.target_humidity, 60.0f);
  const std::pair<climate::ClimateAction, const char *> actions[] = {
      {climate::CLIMATE_ACTION_COOLING, "cooling"}, {climate::CLIMATE_ACTION_HEATING, "heating"},
      {climate::CLIMATE_ACTION_IDLE, "idle"},       {climate::CLIMATE_ACTION_DRYING, "drying"},
      {climate::CLIMATE_ACTION_FAN, "fan"},         {climate::CLIMATE_ACTION_DEFROSTING, "defrosting"},
      {climate::CLIMATE_ACTION_OFF, "off"},
  };
  for (const auto &[action, name] : actions) {
    thermostat.action = action;
    thermostat.publish_state();
    CHECK_EQ(device.state(), string(R"({"mode":"auto","action":")") + name +
                                 R"(","current_humidity":48,"humidity":60,"temperature":70})");
  }
}

TEST(a_water_heater_with_modes) {
  Heater heater;
  heater.what.add_feature_flags(water_heater::WATER_HEATER_SUPPORTS_ON_OFF |
                                water_heater::WATER_HEATER_SUPPORTS_CURRENT_TEMPERATURE |
                                water_heater::WATER_HEATER_SUPPORTS_TARGET_TEMPERATURE);
  heater.what.set_supported_modes({water_heater::WATER_HEATER_MODE_ECO, water_heater::WATER_HEATER_MODE_GAS});
  heater.what.set_min_temperature(35);
  heater.what.set_max_temperature(65);
  heater.set_current_temperature(48.51f);
  Board device(&heater);
  CHECK(device.describes(R"("modes":["off","eco","gas"])"));
  CHECK_EQ(device.set("temperature=50"), string(R"({"temperature":50,"mode":"off","current_temperature":48.5})"));
  CHECK_EQ(device.set("mode=gas"), string(R"({"temperature":50,"mode":"gas","current_temperature":48.5})"));
  CHECK_EQ(device.set("OFF"), string(R"({"temperature":50,"mode":"off","current_temperature":48.5})"));
  CHECK_EQ(device.set("ON"), string(R"({"temperature":50,"mode":"gas","current_temperature":48.5})"));
  heater.set_current_temperature(51);  // it tells nobody
  heater.publish_state();
  CHECK_EQ(device.state(), string(R"({"temperature":50,"mode":"gas","current_temperature":51})"));
}

TEST(a_water_heater_without_modes) {
  Heater heater;
  heater.what.add_feature_flags(water_heater::WATER_HEATER_SUPPORTS_ON_OFF);
  Board device(&heater);
  CHECK(device.describes(R"("modes":["off","on"])"));
  CHECK_EQ(device.set("mode=on"), string(R"({"mode":"on"})"));
  CHECK_EQ(device.set("OFF"), string(R"({"mode":"off"})"));
}

TEST(a_humidifier_from_other_entities) {
  Switch on;
  Number target;
  target.traits.set_min_value(30);
  target.traits.set_max_value(80);
  target.traits.set_step(1);
  Select mode;
  mode.traits.set_options({"None", "Quiet", "Fast"});
  Named<sensor::Sensor> humidity;
  BinarySensor running;
  Humidifier humidifier("It", "", true, &on, &target);
  humidifier.set_humidity(&humidity);
  humidifier.set_mode(&mode);
  humidifier.set_running(&running);
  target.publish_state(55);
  humidity.publish_state(61.7f);
  Board device(&humidifier);
  CHECK(device.describes(R"("modes":["Quiet","Fast"])"));
  CHECK_EQ(device.state(), string(R"({"state":"OFF","humidity":55,"current_humidity":62,"action":"off"})"));
  CHECK_EQ(device.set("ON"), string(R"({"state":"ON","humidity":55,"current_humidity":62,"action":"idle"})"));
  running.publish_state(true);
  CHECK_EQ(device.state(), string(R"({"state":"ON","humidity":55,"current_humidity":62,"action":"drying"})"));
  CHECK_EQ(device.set("mode=Fast"),
           string(R"({"state":"ON","humidity":55,"current_humidity":62,"mode":"Fast","action":"drying"})"));
  CHECK_EQ(device.set("humidity=45"),
           string(R"({"state":"ON","humidity":45,"current_humidity":62,"mode":"Fast","action":"drying"})"));
}

TEST(a_select_with_a_long_option) {
  Select mode;
  std::string option = "x";
  for (int i = 0; i < 40; ++i)
    option += "\u0416";
  mode.traits.set_options({"Off", option.c_str()});
  Board device(&mode);
  // Without half a letter at the end
  const std::string cut = option.substr(0, 63);
  CHECK(device.describes(R"("options":["Off",")" + cut + R"("])"));
  CHECK_EQ(device.set(cut), cut);
  CHECK_EQ(mode.active_index().value_or(0), size_t{1});
}

TEST(an_entity_of_a_sub_device) {
  Device kitchen;
  kitchen.set_name("Kitchen");
  room = &kitchen;
  Switch lamp;
  room = nullptr;
  Board device(&lamp);
  CHECK(device.describes(R"("name":"Kitchen It")"));
}

TEST(a_siren) {
  struct On : Trigger<std::string, float> {
  } on;
  struct Off : Trigger<> {
  } off;
  std::vector<string> played;
  struct Note : Action<std::string, float> {
    std::vector<string> *played;
    void play(const std::string &tone, const float &volume) override {
      this->played->push_back(tone + " " + std::to_string(std::lround(volume * 100)));
    }
  } note;
  struct Silence : Action<> {
    std::vector<string> *played;
    void play() override { this->played->push_back("off"); }
  } silence;
  note.played = silence.played = &played;
  Automation<std::string, float> when_on(&on);
  when_on.add_action(&note);
  Automation<> when_off(&off);
  when_off.add_action(&silence);

  Siren siren("It", "");
  siren.add_tone("Fire");
  siren.add_tone("Doorbell");
  siren.set_has_volume(true);
  siren.set_triggers(&on, &off);
  Board device(&siren);
  CHECK(device.describes(R"("available_tones":["Fire","Doorbell"])"));
  CHECK_EQ(device.set("ON"), string(R"({"state":"ON","tone":"Fire","volume":100})"));
  CHECK_EQ(device.set("OFF"), string(R"({"state":"OFF","tone":"Fire","volume":100})"));
  // For five seconds, of which set() waits three
  CHECK_EQ(device.set("ON,volume=40,duration=5,tone=Doorbell"),
           string(R"({"state":"ON","tone":"Doorbell","volume":40})"));
  CHECK_EQ(device.state(), string(R"({"state":"OFF","tone":"Doorbell","volume":40})"));
  CHECK((played == std::vector<string>{"Fire 100", "off", "Doorbell 40", "off"}));
  // A new sound without a duration goes on, also after the end of the one before
  device.set("ON,duration=5");
  device.set("ON,tone=Fire");
  device.run(5000);
  CHECK_EQ(device.state(), string(R"({"state":"ON","tone":"Fire","volume":40})"));
}

TEST(an_action_with_values) {
  ActionTrigger<std::string, int32_t, bool, float> show({"line", "seconds", "bright", "volume"});
  std::vector<string> shown;
  struct Show : Action<std::string, int32_t, bool, float> {
    std::vector<string> *shown;
    void play(const std::string &line, const int32_t &seconds, const bool &bright, const float &volume) override {
      this->shown->push_back(line + " " + std::to_string(seconds) + (bright ? " bright " : " dim ") +
                             std::to_string(std::lround(volume * 100)));
    }
  } act;
  act.shown = &shown;
  Automation<std::string, int32_t, bool, float> automation(&show);
  automation.add_action(&act);

  Board device(&show);
  // Home Assistant has no entity for it, but the bridge knows what it takes
  CHECK(!device.describes(R"("it")"));
  device.set(R"({"line": "Caf\u00e9", "seconds": 5, "bright": true, "volume": 0.4})");
  device.set(R"({"volume": 1, "bright": false, "seconds": -60, "line": ""})");
  // The bridge refuses these: a value is missing, one too many, and a text for a number
  device.set(R"({"line": "Hello", "seconds": 5, "bright": true})");
  device.set(R"({"line": "Hello", "seconds": 5, "bright": true, "volume": 1, "more": 1})");
  device.set(R"({"line": "Hello", "seconds": "5", "bright": true, "volume": 1})");
  device.set("Hello");
  CHECK((shown == std::vector<string>{"Caf\xC3\xA9 5 bright 40", " -60 dim 100"}));
}

TEST(an_action_without_values) {
  ActionTrigger<> beep({});
  int beeps = 0;
  struct Beep : Action<> {
    int *beeps;
    void play() override { ++*this->beeps; }
  } act;
  act.beeps = &beeps;
  Automation<> automation(&beep);
  automation.add_action(&act);

  Board device(&beep);
  device.set("{}");
  device.set("{}");
  CHECK_EQ(beeps, 2);
}

TEST(a_binary_sensor_that_finds_out_its_first_state_late) {
  BinarySensor motion;
  Board device(&motion);
  CHECK_EQ(device.state(), string("(none)"));
  motion.publish_state(true);
  CHECK_EQ(device.state(), string("ON"));
  motion.publish_state(false);
  CHECK_EQ(device.state(), string("OFF"));
}

TEST(a_binary_sensor_that_becomes_unknown) {
  BinarySensor motion;
  motion.publish_state(true);
  Board device(&motion);
  CHECK_EQ(device.state(), string("ON"));
  motion.invalidate_state();
  CHECK_EQ(device.state(), string("None"));
  motion.publish_state(true);
  CHECK_EQ(device.state(), string("ON"));
}

TEST(settings_that_home_assistant_shows) {
  Text secret;
  secret.traits.set_max_length(20);
  secret.traits.set_mode(text::TEXT_MODE_PASSWORD);
  {
    Board device(&secret);
    CHECK(device.describes(R"("max":20,"mode":"password")"));
    CHECK_EQ(device.set("a b"), string("a b"));
  }
  Number number;
  for (const auto &[mode, json] : {std::pair{number::NUMBER_MODE_BOX, R"("mode":"box")"},
                                   std::pair{number::NUMBER_MODE_SLIDER, R"("mode":"slider")"}}) {
    number.traits.set_mode(mode);
    Board device(&number);
    CHECK(device.describes(json));
  }
  number.traits.set_mode(number::NUMBER_MODE_AUTO);
  {
    Board device(&number);
    CHECK(!device.describes(R"("mode")"));
  }
  Switch blind;
  blind.assumed = true;
  {
    Board device(&blind);
    CHECK(device.describes(R"("optimistic":true)"));
    CHECK_EQ(device.set("ON"), string("ON"));
  }
  settings = 1 << 25;  // _DISABLED_BY_DEFAULT_SHIFT
  Switch rare;
  settings = 0;
  Board device(&rare);
  CHECK(device.describes(R"("enabled_by_default":false)"));
  CHECK(!device.describes("optimistic"));
}

TEST(a_sensor_that_follows_home_assistant) {
  espnow2mqtt_device::HomeAssistantSensor outside;
  espnow2mqtt_device::HomeAssistantSensor brightness;
  Follower panel{{"sensor.outside", &outside}, {"light.desk#brightness", &brightness}};
  CHECK(outside.has_state() && std::isnan(outside.state));  // nobody shares it yet

  panel.share("sensor/outside/state", "21.5");
  panel.share("light/desk/brightness", "128");
  CHECK_EQ(outside.state, 21.5f);
  CHECK_EQ(brightness.state, 128.0f);

  panel.share("sensor/outside/state", "unavailable");
  CHECK(std::isnan(outside.state));
  CHECK_EQ(brightness.state, 128.0f);
}

TEST(a_binary_sensor_that_follows_home_assistant) {
  espnow2mqtt_device::HomeAssistantBinarySensor door;
  espnow2mqtt_device::HomeAssistantBinarySensor muted;
  Follower panel{{"binary_sensor.door", &door}, {"media_player.radio#is_volume_muted", &muted}};
  CHECK(!door.has_state());

  panel.share("binary_sensor/door/state", "on");
  panel.share("media_player/radio/is_volume_muted", "false");
  CHECK(door.has_state() && door.state);
  CHECK(muted.has_state() && !muted.state);

  panel.share("binary_sensor/door/state", "off");
  panel.share("media_player/radio/is_volume_muted", "true");
  CHECK(door.has_state() && !door.state);
  CHECK(muted.has_state() && muted.state);

  panel.share("binary_sensor/door/state", "unavailable");
  CHECK(!door.has_state());
}

TEST(a_text_sensor_that_follows_home_assistant) {
  espnow2mqtt_device::HomeAssistantTextSensor weather;
  Follower panel{{"weather.home", &weather}};
  CHECK_EQ(weather.state, string("unknown"));

  panel.share("weather/home/state", "sunny");
  CHECK_EQ(weather.state, string("sunny"));
}

TEST(two_entities_that_follow_the_same_state) {
  espnow2mqtt_device::HomeAssistantSensor number;
  espnow2mqtt_device::HomeAssistantTextSensor text;
  Follower panel{{"sensor.outside", &number}, {"sensor.outside", &text}};

  panel.share("sensor/outside/state", "3");
  CHECK_EQ(number.state, 3.0f);
  CHECK_EQ(text.state, string("3"));
}

TEST(a_switch_that_controls_home_assistant) {
  Control<espnow2mqtt_device::HomeAssistantSwitch> desk("light.desk");
  desk.entity.turn_on();
  CHECK_EQ(desk.asked(), string(R"({"action":"homeassistant.turn_on","entity_id":"light.desk","data":""})"));
  CHECK(!desk.entity.state);  // it shows what Home Assistant says, and that hasn't changed

  desk.share("light/desk/state", "on");
  CHECK(desk.entity.state);
  desk.share("light/desk/state", "unavailable");
  CHECK(desk.entity.state);

  desk.entity.turn_off();
  CHECK_EQ(desk.asked(), string(R"({"action":"homeassistant.turn_off","entity_id":"light.desk","data":""})"));
  desk.share("light/desk/state", "off");
  CHECK(!desk.entity.state);
}

TEST(a_number_that_controls_home_assistant) {
  Control<espnow2mqtt_device::HomeAssistantNumber> target("input_number.target", "input_number.set_value");
  target.entity.traits.set_min_value(NAN);  // as without a range in the YAML
  target.entity.traits.set_max_value(NAN);
  CHECK(std::isnan(target.entity.state));

  target.entity.make_call().set_value(21.5f).perform();
  CHECK_EQ(target.asked(), string(R"({"action":"input_number.set_value","entity_id":"input_number.target",)"
                                  R"("data":"{\"value\":21.5}"})"));
  CHECK(std::isnan(target.entity.state));

  target.share("input_number/target/state", "21.5");
  CHECK_EQ(target.entity.state, 21.5f);
  target.share("input_number/target/state", "unavailable");
  CHECK(std::isnan(target.entity.state));
}

TEST(a_select_that_controls_home_assistant) {
  Control<espnow2mqtt_device::HomeAssistantSelect> mode("input_select.mode", "input_select.select_option");
  mode.entity.traits.set_options({"Day", "Night"});
  CHECK(!mode.entity.has_state());

  mode.entity.make_call().set_option("Night").perform();
  CHECK_EQ(mode.asked(), string(R"({"action":"input_select.select_option","entity_id":"input_select.mode",)"
                                R"("data":"{\"option\":\"Night\"}"})"));
  CHECK(!mode.entity.has_state());

  mode.share("input_select/mode/state", "Night");
  CHECK_EQ(string(mode.entity.current_option()), string("Night"));
  mode.share("input_select/mode/state", "Party");  // the YAML doesn't have it
  CHECK_EQ(string(mode.entity.current_option()), string("Night"));
}

TEST(a_button_that_controls_home_assistant) {
  espnow2mqtt_device::HomeAssistantButton movie;
  Follower panel{};
  movie.set_parent(&panel.device);
  movie.set_entity_id("scene.movie");
  movie.set_action("scene.turn_on");
  movie.press();
  CHECK(panel.calls() == Strings{R"({"action":"scene.turn_on","entity_id":"scene.movie","data":""})"});
}

TEST(a_text_that_controls_home_assistant) {
  Control<espnow2mqtt_device::HomeAssistantText> note("input_text.note", "input_text.set_value");
  note.entity.traits.set_max_length(150);
  note.entity.make_call().set_value("Back \"soon\"").perform();
  CHECK_EQ(note.asked(), string(R"({"action":"input_text.set_value","entity_id":"input_text.note",)"
                                R"("data":"{\"value\":\"Back \\\"soon\\\"\"}"})"));
  CHECK(note.entity.state.empty());

  note.share("input_text/note/state", "Back soon");
  CHECK_EQ(note.entity.state, string("Back soon"));
}

TEST(a_radio_that_sends) {
  Radio radio(433'920'000, 433'920'000);
  Board device(&radio);
  const Strings radios = world->on(PREFIX + "radio");
  CHECK(!radios.empty() && radios.back().find(R"("min_frequency":433920000,"max_frequency":433920000)") != string::npos);
  world->mqtt(PREFIX + "set/it", "OOK,433920000,5,350,-10850,1050,-350");
  device.run(3000);
  CHECK_EQ(radio.frequency, 433'920'000u);
  CHECK_EQ(radio.times, 5u);
  CHECK(radio.sent == std::vector<int32_t>{350, -10850, 1050, -350});
}

TEST(a_radio_has_a_range_of_whole_kilohertz) {
  Radio radio(433'050'999, 434'790'001);
  Board device(&radio);
  const Strings radios = world->on(PREFIX + "radio");
  CHECK(!radios.empty() && radios.back().find(R"("min_frequency":433050000,"max_frequency":434791000)") != string::npos);
}

TEST(a_radio_for_any_frequency) {
  Radio radio;
  Board device(&radio);
  const Strings radios = world->on(PREFIX + "radio");
  CHECK(!radios.empty() && radios.back().find("min_frequency") == string::npos);
}

TEST(a_radio_that_hears) {
  Radio radio(0, 0, true);
  Board device(&radio);
  const Strings radios = world->on(PREFIX + "radio");
  CHECK(!radios.empty() && radios.back().find(R"("schema":"receiver")") != string::npos);
  std::vector<int32_t> code;
  for (int bit = 0; bit < 12; ++bit)
    code.insert(code.end(), {bit % 3 == 0 ? 1050 : 350, bit % 3 == 0 ? -350 : -1050});
  const auto hear = [&] {
    radio.on_receive(remote_base::RemoteReceiveData(code, 25, remote_base::TOLERANCE_MODE_PERCENTAGE));
    device.run(100);
  };
  hear();
  hear();  // the remote repeats its signal while its button is held
  device.run(1000);
  CHECK_EQ(world->on(PREFIX + "event/it").size(), 1u);
  CHECK(world->on(PREFIX + "event/it").back().find(R"("modulation":"OOK","timings":[1050,-350,350,-1050,)") !=
        string::npos);
  hear();
  device.run(1000);
  CHECK_EQ(world->on(PREFIX + "event/it").size(), 2u);
}
