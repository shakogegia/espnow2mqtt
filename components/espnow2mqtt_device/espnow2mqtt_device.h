#pragma once

#include "esphome/core/defines.h"

#if defined(USE_ESP32) || defined(USE_ESP8266) || defined(USE_HOST)

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "esphome/components/json/json_util.h"
#include "esphome/core/automation.h"
#include "esphome/core/component.h"
#include "esphome/core/entity_base.h"
#include "esphome/core/helpers.h"
#include "esphome/core/preferences.h"
#include "espnow2mqtt/action.h"
#include "espnow2mqtt/esp_device.h"

#ifdef USE_ALARM_CONTROL_PANEL
#include "esphome/components/alarm_control_panel/alarm_control_panel.h"
#endif
#ifdef USE_CAMERA
#include "esphome/components/camera/camera.h"
#endif
#ifdef USE_BINARY_SENSOR
#include "esphome/components/binary_sensor/binary_sensor.h"
#endif
#ifdef USE_BUTTON
#include "esphome/components/button/button.h"
#endif
#ifdef USE_CLIMATE
#include "esphome/components/climate/climate.h"
#endif
#ifdef USE_COVER
#include "esphome/components/cover/cover.h"
#endif
#ifdef USE_DATETIME_DATE
#include "esphome/components/datetime/date_entity.h"
#endif
#ifdef USE_DATETIME_DATETIME
#include "esphome/components/datetime/datetime_entity.h"
#endif
#ifdef USE_DATETIME_TIME
#include "esphome/components/datetime/time_entity.h"
#endif
#ifdef USE_DEEP_SLEEP
#include "esphome/components/deep_sleep/deep_sleep_component.h"
#endif
#ifdef USE_EVENT
#include "esphome/components/event/event.h"
#endif
#ifdef USE_FAN
#include "esphome/components/fan/fan.h"
#endif
#ifdef USE_LIGHT
#include "esphome/components/light/light_state.h"
#endif
#ifdef USE_LOCK
#include "esphome/components/lock/lock.h"
#endif
#ifdef USE_NUMBER
#include "esphome/components/number/number.h"
#endif
#ifdef USE_SELECT
#include "esphome/components/select/select.h"
#endif
#ifdef USE_SENSOR
#include "esphome/components/sensor/sensor.h"
#endif
#ifdef USE_SWITCH
#include "esphome/components/switch/switch.h"
#endif
#ifdef USE_TEXT
#include "esphome/components/text/text.h"
#endif
#ifdef USE_TEXT_SENSOR
#include "esphome/components/text_sensor/text_sensor.h"
#endif
#ifdef USE_VALVE
#include "esphome/components/valve/valve.h"
#endif
#ifdef USE_WATER_HEATER
#include "esphome/components/water_heater/water_heater.h"
#endif
#ifdef USE_RADIO_FREQUENCY
#include "esphome/components/radio_frequency/radio_frequency.h"
#endif

#ifdef USE_ESPNOW2MQTT_INFRARED
#include "esphome/components/remote_base/remote_base.h"
#endif
#ifdef USE_ESPNOW2MQTT_TIME
#include "time/bridge_time.h"
#endif

namespace esphome::espnow2mqtt_device {

/// Something that follows a state of Home Assistant, such as a sensor of the platform espnow2mqtt_device
class StateListener {
 public:
  /// Nothing if Home Assistant has no such state, or doesn't share it
  virtual void on_state(const std::optional<std::string> &state) = 0;
};

/// ESPHome has no sirens. The actions of this one say how it makes its noise.
class Siren final : public Component {
 public:
  Siren(const char *name, const char *icon) : name_(name), icon_(icon) {}
  void add_tone(const char *tone) { this->tones_.emplace_back(tone); }
  void set_has_volume(bool has_volume) { this->has_volume_ = has_volume; }
  void set_triggers(Trigger<std::string, float> *turn_on, Trigger<> *turn_off) {
    this->on_trigger_ = turn_on;
    this->off_trigger_ = turn_off;
  }
  void add_on_state_callback(std::function<void()> &&callback) { this->callbacks_.push_back(std::move(callback)); }

