#include "espnow2mqtt_device.h"

#if defined(USE_ESP32) || defined(USE_ESP8266) || defined(USE_HOST)

#include <algorithm>
#include <cmath>

#include "describe.h"
#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"
#include "esphome/core/preferences.h"
#include "esphome/core/progmem.h"
#ifdef USE_ESPNOW2MQTT_LOG
#include "esphome/components/logger/logger.h"
#endif
#include "espnow2mqtt/date_time.h"
#include "espnow2mqtt/state_cache.h"
#ifdef USE_ESP8266
#include "preferences_port.h"
#endif

namespace esphome::espnow2mqtt_device {

ESPHOME_LOG_TAG(TAG, "espnow2mqtt_device");

/// A reading, a command or a state can start something that publishes its result a moment later
static constexpr uint32_t SETTLE_MS = 50;
/// How long a device without any known optional entity waits for the first one
static constexpr uint32_t FIND_MS = 6000;
/// The others come with it, or soon after
static constexpr uint32_t FIND_MORE_MS = 2500;
static constexpr size_t MAX_OPTIONAL = 32;
/// What __init__.py reserves on an ESP8266 as RTC_BYTES
static_assert(sizeof(e2m::DeviceRtc) == 76, "change __init__.py too");

#ifdef ESPHOME_PROJECT_VERSION
static constexpr const char *SW_VERSION = ESPHOME_PROJECT_VERSION;
#else
static constexpr const char *SW_VERSION = "ESPHome " ESPHOME_VERSION;
#endif

#ifdef USE_ESP8266
static e2m::DevicePort &port() {
  static PreferencesPort port;
  return port;
}
Espnow2MqttDevice::Espnow2MqttDevice() { port(); }
#else
static e2m::DevicePort &port() { return e2m::esp32_port(); }
#endif

// The state of an entity that has one

#ifdef USE_SENSOR
static e2m::Value value_of(sensor::Sensor *sensor) {
  const float scale = std::pow(10.0f, static_cast<float>(sensor->get_accuracy_decimals()));
  const float rounded = std::round(sensor->state * scale) / scale;
  return e2m::to_value(std::isfinite(rounded) ? rounded : sensor->state);
}
#endif
#ifdef USE_BINARY_SENSOR
static e2m::Value value_of(binary_sensor::BinarySensor *sensor) { return sensor->state; }
#endif
#ifdef USE_TEXT_SENSOR
static e2m::Value value_of(text_sensor::TextSensor *sensor) { return cut(sensor->state); }
#endif
#ifdef USE_SWITCH
static e2m::Value value_of(switch_::Switch *a_switch) { return a_switch->state; }
#endif
#ifdef USE_NUMBER
static e2m::Value value_of(number::Number *number) { return e2m::to_value(number->state); }
#endif
#ifdef USE_TEXT
static e2m::Value value_of(text::Text *text) { return cut(text->state); }
#endif
#ifdef USE_SELECT
static e2m::Value value_of(select::Select *select) {
  const auto index = select->active_index();
  return index.has_value() ? e2m::Value(e2m::EnumIndex{static_cast<uint8_t>(*index)}) : e2m::Value();
}
#endif

#ifdef USE_DATETIME_DATE
static e2m::Value value_of(datetime::DateEntity *date) {
  char text[24];
  snprintf(text, sizeof text, "%04u-%02u-%02u", date->year, date->month, date->day);
  return std::string(text);
}
#endif
#ifdef USE_DATETIME_TIME
static e2m::Value value_of(datetime::TimeEntity *time) {
  char text[24];
  snprintf(text, sizeof text, "%02u:%02u:%02u", time->hour, time->minute, time->second);
  return std::string(text);
}
#endif
#ifdef USE_DATETIME_DATETIME
/// ESPHome has it in the time zone of the device
static e2m::Value value_of(datetime::DateTimeEntity *datetime) {
  return e2m::moment_text(datetime->state_as_esptime().timestamp);
}
#endif

/// Adds what is the same for every entity that has a state.
template<typename E> void Espnow2MqttDevice::add_stateful_(const char *key, E *entity, Entry entry) {
  entry.entity = entity;
  entry.key = key;
  entry.value = [entity] { return entity->has_state() ? value_of(entity) : e2m::Value(); };
  entry.report = [this, value = entry.value](uint8_t id) {
    if (this->usable_())
      this->device_->set(id, value());
  };
  entry.subscribe = [entity, report = entry.report](uint8_t id) {
    on_change(entity, [report, id] { report(id); });
    if (entity->has_state())
      report(id);
  };
  this->entries_.push_back(std::move(entry));
}

#ifdef USE_SENSOR
void Espnow2MqttDevice::add(const char *key, sensor::Sensor *sensor) {
  Entry entry{};
  entry.is_reading = true;
  entry.describe = [key, sensor] {
    e2m::Entity described = describe(e2m::EntityKind::Sensor, key, sensor);
    described.unit = unless_empty(view(sensor->get_unit_of_measurement_ref()));
    described.decimals = static_cast<uint8_t>(std::clamp<int>(sensor->get_accuracy_decimals(), 0, 9));
    if (const sensor::StateClass state_class = sensor->get_state_class(); state_class != sensor::STATE_CLASS_NONE)
      described.state_class = progmem_string(reinterpret_cast<ProgmemStr>(sensor::state_class_to_string(state_class)));
    return described;
  };
  this->add_stateful_(key, sensor, std::move(entry));
}
#endif

#ifdef USE_BINARY_SENSOR
void Espnow2MqttDevice::add(const char *key, binary_sensor::BinarySensor *sensor) {
  Entry entry{};
  entry.is_reading = true;
  entry.can_wake = true;
  entry.describe = [key, sensor] { return describe(e2m::EntityKind::BinarySensor, key, sensor); };
  this->add_stateful_(key, sensor, std::move(entry));
}
#endif

#ifdef USE_TEXT_SENSOR
void Espnow2MqttDevice::add(const char *key, text_sensor::TextSensor *sensor) {
  Entry entry{};
  entry.is_reading = true;
  entry.describe = [key, sensor] { return describe(e2m::EntityKind::TextSensor, key, sensor); };
  this->add_stateful_(key, sensor, std::move(entry));
}
#endif

#ifdef USE_SWITCH
void Espnow2MqttDevice::add(const char *key, switch_::Switch *a_switch) {
  Entry entry{};
  entry.describe = [key, a_switch] {
    e2m::Entity described = describe(e2m::EntityKind::Switch, key, a_switch);
    if (a_switch->assumed_state())
      described.hints |= e2m::kHintAssumed;
    return described;
  };
  entry.obey = [a_switch](const e2m::Value &value) { a_switch->control(std::get<bool>(value)); };
  this->add_stateful_(key, a_switch, std::move(entry));
}
#endif

#ifdef USE_NUMBER
void Espnow2MqttDevice::add(const char *key, number::Number *number) {
  Entry entry{};
  entry.describe = [key, number] {
    e2m::Entity described = describe(e2m::EntityKind::Number, key, number);
    described.unit = unless_empty(view(number->get_unit_of_measurement_ref()));
    described.range = e2m::Range{number->traits.get_min_value(), number->traits.get_max_value(),
                                 number->traits.get_step()};
    if (number->traits.get_mode() == number::NUMBER_MODE_BOX)
      described.hints |= e2m::kHintBox;
    if (number->traits.get_mode() == number::NUMBER_MODE_SLIDER)
      described.hints |= e2m::kHintSlider;
    return described;
  };
  entry.obey = [number](const e2m::Value &value) {
    number->make_call().set_value(std::get<float>(value)).perform();
  };
  this->add_stateful_(key, number, std::move(entry));
}
#endif

#ifdef USE_SELECT
void Espnow2MqttDevice::add(const char *key, select::Select *select) {
  Entry entry{};
  entry.describe = [key, select] {
    e2m::Entity described = describe(e2m::EntityKind::Select, key, select);
    for (const char *option : select->traits.get_options())
      described.options.push_back(cut(option));
    return described;
  };
  entry.obey = [select](const e2m::Value &value) {
    select->make_call().set_index(std::get<e2m::EnumIndex>(value).index).perform();
  };
  this->add_stateful_(key, select, std::move(entry));
}
#endif

#ifdef USE_TEXT
void Espnow2MqttDevice::add(const char *key, text::Text *text) {
  Entry entry{};
  entry.describe = [key, text] {
    e2m::Entity described = describe(e2m::EntityKind::Text, key, text);
    // The rest of a longer text couldn't go through the air
    const int max = std::min<int>(text->traits.get_max_length(), e2m::kMaxString);
    const int min = std::clamp(text->traits.get_min_length(), 0, max);
    described.range = e2m::Range{static_cast<float>(min), static_cast<float>(max), 1};
    if (text->traits.get_mode() == text::TEXT_MODE_PASSWORD)
      described.hints |= e2m::kHintPassword;
    return described;
  };
  entry.obey = [text](const e2m::Value &value) {
    text->make_call().set_value(std::get<std::string>(value)).perform();
  };
  this->add_stateful_(key, text, std::move(entry));
}
#endif

#ifdef USE_DATETIME_DATE
void Espnow2MqttDevice::add(const char *key, datetime::DateEntity *date) {
  Entry entry{};
  entry.describe = [key, date] { return describe(e2m::EntityKind::Date, key, date); };
  entry.obey = [date](const e2m::Value &value) { date->make_call().set_date(std::get<std::string>(value)).perform(); };
  this->add_stateful_(key, date, std::move(entry));
}
#endif

#ifdef USE_DATETIME_TIME
void Espnow2MqttDevice::add(const char *key, datetime::TimeEntity *time) {
  Entry entry{};
  entry.describe = [key, time] { return describe(e2m::EntityKind::Time, key, time); };
  entry.obey = [time](const e2m::Value &value) { time->make_call().set_time(std::get<std::string>(value)).perform(); };
  this->add_stateful_(key, time, std::move(entry));
}
#endif

#ifdef USE_DATETIME_DATETIME
void Espnow2MqttDevice::add(const char *key, datetime::DateTimeEntity *datetime) {
  Entry entry{};
  entry.describe = [key, datetime] { return describe(e2m::EntityKind::DateTime, key, datetime); };
  entry.obey = [datetime](const e2m::Value &value) {
    if (const auto seconds = e2m::parse_moment(std::get<std::string>(value)))
      datetime->make_call().set_datetime(static_cast<time_t>(*seconds)).perform();
  };
  this->add_stateful_(key, datetime, std::move(entry));
}
#endif

#ifdef USE_ALARM_CONTROL_PANEL
void Espnow2MqttDevice::add(const char *key, alarm_control_panel::AlarmControlPanel *alarm) {
  using namespace alarm_control_panel;
  static_assert(ACP_STATE_TRIGGERED == static_cast<int>(e2m::AlarmState::Triggered));
  Entry entry{};
  entry.entity = alarm;
  entry.describe = [key, alarm] {
    e2m::Entity described = describe(e2m::EntityKind::AlarmPanel, key, alarm);
    const uint32_t features = alarm->get_supported_features();
    auto add_if = [&](bool can, std::string_view option) {
      if (can)
        described.options.emplace_back(option);
    };
    add_if(features & ACP_FEAT_ARM_HOME, "arm_home");
    add_if(features & ACP_FEAT_ARM_AWAY, "arm_away");
    add_if(features & ACP_FEAT_ARM_NIGHT, "arm_night");
    add_if(features & ACP_FEAT_ARM_VACATION, "arm_vacation");
    add_if(features & ACP_FEAT_ARM_CUSTOM_BYPASS, "arm_custom_bypass");
    add_if(features & ACP_FEAT_TRIGGER, "trigger");
    add_if(alarm->get_requires_code(), e2m::kAlarmCode);
    add_if(alarm->get_requires_code_to_arm(), e2m::kAlarmCodeToArm);
    return described;
  };
  entry.report = [this, alarm](uint8_t id) {
    if (this->usable_())
      this->device_->set(id, static_cast<e2m::AlarmState>(alarm->get_state()));
  };
  entry.subscribe = [alarm, report = entry.report](uint8_t id) {
    alarm->add_on_state_callback([report, id](const auto &...) { report(id); });
    report(id);
  };
  entry.obey = [alarm](const e2m::Value &value) {
    const auto command = e2m::parse_alarm_command(std::get<std::string>(value));
    if (!command)
      return;
    const char *code = command->code.empty() ? nullptr : command->code.c_str();
    switch (command->action) {
      case e2m::AlarmAction::Disarm:
        return alarm->disarm(code);
      case e2m::AlarmAction::ArmHome:
        return alarm->arm_home(code);
      case e2m::AlarmAction::ArmAway:
        return alarm->arm_away(code);
      case e2m::AlarmAction::ArmNight:
        return alarm->arm_night(code);
      case e2m::AlarmAction::ArmVacation:
        return alarm->arm_vacation(code);
      case e2m::AlarmAction::ArmCustomBypass:
        return alarm->arm_custom_bypass(code);
      case e2m::AlarmAction::Trigger:
        return alarm->make_call().triggered().perform();
    }
  };
  this->entries_.push_back(std::move(entry));
}
#endif

/// For what ESPHome has no entity of
static e2m::Entity describe_own(e2m::EntityKind kind, const char *key, const char *name, const char *icon) {
  e2m::Entity described;
  described.kind = kind;
  described.key = key;
  described.name = name;
  described.icon = unless_empty(icon);
  return described;
}

e2m::Entity Notifier::describe(const char *key) const {
  return describe_own(e2m::EntityKind::Notify, key, this->name_, this->icon_);
}

void Espnow2MqttDevice::add(const char *key, Notifier *notifier) {
  Entry entry{};
  entry.describe = [key, notifier] { return notifier->describe(key); };
  entry.obey = [notifier](const e2m::Value &value) { notifier->show(std::get<std::string>(value)); };
  this->entries_.push_back(std::move(entry));
}

void Espnow2MqttDevice::add(const char *key, ActionEntity *action) {
  Entry entry{};
  entry.describe = [key, action] {
    // It has no name of its own: Home Assistant shows no entity for it
    e2m::Entity described = describe_own(e2m::EntityKind::Action, key, key, "");
    described.options = action->variables();
    return described;
  };
  entry.obey = [key, action](const e2m::Value &value) {
    const e2m::Result<e2m::ActionValues> values = e2m::parse_action_values(std::get<std::string>(value));
    // The bridge checks them too, so this is a bridge that got another description
    if (!values || !action->run(*values)) {
      ESP_LOGW(TAG, "The action '%s' got values that don't fit it, so it didn't run", key);
    }
  };
  this->entries_.push_back(std::move(entry));
}

e2m::Entity Presence::describe(const char *key) const {
  e2m::Entity described = describe_own(e2m::EntityKind::Presence, key, this->name_, this->icon_);
  described.range = e2m::Range{0, static_cast<float>(this->away_after_s_), 0};
  return described;
}

void Espnow2MqttDevice::add(const char *key, Presence *presence) {
  Entry entry{};
  entry.describe = [key, presence] { return presence->describe(key); };
  this->entries_.push_back(std::move(entry));
}

#ifdef USE_ESPNOW2MQTT_INFRARED
e2m::Entity Infrared::describe(const char *key) const {
  const bool sends = this->transmitter_ != nullptr;
  return describe_own(sends ? e2m::EntityKind::InfraredEmitter : e2m::EntityKind::InfraredReceiver, key, this->name_,
                      this->icon_);
}

void Infrared::send(const e2m::Signal &signal) {
  auto call = this->transmitter_->transmit();
  call.get_data()->set_carrier_frequency(signal.frequency);
  call.get_data()->set_data(signal.timings);
  call.perform();
}

bool Infrared::on_receive(remote_base::RemoteReceiveData data) {
  if (this->callback_) {
    const auto timings = data.get_raw_data();
    this->callback_({0, {timings.begin(), timings.end()}});
  }
  return false;  // others can use it, too
}

void Espnow2MqttDevice::add(const char *key, Infrared *infrared) {
  Entry entry{};
  entry.describe = [key, infrared] { return infrared->describe(key); };
  entry.subscribe = [this, infrared](uint8_t id) {
    infrared->add_on_signal_callback([this, id](const e2m::Signal &signal) {
      if (this->usable_() && this->device_->hear(id, signal))
        this->urgent_ = true;
    });
  };
  entry.obey = [infrared](const e2m::Value &value) {
    if (const auto signal = e2m::signal_of(value))
      infrared->send(*signal);
  };
  this->entries_.push_back(std::move(entry));
}
#endif

#ifdef USE_RADIO_FREQUENCY
void Espnow2MqttDevice::add(const char *key, radio_frequency::RadioFrequency *radio) {
  using namespace radio_frequency;
  static_assert(RADIO_FREQUENCY_MODULATION_OOK == static_cast<int>(e2m::Modulation::OnOff));
  Entry entry{};
  entry.entity = radio;
  entry.describe = [key, radio] {
    // Those of ESPHome do one of the two. One that does both can only send here
    const bool hears = !radio->get_supports_transmitter();
    e2m::Entity described =
        describe(hears ? e2m::EntityKind::RadioReceiver : e2m::EntityKind::RadioTransmitter, key, radio);
    const RadioFrequencyTraits &traits = radio->get_traits();
    // Whole kHz, because a float has no room for all of the Hz. Home Assistant refuses a frequency
    // that is outside, so the range is never smaller than that of the radio
    const uint32_t min = traits.get_frequency_min_hz() / 1000;
    const uint32_t max = traits.get_frequency_max_hz() / 1000 + (traits.get_frequency_max_hz() % 1000 != 0);
    if (min > 0 && max >= min)
      described.range = e2m::Range{static_cast<float>(min), static_cast<float>(max), 0};
    return described;
  };
  entry.subscribe = [this, radio](uint8_t id) {
    radio->add_on_receive_callback([this, id](remote_base::RemoteReceiveData data) {
      if (!this->usable_())
        return;
      const auto timings = data.get_raw_data();
      if (this->device_->hear_radio(id, {0, e2m::Modulation::OnOff, 1, {timings.begin(), timings.end()}}))
        this->urgent_ = true;
    });
  };
  entry.obey = [radio](const e2m::Value &value) {
    if (const auto signal = e2m::radio_signal_of(value)) {
      radio->make_call()
          .set_frequency(signal->frequency)
          .set_modulation(static_cast<RadioFrequencyModulation>(signal->modulation))
          .set_repeat_count(signal->times)
          .set_raw_timings(signal->timings)
          .perform();
    }
  };
  this->entries_.push_back(std::move(entry));
}
#endif

#ifdef USE_CAMERA
void Espnow2MqttDevice::add(const char *key, camera::Camera *camera) {
  this->photographers_.push_back(std::make_unique<Photographer>(this, camera));
  Photographer *photographer = this->photographers_.back().get();
  Entry entry{};
  entry.entity = camera;
  entry.describe = [key, camera] { return describe(e2m::EntityKind::Picture, key, camera); };
  entry.subscribe = [photographer](uint8_t id) {
    photographer->id = id;
    photographer->camera->add_listener(photographer);
  };
  this->entries_.push_back(std::move(entry));
}

void Espnow2MqttDevice::send_picture(camera::Camera *camera) {
  for (const auto &photographer : this->photographers_) {
    if (photographer->camera != camera)
      continue;
    if (camera->is_failed()) {
      ESP_LOGW(TAG, "The camera doesn't work, so there is no picture");
      return;
    }
    photographer->wanted = true;
    camera->request_image(camera::API_REQUESTER);
  }
}

void Espnow2MqttDevice::Photographer::on_camera_image(const std::shared_ptr<camera::CameraImage> &image) {
  if (!this->wanted || !image->was_requested_by(camera::API_REQUESTER) || !this->device->usable_())
    return;
  this->wanted = false;
  const size_t size = image->get_data_length();
  if (size > e2m::kMaxPicture) {
    ESP_LOGW(TAG, "The picture has %u KB, but only %u fit. Set a lower 'resolution' or a higher 'jpeg_quality'",
             static_cast<unsigned>(size / 1024), static_cast<unsigned>(e2m::kMaxPicture / 1024));
    return;
  }
  // The camera waits with its next picture until this one has left
  const std::shared_ptr<const uint8_t> data(image, image->get_data_buffer());
  if (this->device->device_->send_picture(this->id, data, size))
    ESP_LOGD(TAG, "Sending a picture of %u bytes", static_cast<unsigned>(size));
}
#endif

#ifdef USE_EVENT
void Espnow2MqttDevice::add(const char *key, event::Event *event) {
  Entry entry{};
  entry.entity = event;
  entry.describe = [key, event] {
    e2m::Entity described = describe(e2m::EntityKind::Event, key, event);
    for (const char *type : event->get_event_types())
      described.options.push_back(cut(type));
    return described;
  };
  auto fire = [this](uint8_t id, StringRef type) {
    if (this->usable_() && this->device_->fire(id, cut(view(type))))
      this->urgent_ = true;
  };
  entry.subscribe = [event, fire](uint8_t id) {
    event->add_on_event_callback([fire, id](StringRef type) { fire(id, type); });
    if (event->has_event())
      fire(id, event->get_last_event_type());
  };
  this->entries_.push_back(std::move(entry));
}
#endif

#ifdef USE_BUTTON
void Espnow2MqttDevice::add(const char *key, button::Button *button) {
  Entry entry{};
  entry.entity = button;
  entry.describe = [key, button] { return describe(e2m::EntityKind::Button, key, button); };
  entry.obey = [button](const e2m::Value &) { button->press(); };
  this->entries_.push_back(std::move(entry));
}
#endif

void Espnow2MqttDevice::add_watch(const char *path, Trigger<std::string> *on_value) {
  this->watches_.push_back({path, on_value, nullptr});
}

void Espnow2MqttDevice::add_watch(const char *path, StateListener *listener) {
  this->watches_.push_back({path, nullptr, listener});
}

bool Espnow2MqttDevice::find_optional_() {
  const uint32_t before = this->found_;
  for (size_t i = 0; i < this->optional_.size(); ++i) {
    // The value of a sensor that isn't there can be NaN, which is unknown, too
    if (!(this->found_ >> i & 1) && !std::holds_alternative<e2m::Unknown>(this->optional_[i].value()))
      this->found_ |= 1u << i;
  }
  return this->found_ != before;
}

void Espnow2MqttDevice::keep_found_() {
  this->found_preference_.save(&this->found_);
  global_preferences->sync();
}

#ifdef USE_SWITCH
void Espnow2MqttDevice::follow_switches_() {
#ifdef USE_DEEP_SLEEP
  if (this->sleep_switch_ != nullptr) {
    this->modes_.push_back({this->sleep_switch_, this->sleep_switch_->state});
    if (!this->sleep_switch_->state) {
      this->deep_sleep_->prevent_deep_sleep();
      this->deep_sleep_ = nullptr;
      this->sleep_when_delivered_ = false;
    }
  }
#endif
  if (this->relay_switch_ != nullptr) {
    this->modes_.push_back({this->relay_switch_, this->relay_switch_->state});
    this->relay_ = this->relay_switch_->state;
#ifdef USE_DEEP_SLEEP
    this->relay_ &= this->deep_sleep_ == nullptr;
#endif
  }
  for (const Mode &mode : this->modes_) {
    mode.control->add_on_state_callback([this](bool) {
      if (std::any_of(this->modes_.begin(), this->modes_.end(),
                      [](const Mode &each) { return each.control->state != each.at_start; })) {
        this->restart_at_ = millis() + SETTLE_MS;
      } else {
        this->restart_at_.reset();
      }
    });
  }
}
#endif

#ifdef USE_ESPNOW2MQTT_LOG
/// What a line of ESPHome's log says, without its level, its line number and the colors for a terminal:
/// "sht4x: No answer" for "\033[0;33m[W][sht4x:123]: No answer\033[0m". What ESPHome hides from a terminal, such
/// as a password, stays on the device.
static std::string plain_line(std::string_view line) {
  std::string plain;
  plain.reserve(line.size());
  static constexpr std::string_view HIDE = "\033[8m";
  static constexpr std::string_view SHOW = "\033[28m";
  for (size_t i = 0; i < line.size(); ++i) {
    if (line.substr(i, HIDE.size()) == HIDE) {
      plain += "(hidden)";
      const size_t end = line.find(SHOW, i);
      if (end == std::string_view::npos)
        break;
      i = end + SHOW.size() - 1;
      continue;
    }
    if (line[i] == '\033' && i + 1 < line.size() && line[i + 1] == '[') {
      i += 2;
      while (i < line.size() && (line[i] < '@' || line[i] > '~'))
        ++i;
      continue;
    }
    plain += line[i];
  }
  const size_t tag = plain.find("][");
  const size_t text = plain.find("]: ");
  if (plain.empty() || plain[0] != '[' || tag == std::string::npos || text == std::string::npos || tag > text)
    return plain;
  // After the tag come its line and, from another task, the name of the task
  std::string_view name = std::string_view(plain).substr(tag + 2, text - tag - 2);
  name = name.substr(0, name.find_first_of(":]"));
  return std::string(name) + ": " + plain.substr(text + 3);
}

void Espnow2MqttDevice::listen_to_log(bool send_warnings, bool live_log) {
  this->send_warnings_ = send_warnings;
  this->live_log_ = live_log;
  if (logger::global_logger == nullptr)
    return;
  logger::global_logger->add_log_callback(
      this, [](void *self, uint8_t level, const char *tag, const char *line, size_t size) {
        static_cast<Espnow2MqttDevice *>(self)->on_log_(level, line, size);
      });
}

// Warnings of ESPHome that nobody has to act on: a slow step, with a time that is new each time, and the end of
// a warning or an error
static bool is_noise(const std::string &text) {
  return text.find("took a long time for an operation") != std::string::npos ||
         text.find(" cleared Warning flag") != std::string::npos || text.find(" cleared Error flag") != std::string::npos;
}

void Espnow2MqttDevice::on_log_(uint8_t level, const char *line, size_t size) {
  const bool live = this->device_.has_value() && this->device_->live_log();
  const bool bad = level == ESPHOME_LOG_LEVEL_ERROR || level == ESPHOME_LOG_LEVEL_WARN;
  // Somebody who reads along gets all but the two most verbose levels
  if (level == 0 || level > ESPHOME_LOG_LEVEL_DEBUG || this->says_packets_ || !(live || (bad && this->send_warnings_)))
    return;
  std::string text = plain_line(std::string_view(line, size));
  if (!live && is_noise(text))
    return;
  e2m::LogLevel how_bad = level == ESPHOME_LOG_LEVEL_ERROR ? e2m::LogLevel::Error : e2m::LogLevel::Warning;
  if (!bad)
    how_bad = level == ESPHOME_LOG_LEVEL_DEBUG ? e2m::LogLevel::Debug : e2m::LogLevel::Info;
  if (this->device_.has_value()) {
    this->device_->log(how_bad, text);
  } else if (this->early_lines_.size() < e2m::kMaxLogLines) {
    this->early_lines_.push_back({how_bad, std::move(text)});
  }
}
#endif

void Espnow2MqttDevice::setup() {
#ifdef USE_SWITCH
  this->follow_switches_();
#endif

  uint32_t hash = fnv1_hash("espnow2mqtt_device optional");
  for (const Entry &entry : this->entries_) {
    if (entry.is_optional && this->optional_.size() < MAX_OPTIONAL) {
      this->optional_.push_back(entry);
      hash = fnv1_hash_extend(hash, entry.key);
    }
  }
  if (!this->optional_.empty()) {
    // Other optional entities have another hash, so a new firmware looks for all of them again
    this->found_preference_ = global_preferences->make_preference<uint32_t>(hash, true);
    if (!this->found_preference_.load(&this->found_))
      this->found_ = 0;
    if (this->found_ == 0) {
      this->start_at_ = millis() + FIND_MS;
      return;
    }
  }
  this->start_();
}

void Espnow2MqttDevice::start_() {
  this->start_at_.reset();
  if (this->find_optional_())
    this->keep_found_();
  std::erase_if(this->entries_, [this](const Entry &entry) {
    const auto at = std::find_if(this->optional_.begin(), this->optional_.end(),
                                 [&](const Entry &optional) { return optional.entity == entry.entity; });
    return at != this->optional_.end() && !(this->found_ >> (at - this->optional_.begin()) & 1);
  });

  e2m::DeviceOptions options;
  const StringRef &name = App.get_friendly_name().empty() ? App.get_name() : App.get_friendly_name();
  options.name = cut(view(name));
  options.model = ESPHOME_VARIANT;
  options.sw_version = cut(SW_VERSION);
  options.area = cut(this->area_);
  options.pairing_code = this->pairing_code_;
  options.expire_after_s = this->expire_after_s_;
  options.updates = this->updates_;
  options.accept_update_risk = true;  // the YAML has asked for it, on a chip where there is one
  options.relay = this->relay_;
  options.long_range = this->long_range_;
#ifdef USE_ESPNOW2MQTT_LOG
  options.live_log = this->live_log_ && this->stays_awake_();
#endif
  options.stays_awake = this->stays_awake_();
  this->device_.emplace(port(), std::move(options));
#ifdef USE_ESPNOW2MQTT_LOG
  this->device_->on_log([this](const char *text) {
    this->says_packets_ = true;
    ESP_LOGW(TAG, "%s", text);
    this->says_packets_ = false;
  });
  for (const e2m::LogLine &line : this->early_lines_)
    this->device_->log(line.level, line.text);
  this->early_lines_.clear();
#else
  this->device_->on_log([](const char *text) { ESP_LOGW(TAG, "%s", text); });
#endif

  for (const Entry &entry : this->entries_) {
    // add() counts from 1
    const uint8_t id = static_cast<uint8_t>(&entry - this->entries_.data() + 1);
    e2m::DeviceDriver::CommandHandler obey;
    if (entry.obey) {
      obey = [this, &entry, id](const e2m::Value &value) {
        entry.obey(value);
        this->changed_at_ = millis();
        // The entity may have refused, or have made something else of it
        if (entry.report)
          entry.report(id);
      };
    }
    this->device_->add(entry.describe(), std::move(obey));
  }
  if (this->scans_tags_) {
    e2m::Entity scanner;
    scanner.kind = e2m::EntityKind::Tag;
    scanner.key = "tag_scanner";
    scanner.name = "Tag scanner";
    this->tag_scanner_ = this->device_->add(std::move(scanner));
  }
  for (const Watch &watch : this->watches_) {
    this->device_->watch(watch.path, [this, &watch](const std::optional<std::string> &state) {
      if (watch.listener != nullptr) {
        watch.listener->on_state(state);
      } else {
        watch.on_value->trigger(state.value_or("unknown"));
      }
      this->changed_at_ = millis();
    });
  }
#ifdef USE_ESPNOW2MQTT_TIME
  this->device_->watch(e2m::kTimePath, [this](const std::optional<std::string> &epoch) {
    if (const auto seconds = parse_number<uint32_t>(epoch.value_or("")))
      this->time_->set_epoch_time(*seconds);
    this->changed_at_ = millis();
  });
#endif
  if (!this->device_->begin()) {
    this->mark_failed(LOG_STR("Can't start, see the log above"));
    return;
  }
  this->warn_without_bridge_();

  uint8_t id = 0;
  for (const Entry &entry : this->entries_) {
    ++id;
    if (entry.subscribe)
      entry.subscribe(id);
  }
  for (e2m::Call &call : this->early_calls_)
    this->call(std::move(call));
  this->early_calls_.clear();
  if (this->pairs_early_)
    this->device_->pair();
}

void Espnow2MqttDevice::loop() {
  const uint32_t started_ms = millis();
  if (this->start_at_) {
    if (this->find_optional_())
      this->start_at_ = started_ms + FIND_MORE_MS;
    if (static_cast<int32_t>(started_ms - *this->start_at_) < 0)
      return;
    if (this->found_ != 0)
      this->keep_found_();
    this->start_();
    if (this->is_failed())
      return;
  } else if (this->find_optional_()) {
    ESP_LOGI(TAG, "A new sensor, so the device restarts to tell Home Assistant about it");
    if (!this->forgets_found_)
      this->keep_found_();
    this->restart_at_ = started_ms + FIND_MORE_MS;
  } else if (this->forgets_found_ && !this->restart_at_ && !this->device_->pairing()) {
    ESP_LOGI(TAG, "The device restarts to find out again what is connected");
    this->restart_at_ = started_ms + SETTLE_MS;
  }
  if (this->restart_at_ && static_cast<int32_t>(started_ms - *this->restart_at_) >= 0) {
    this->restart_at_.reset();
    App.safe_reboot();
    return;
  }
#ifdef USE_DEEP_SLEEP
  if (const bool pairing = this->device_->pairing(); this->deep_sleep_ != nullptr && pairing != this->keeps_awake_) {
    this->keeps_awake_ = pairing;
    if (pairing) {
      this->deep_sleep_->prevent_deep_sleep();
    } else {
      this->deep_sleep_->allow_deep_sleep();
    }
  }
  // Until the readings are there, the radio would only cost energy
  if (this->sleep_when_delivered_ && !this->urgent_ && !this->device_->pairing() && !this->woken_by_change_() &&
      this->still_reading_())
    return;
#endif
  this->device_->loop();
  this->follow_connection_();
  // A device that searches waits only 40 ms on each channel for an answer through a relay
  this->high_freq_.set(this->relay_ || !this->device_->idle());
#ifdef USE_DEEP_SLEEP
  if (this->sleep_when_delivered_)
    this->maybe_sleep_(started_ms);
#endif
}

void Espnow2MqttDevice::warn_without_bridge_() {
  if (!this->stays_awake_())
    return;
  // Its line in the log is no reason for a packet either
  this->says_packets_ = true;
  this->status_set_warning(LOG_STR("no bridge answers"));
  this->says_packets_ = false;
}

void Espnow2MqttDevice::follow_connection_() {
  if (this->device_->connected() == this->connected_)
    return;
  this->connected_ = !this->connected_;
  if (this->connected_) {
    this->status_clear_warning();
  } else {
    this->warn_without_bridge_();
  }
  Trigger<> *trigger = this->connected_ ? this->on_connect_ : this->on_disconnect_;
  if (trigger == nullptr)
    return;
  trigger->trigger();
  this->changed_at_ = millis();
}

#ifdef USE_DEEP_SLEEP
bool Espnow2MqttDevice::still_reading_() const {
#ifdef USE_CAMERA
  if (std::any_of(this->photographers_.begin(), this->photographers_.end(),
                  [](const auto &photographer) { return photographer->wanted; }))
    return true;
#endif
  return std::any_of(this->entries_.begin(), this->entries_.end(),
                     [](const Entry &entry) { return entry.is_reading && !entry.entity->has_state(); });
}

bool Espnow2MqttDevice::woken_by_change_() const {
  return this->device_->wake_reason() == e2m::WakeReason::Pin &&
         std::any_of(this->entries_.begin(), this->entries_.end(),
                     [](const Entry &entry) { return entry.can_wake && entry.entity->has_state(); });
}

void Espnow2MqttDevice::maybe_sleep_(uint32_t started_ms) {
  if (this->asked_to_sleep_ || this->still_reading_())
    return;
  const bool done = this->device_->finish();
  // The start of the radio and the way to the bridge count too, so that the radio isn't on for longer
  if (!this->sending_ && (!done || !this->changed_at_))
    this->changed_at_ = started_ms;
  this->sending_ = !done;
  if (!done || millis() - *this->changed_at_ < SETTLE_MS)
    return;
  this->asked_to_sleep_ = true;
  this->deep_sleep_->begin_sleep();  // waits for deep_sleep.allow by itself
}
#endif

bool Espnow2MqttDevice::teardown() {
  if (!this->usable_())
    return true;
  this->device_->loop();
  return this->device_->finish();
}

void Espnow2MqttDevice::on_powerdown() {
  if (!this->usable_())
    return;
#ifdef USE_DEEP_SLEEP
  if (this->deep_sleep_ != nullptr)
    this->sleep_less_();
#endif
  this->device_->suspend();
}

#ifdef USE_DEEP_SLEEP
void Espnow2MqttDevice::sleep_less_() {
  const uint32_t ms = this->device_->sleep_ms(this->sleep_duration_ms_);
  if (ms == this->sleep_duration_ms_)
    return;
  ESP_LOGW(TAG, "Not everything arrived, so the device wakes again in %u min", static_cast<unsigned>(ms / 60000));
  this->deep_sleep_->set_sleep_duration(ms);
}
#endif

void Espnow2MqttDevice::call(e2m::Call call) {
  if (!this->device_.has_value()) {
    this->early_calls_.push_back(std::move(call));
  } else if (this->usable_() && this->device_->call(call)) {
    this->urgent_ = true;
  }
}

void Espnow2MqttDevice::pair() {
  if (!this->device_.has_value()) {
    this->pairs_early_ = true;
    return;
  }
  if (!this->usable_())
    return;
  // Whoever pairs it again may have connected something else. After the pairing, it restarts to look for that
  if (!this->optional_.empty()) {
    const uint32_t none = 0;
    this->found_preference_.save(&none);
    global_preferences->sync();
    this->forgets_found_ = true;
  }
  this->device_->pair();
}

void Espnow2MqttDevice::tag_scanned(const std::string &tag) {
  if (this->usable_() && this->device_->scan(this->tag_scanner_, tag))
    this->urgent_ = true;
}

void Espnow2MqttDevice::dump_config() {
  ESP_LOGCONFIG(TAG, "espnow2mqtt device:");
  ESP_LOGCONFIG(TAG, "  Paired: %s", YESNO(this->device_.has_value() && this->device_->paired()));
  ESP_LOGCONFIG(TAG, "  Relay: %s", YESNO(this->relay_));
  ESP_LOGCONFIG(TAG, "  Long Range mode: %s", YESNO(this->long_range_));
  ESP_LOGCONFIG(TAG, "  Entities: %u", static_cast<unsigned>(this->entries_.size()));
}

}  // namespace esphome::espnow2mqtt_device

#endif  // USE_ESP32 || USE_ESP8266 || USE_HOST