  e2m::Entity describe(const char *key) const;
  e2m::Attributes values() const;
  void obey(const e2m::Attributes &wanted);
  /// In the last tone and volume
  void turn_on() { this->obey({{e2m::Attr::On, true}}); }
  void turn_off() { this->obey({{e2m::Attr::On, false}}); }

 protected:
  const char *name_;
  const char *icon_;
  std::vector<std::string> tones_;
  bool has_volume_{false};
  Trigger<std::string, float> *on_trigger_{nullptr};
  Trigger<> *off_trigger_{nullptr};
  std::vector<std::function<void()>> callbacks_;
  bool on_{false};
  uint8_t tone_{0};
  float volume_{100};  // in percent
};

/// ESPHome has no robots. The actions of this one say how it does its tasks, and the device says what it does now
class Robot {
 public:
  Robot(e2m::EntityKind kind, const char *name, const char *icon) : kind_(kind), name_(name), icon_(icon) {}
  void add_task(const char *task, Trigger<> *trigger) {
    this->tasks_.emplace_back(task);
    this->task_triggers_.push_back(trigger);
  }
  void add_on_state_callback(std::function<void()> &&callback) { this->callbacks_.push_back(std::move(callback)); }

  e2m::Entity describe(const char *key) const;
  const e2m::Attributes &values() const { return this->values_; }
  void obey(const e2m::Attributes &wanted);
  /// cleaning or mowing, docked, paused, idle, returning or error
  void set_state(const std::string &state);

 protected:
  void set_(e2m::Attr attr, float value);

  e2m::EntityKind kind_;
  const char *name_;
  const char *icon_;
  std::vector<std::string> tasks_;
  std::vector<Trigger<> *> task_triggers_;
  std::vector<std::string> fan_speeds_;
  Trigger<std::string> *fan_speed_trigger_{nullptr};
  std::vector<std::function<void()>> callbacks_;
  e2m::Attributes values_;
};

class Vacuum final : public Robot {
 public:
  Vacuum(const char *name, const char *icon) : Robot(e2m::EntityKind::Vacuum, name, icon) {}
  void add_fan_speed(const char *speed) { this->fan_speeds_.emplace_back(speed); }
  void set_fan_speed_trigger(Trigger<std::string> *trigger) { this->fan_speed_trigger_ = trigger; }
  /// One of its speeds
  void set_fan_speed(const std::string &speed);
};

class LawnMower final : public Robot {
 public:
  LawnMower(const char *name, const char *icon) : Robot(e2m::EntityKind::LawnMower, name, icon) {}
};

#ifdef USE_ESPNOW2MQTT_HUMIDIFIER
/// ESPHome has no humidifiers. This one shows some of its other entities as one
class Humidifier final {
 public:
  Humidifier(const char *name, const char *icon, bool dries, switch_::Switch *on, number::Number *target)
      : name_(name), icon_(icon), dries_(dries), on_(on), target_(target) {}
#ifdef USE_SENSOR
  void set_humidity(sensor::Sensor *humidity) { this->humidity_ = humidity; }
#endif
#ifdef USE_SELECT
  void set_mode(select::Select *mode) { this->mode_ = mode; }
#endif
#ifdef USE_BINARY_SENSOR
  void set_running(binary_sensor::BinarySensor *running) { this->running_ = running; }
#endif
  void add_on_state_callback(const std::function<void()> &callback);

  e2m::Entity describe(const char *key) const;
  e2m::Attributes values() const;
  void obey(const e2m::Attributes &wanted);

 protected:
  const char *name_;
  const char *icon_;
  bool dries_;
  switch_::Switch *on_;
  number::Number *target_;
#ifdef USE_SENSOR
  sensor::Sensor *humidity_{nullptr};
#endif
#ifdef USE_SELECT
  select::Select *mode_{nullptr};
#endif
#ifdef USE_BINARY_SENSOR
  binary_sensor::BinarySensor *running_{nullptr};
#endif
};
#endif

#ifdef USE_ESPNOW2MQTT_INFRARED
/// Sends what Home Assistant wants with a remote_transmitter, or tells it what a remote_receiver hears
class Infrared final : public remote_base::RemoteReceiverListener {
 public:
  Infrared(const char *name, const char *icon) : name_(name), icon_(icon) {}
  void set_transmitter(remote_base::RemoteTransmitterBase *transmitter) { this->transmitter_ = transmitter; }
  void add_on_signal_callback(std::function<void(const e2m::Signal &)> &&callback) {
    this->callback_ = std::move(callback);
  }

  e2m::Entity describe(const char *key) const;
  void send(const e2m::Signal &signal);
  bool on_receive(remote_base::RemoteReceiveData data) override;

 protected:
  const char *name_;
  const char *icon_;
  remote_base::RemoteTransmitterBase *transmitter_{nullptr};  // none for a receiver
  std::function<void(const e2m::Signal &)> callback_;
};
#endif

/// Something that Home Assistant runs on the device with values, as an action of ESPHome's API
class ActionEntity {
 public:
  /// Each value with its type, as the description of the device names them
  virtual std::vector<std::string> variables() const = 0;
  /// False if a value is missing or of another type than the YAML says
  virtual bool run(const e2m::ActionValues &values) = 0;

 protected:
  static constexpr const char *type_of_(bool * /*unused*/) { return "bool"; }
  static constexpr const char *type_of_(int32_t * /*unused*/) { return "int"; }
  static constexpr const char *type_of_(float * /*unused*/) { return "float"; }
  static constexpr const char *type_of_(std::string * /*unused*/) { return "string"; }
  static void read_(const e2m::ActionValues &values, const char *name, std::optional<bool> &to) {
    to = values.flag(name);
  }
  static void read_(const e2m::ActionValues &values, const char *name, std::optional<int32_t> &to) {
    to = values.whole_number(name);
  }
  static void read_(const e2m::ActionValues &values, const char *name, std::optional<float> &to) {
    if (const std::optional<double> number = values.number(name))
      to = static_cast<float>(*number);
  }
  static void read_(const e2m::ActionValues &values, const char *name, std::optional<std::string> &to) {
    to = values.text(name);
  }
};

template<typename... Ts> class ActionTrigger final : public ActionEntity, public Trigger<Ts...> {
 public:
  explicit ActionTrigger(std::array<const char *, sizeof...(Ts)> names) : names_(names) {}

  std::vector<std::string> variables() const override {
    return this->variables_(std::index_sequence_for<Ts...>{});
  }
  bool run(const e2m::ActionValues &values) override { return this->run_(values, std::index_sequence_for<Ts...>{}); }

 protected:
  template<size_t... I> std::vector<std::string> variables_(std::index_sequence<I...> /*unused*/) const {
    return {(std::string(this->names_[I]) + ":" + ActionEntity::type_of_(static_cast<Ts *>(nullptr)))...};
  }
  template<size_t... I> bool run_(const e2m::ActionValues &values, std::index_sequence<I...> /*unused*/) {
    std::tuple<std::optional<Ts>...> found;
    (ActionEntity::read_(values, this->names_[I], std::get<I>(found)), ...);
    if (!(std::get<I>(found).has_value() && ...))
      return false;
    this->trigger(*std::get<I>(found)...);
    return true;
  }

  std::array<const char *, sizeof...(Ts)> names_;
};

/// Gets the messages that Home Assistant sends to people
class Notifier final {
 public:
  Notifier(const char *name, const char *icon) : name_(name), icon_(icon) {}
  void set_trigger(Trigger<std::string> *on_message) { this->on_message_ = on_message; }

  e2m::Entity describe(const char *key) const;
  void show(const std::string &message) { this->on_message_->trigger(message); }

 protected:
  const char *name_;
  const char *icon_;
  Trigger<std::string> *on_message_{nullptr};
};

/// Lets the bridge say if the device is home
class Presence final {
 public:
  Presence(const char *name, const char *icon, uint32_t away_after_s)
      : name_(name), icon_(icon), away_after_s_(away_after_s) {}

  e2m::Entity describe(const char *key) const;

 protected:
  const char *name_;
  const char *icon_;
  uint32_t away_after_s_;
};

/// Reports ESPHome entities to an espnow2mqtt bridge and carries out its commands. The protocol
/// and the radio are in the espnow2mqtt library.
class Espnow2MqttDevice final : public Component {
 public:
#ifdef USE_ESP8266
  Espnow2MqttDevice();
#endif
  void set_pairing_code(const char *pairing_code) { this->pairing_code_ = pairing_code; }
  void set_area(const char *area) { this->area_ = area; }
  void set_expire_after(uint16_t seconds) { this->expire_after_s_ = seconds; }
  void set_relay(bool relay) { this->relay_ = relay; }
  /// Sends in Espressif's Long Range mode if the bridge hears that
  void set_long_range(bool long_range) { this->long_range_ = long_range; }
  /// Lets Home Assistant flash the lights. Older bridges refuse the device then
  void set_flash_lights(bool flash_lights) { this->flash_lights_ = flash_lights; }
#ifdef USE_ESPNOW2MQTT_LOG
  /// Call it before any setup(), so that Home Assistant also gets what goes wrong there. With
  /// live_log, the device has a switch that sends every line while it is on
  void listen_to_log(bool send_warnings, bool live_log);
#endif
#ifdef USE_SWITCH
  /// The device is a relay only while it is on. A change restarts the device
  void set_relay_switch(switch_::Switch *relay_switch) { this->relay_switch_ = relay_switch; }
#endif
  void set_scans_tags(bool scans_tags) { this->scans_tags_ = scans_tags; }
  void set_updates(const e2m::Updates *updates) { this->updates_ = updates; }
#ifdef USE_DEEP_SLEEP
  /// With the sleep_duration of the YAML, or 0 if only a pin wakes the device
  void set_deep_sleep(deep_sleep::DeepSleepComponent *deep_sleep, uint32_t sleep_duration_ms) {
    this->deep_sleep_ = deep_sleep;
    this->sleep_duration_ms_ = sleep_duration_ms;
  }
  void set_sleep_when_delivered(bool sleep) { this->sleep_when_delivered_ = sleep; }
#ifdef USE_SWITCH
  /// The device sleeps only while it is on. A change restarts the device
  void set_sleep_switch(switch_::Switch *sleep_switch) { this->sleep_switch_ = sleep_switch; }
#endif
#endif

#ifdef USE_SENSOR
  void add(const char *key, sensor::Sensor *sensor);
#endif
#ifdef USE_BINARY_SENSOR
  void add(const char *key, binary_sensor::BinarySensor *sensor);
#endif
#ifdef USE_TEXT_SENSOR
  void add(const char *key, text_sensor::TextSensor *sensor);
#endif
#ifdef USE_EVENT
  void add(const char *key, event::Event *event);
#endif
#ifdef USE_SWITCH
  void add(const char *key, switch_::Switch *a_switch);
#endif
#ifdef USE_NUMBER
  void add(const char *key, number::Number *number);
#endif
#ifdef USE_SELECT
  void add(const char *key, select::Select *select);
#endif
#ifdef USE_BUTTON
  void add(const char *key, button::Button *button);
#endif
#ifdef USE_LIGHT
  void add(const char *key, light::LightState *light);
#endif
#ifdef USE_COVER
  void add(const char *key, cover::Cover *cover);
#endif
#ifdef USE_VALVE
  void add(const char *key, valve::Valve *valve);
#endif
#ifdef USE_LOCK
  void add(const char *key, lock::Lock *lock);
#endif
#ifdef USE_FAN
  void add(const char *key, fan::Fan *fan);
#endif
#ifdef USE_CLIMATE
  void add(const char *key, climate::Climate *climate);
#endif
#ifdef USE_TEXT
  void add(const char *key, text::Text *text);
#endif
#ifdef USE_DATETIME_DATE
  void add(const char *key, datetime::DateEntity *date);
#endif
#ifdef USE_DATETIME_TIME
  void add(const char *key, datetime::TimeEntity *time);
#endif
#ifdef USE_DATETIME_DATETIME
  void add(const char *key, datetime::DateTimeEntity *datetime);
#endif
#ifdef USE_WATER_HEATER
  void add(const char *key, water_heater::WaterHeater *heater);
#endif
#ifdef USE_ESPNOW2MQTT_HUMIDIFIER
  void add(const char *key, Humidifier *humidifier);
#endif
#ifdef USE_ESPNOW2MQTT_INFRARED
  void add(const char *key, Infrared *infrared);
#endif
#ifdef USE_RADIO_FREQUENCY
  void add(const char *key, radio_frequency::RadioFrequency *radio);
#endif
#ifdef USE_ALARM_CONTROL_PANEL
  void add(const char *key, alarm_control_panel::AlarmControlPanel *alarm);
#endif
#ifdef USE_CAMERA
  void add(const char *key, camera::Camera *camera);
#endif
  /// The entity of the last add() stays out of Home Assistant until it has had a value
  void make_optional() { this->entries_.back().is_optional = true; }
  void add(const char *key, Notifier *notifier);
  void add(const char *key, ActionEntity *action);
  void add(const char *key, Presence *presence);
  void add(const char *key, Robot *robot);
  void add(const char *key, Siren *siren);
  void add_watch(const char *path, Trigger<std::string> *on_value);
  void add_watch(const char *path, StateListener *listener);
  void set_on_connect(Trigger<> *trigger) { this->on_connect_ = trigger; }
  void set_on_disconnect(Trigger<> *trigger) { this->on_disconnect_ = trigger; }
#ifdef USE_ESPNOW2MQTT_TIME
  void set_time(BridgeTime *time) { this->time_ = time; }
#endif

  void call(e2m::Call call);
  void pair();
  /// If the bridge answers. It also does without Home Assistant
  bool is_connected() const { return this->connected_; }
  void tag_scanned(const std::string &tag);
#ifdef USE_CAMERA
  /// Takes a picture and sends it
  void send_picture(camera::Camera *camera);
#endif

  void setup() override;
  void loop() override;
  void dump_config() override;
  /// After the entities have restored their states
  float get_setup_priority() const override { return setup_priority::LATE; }

  /// Deep sleep and restarts wait here until everything is delivered, for as long as they allow
  bool teardown() override;
  void on_powerdown() override;

 protected:
  /// A listed entity, ready for setup(), when its name, unit and so on are known
  struct Entry {
    EntityBase *entity;  // none if ESPHome has no such entity
    std::function<e2m::Entity()> describe;
    /// Reports the state from before setup(), and every later one
    std::function<void(uint8_t id)> subscribe;
    std::function<void(const e2m::Value &)> obey;
    std::function<e2m::Value()> value;  // the current state
    /// Reports the current state again
    std::function<void(uint8_t id)> report;
    /// Every wake is there to measure it
    bool is_reading;
    /// A contact or a button, which people wait for
    bool can_wake;
    bool is_optional;
    const char *key;  // of an optional one
  };
  struct Watch {
    const char *path;
    Trigger<std::string> *on_value;  // of an automation, or
    StateListener *listener;         // an entity
  };

  template<typename E> void add_stateful_(const char *key, E *entity, Entry entry);
  /// For an entity with several values. `values` gets all of them
  template<typename E> void add_with_attributes_(E *entity, Entry entry, std::function<e2m::Attributes()> values);
  /// Tells the bridge about the entities, and connects to it
  void start_();
  /// Remembers which optional entities have had a value. True if there are new ones
  bool find_optional_();
  void keep_found_();
  /// Starts the automations for it
  void follow_connection_();
  /// Lets a status LED blink on a device that is always on
  void warn_without_bridge_();
  bool stays_awake_() const {
#ifdef USE_DEEP_SLEEP
    return this->deep_sleep_ == nullptr;
#else
    return true;
#endif
  }
  bool usable_() { return this->device_.has_value() && !this->is_failed(); }
#ifdef USE_DEEP_SLEEP
  bool still_reading_() const;
  /// A contact has woken the device, and its state is known. That must not wait for the readings
  bool woken_by_change_() const;
  void maybe_sleep_(uint32_t started_ms);
  /// Shortens the sleep if a value didn't arrive, so that Home Assistant gets it soon after it is back
  void sleep_less_();
#endif

  const char *pairing_code_{""};
  const char *area_{""};
  uint16_t expire_after_s_{0};
  const e2m::Updates *updates_{nullptr};
  bool relay_{false};
  bool long_range_{false};
  bool flash_lights_{false};
#ifdef USE_SWITCH
  void follow_switches_();
  /// A switch that says what the device is from its start on, and its state at the start
  struct Mode {
    switch_::Switch *control;
    bool at_start;
  };
  std::vector<Mode> modes_;
  switch_::Switch *relay_switch_{nullptr};
#endif
  bool scans_tags_{false};
  uint8_t tag_scanner_{0};
  std::vector<Entry> entries_;
  std::vector<Entry> optional_;  // all of them, in the order of the configuration
  uint32_t found_{0};            // a bit for each of them
  ESPPreferenceObject found_preference_;
  bool forgets_found_{false};
  bool pairs_early_{false};  // somebody asked for it before start_()
  std::optional<uint32_t> start_at_;    // it waits for the first values
  std::optional<uint32_t> restart_at_;  // to tell the bridge about other entities, or for a switch
  std::vector<Watch> watches_;
  Trigger<> *on_connect_{nullptr};
  Trigger<> *on_disconnect_{nullptr};
  bool connected_{false};  // as the automations know it
#ifdef USE_CAMERA
  /// Gets the pictures of a camera, which also takes some that nobody asked for
  struct Photographer final : public camera::CameraListener {
    Photographer(Espnow2MqttDevice *device, camera::Camera *camera) : device(device), camera(camera) {}
    void on_camera_image(const std::shared_ptr<camera::CameraImage> &image) override;

    Espnow2MqttDevice *device;
    camera::Camera *camera;
    uint8_t id{0};
    bool wanted{false};  // a picture was asked for and is not there yet
  };
  std::vector<std::unique_ptr<Photographer>> photographers_;
#endif
#ifdef USE_ESPNOW2MQTT_TIME
  BridgeTime *time_{nullptr};
#endif
  std::vector<e2m::Call> early_calls_;  // from automations that ran before setup()
  bool says_packets_ = false;  // a line about packets or the bridge, which is no reason for a packet
#ifdef USE_ESPNOW2MQTT_LOG
  void on_log_(uint8_t level, const char *line, size_t size);
  std::vector<e2m::LogLine> early_lines_;  // the same, of the log
  bool send_warnings_ = false;
  bool live_log_ = false;
#endif
  std::optional<e2m::DeviceDriver> device_;
  HighFrequencyLoopRequester high_freq_;
  /// An event, a tag or a call waits, which must not wait for the readings
  bool urgent_{false};
#ifdef USE_DEEP_SLEEP
  deep_sleep::DeepSleepComponent *deep_sleep_{nullptr};
  uint32_t sleep_duration_ms_{0};
  bool sleep_when_delivered_{false};
#ifdef USE_SWITCH
  switch_::Switch *sleep_switch_{nullptr};
#endif
  bool keeps_awake_{false};
  bool asked_to_sleep_{false};
  bool sending_{false};
#endif
  /// When it last had something new to send, or got a command or a state
  std::optional<uint32_t> changed_at_;
};

template<typename... Ts> class CallAction : public Action<Ts...>, public Parented<Espnow2MqttDevice> {
 public:
  TEMPLATABLE_VALUE(std::string, action)
  TEMPLATABLE_VALUE(std::string, entity_id)

  template<typename F> void add_data(const char *key, F value) {
    this->data_.push_back([key, value](JsonObject root, const Ts &...x) { root[key] = value(x...); });
  }
  void add_json(const char *key, const char *json) {
    this->data_.push_back([key, json](JsonObject root, const Ts &...x) { root[key] = serialized(json); });
  }

  /// A value that Home Assistant fills in, such as "It is {{ humidity }} %", as data_template on Wi-Fi
  template<typename V> void add_template(const char *key, V text) {
    TemplatableValue<std::string, Ts...> value = text;
    this->templates_.push_back([key, value](JsonObject root, const Ts &...x) { root[key] = value.value(x...); });
  }
  /// What a template can use by its name
  template<typename F> void add_variable(const char *key, F value) {
    this->variables_.push_back([key, value](JsonObject root, const Ts &...x) { root[key] = value(x...); });
  }

  void play(const Ts &...x) override {
    e2m::Call call;
    call.action = this->action_.value(x...);
    call.entity_id = this->entity_id_.value(x...);
    if (!this->data_.empty() || !this->templates_.empty()) {
      call.data = json::build_json([&](JsonObject root) {
        for (const auto &add : this->data_)
          add(root, x...);
        if (this->templates_.empty())
          return;
        // The templates and then their variables, which docs/protocol.md describes
        JsonArray both = root["data_template"].to<JsonArray>();
        JsonObject templates = both.add<JsonObject>();
        for (const auto &add : this->templates_)
          add(templates, x...);
        JsonObject variables = both.add<JsonObject>();
        for (const auto &add : this->variables_)
          add(variables, x...);
      });
    }
    this->parent_->call(std::move(call));
  }

 protected:
  using Part = std::function<void(JsonObject, const Ts &...)>;
  std::vector<Part> data_;
  std::vector<Part> templates_;
  std::vector<Part> variables_;
};

template<typename... Ts> class ConnectedCondition : public Condition<Ts...>, public Parented<Espnow2MqttDevice> {
 public:
  bool check(const Ts &...x) override { return this->parent_->is_connected(); }
};

template<typename... Ts> class PairAction : public Action<Ts...>, public Parented<Espnow2MqttDevice> {
 public:
  void play(const Ts &...x) override { this->parent_->pair(); }
};

template<typename... Ts> class SirenOnAction : public Action<Ts...>, public Parented<Siren> {
 public:
  void play(const Ts &...x) override { this->parent_->turn_on(); }
};

template<typename... Ts> class SirenOffAction : public Action<Ts...>, public Parented<Siren> {
 public:
  void play(const Ts &...x) override { this->parent_->turn_off(); }
};

template<typename... Ts> class VacuumStateAction : public Action<Ts...>, public Parented<Vacuum> {
 public:
  TEMPLATABLE_VALUE(std::string, state)
  TEMPLATABLE_VALUE(std::string, fan_speed)

  void play(const Ts &...x) override {
    if (this->state_.has_value())
      this->parent_->set_state(this->state_.value(x...));
    if (this->fan_speed_.has_value())
      this->parent_->set_fan_speed(this->fan_speed_.value(x...));
  }
};

template<typename... Ts> class LawnMowerStateAction : public Action<Ts...>, public Parented<LawnMower> {
 public:
  TEMPLATABLE_VALUE(std::string, state)

  void play(const Ts &...x) override { this->parent_->set_state(this->state_.value(x...)); }
};

#ifdef USE_CAMERA
template<typename... Ts> class SendPictureAction : public Action<Ts...>, public Parented<Espnow2MqttDevice> {
 public:
  void set_camera(camera::Camera *camera) { this->camera_ = camera; }

  void play(const Ts &...x) override { this->parent_->send_picture(this->camera_); }

 protected:
  camera::Camera *camera_{nullptr};
};
#endif

template<typename... Ts> class TagScannedAction : public Action<Ts...>, public Parented<Espnow2MqttDevice> {
 public:
  TEMPLATABLE_VALUE(std::string, tag)

  void play(const Ts &...x) override { this->parent_->tag_scanned(this->tag_.value(x...)); }
};

}  // namespace esphome::espnow2mqtt_device

#endif  // USE_ESP32 || USE_ESP8266 || USE_HOST
