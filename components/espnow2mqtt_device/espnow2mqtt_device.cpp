#include "espnow2mqtt_device.h"

#if defined(USE_ESP32) || defined(USE_ESP8266)

#include <algorithm>
#include <cmath>
#include <string_view>

#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"
#include "esphome/core/preferences.h"
#include "esphome/core/progmem.h"

namespace esphome::espnow2mqtt_device {

ESPHOME_LOG_TAG(TAG, "espnow2mqtt_device");

/// A command can start something that publishes its result a moment later
static constexpr uint32_t SETTLE_MS = 50;

#ifdef ESPHOME_PROJECT_VERSION
static constexpr const char *SW_VERSION = ESPHOME_PROJECT_VERSION;
#else
static constexpr const char *SW_VERSION = ESPHOME_VERSION;
#endif

#ifdef USE_ESP8266
/// ESPHome uses the flash sector and the RTC memory that the library would take, so this keeps the
/// device's data in ESPHome's preferences.
class PreferencesPort final : public e2m::Esp8266Port {
 public:
  // Before every other component's, because a preference is found by the order in which they are
  // made. So another change in the YAML doesn't lose the pairing.
  PreferencesPort()
      : flash_(global_preferences->make_preference<e2m::DeviceFlash>(PREFERENCES_KEY, true)),
        rtc_(global_preferences->make_preference<e2m::DeviceRtc>(PREFERENCES_KEY, false)) {}

  std::optional<e2m::DeviceFlash> load() override {
    e2m::DeviceFlash flash;
    if (!this->flash_.load(&flash))
      return e2m::DeviceFlash{};
    return flash;
  }
  bool save(const e2m::DeviceFlash &flash) override { return this->flash_.save(&flash) && global_preferences->sync(); }

  e2m::DeviceRtc take_rtc() override {
    e2m::DeviceRtc rtc;
    const e2m::DeviceRtc none{};
    if (!this->rtc_.load(&rtc) || !this->rtc_.save(&none))
      return none;
    return rtc;
  }
  void keep_rtc(const e2m::DeviceRtc &rtc) override { this->rtc_.save(&rtc); }

 protected:
  static constexpr uint32_t PREFERENCES_KEY = 0xE2D10001;
  ESPPreferenceObject flash_;
  ESPPreferenceObject rtc_;
};

static e2m::DevicePort &port() {
  static PreferencesPort port;
  return port;
}
Espnow2MqttDevice::Espnow2MqttDevice() { port(); }
#else
static e2m::DevicePort &port() { return e2m::esp32_port(); }
#endif

static std::string_view view(const StringRef &text) { return {text.c_str(), text.size()}; }

/// As much of a text as a packet can take, without half a character at the end
static std::string cut(std::string_view text) {
  size_t size = std::min(text.size(), e2m::kMaxString);
  while (size < text.size() && size > 0 && (static_cast<uint8_t>(text[size]) & 0xC0) == 0x80)
    --size;
  return std::string(text.substr(0, size));
}

static std::optional<std::string> unless_empty(std::string_view text) {
  if (text.empty())
    return std::nullopt;
  return cut(text);
}

static e2m::Entity describe(e2m::EntityKind kind, const char *key, const EntityBase *entity) {
  e2m::Entity described;
  described.kind = kind;
  described.key = key;
  char name[ENTITY_NAME_BUF_SIZE];
  described.name = cut({name, entity->write_name_to(name, sizeof name)});
  char device_class[MAX_DEVICE_CLASS_LENGTH];
  described.device_class = unless_empty(entity->get_device_class_to(device_class));
  char icon[MAX_ICON_LENGTH];
  described.icon = unless_empty(entity->get_icon_to(icon));
  switch (entity->get_entity_category()) {
    case ENTITY_CATEGORY_CONFIG:
      described.entity_category = "config";
      break;
    case ENTITY_CATEGORY_DIAGNOSTIC:
      described.entity_category = "diagnostic";
      break;
    default:
      break;
  }
  return described;
}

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
#ifdef USE_SELECT
static e2m::Value value_of(select::Select *select) {
  const auto index = select->active_index();
  return index.has_value() ? e2m::Value(e2m::EnumIndex{static_cast<uint8_t>(*index)}) : e2m::Value();
}
#endif

/// Adds what is the same for every entity that has a state.
template<typename E> void Espnow2MqttDevice::add_stateful_(const char *key, E *entity, Entry entry) {
  entry.entity = entity;
  entry.report = [this, entity](uint8_t id) {
    if (this->usable_())
      this->device_->set(id, entity->has_state() ? value_of(entity) : e2m::Value());
  };
  entry.subscribe = [entity, report = entry.report](uint8_t id) {
    entity->add_on_state_callback([report, id](const auto &) { report(id); });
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
  entry.describe = [key, a_switch] { return describe(e2m::EntityKind::Switch, key, a_switch); };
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
      described.options.emplace_back(option);
    return described;
  };
  entry.obey = [select](const e2m::Value &value) {
    select->make_call().set_index(std::get<e2m::EnumIndex>(value).index).perform();
  };
  this->add_stateful_(key, select, std::move(entry));
}
#endif

#ifdef USE_EVENT
void Espnow2MqttDevice::add(const char *key, event::Event *event) {
  Entry entry{};
  entry.entity = event;
  entry.describe = [key, event] {
    e2m::Entity described = describe(e2m::EntityKind::Event, key, event);
    for (const char *type : event->get_event_types())
      described.options.emplace_back(type);
    return described;
  };
  auto fire = [this](uint8_t id, StringRef type) {
    if (this->usable_() && this->device_->fire(id, view(type)))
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
  this->watches_.push_back({path, on_value});
}

void Espnow2MqttDevice::setup() {
  e2m::DeviceOptions options;
  const StringRef &name = App.get_friendly_name().empty() ? App.get_name() : App.get_friendly_name();
  options.name = cut(view(name));
  options.model = ESPHOME_VARIANT;
  options.sw_version = cut(SW_VERSION);
  options.pairing_code = this->pairing_code_;
  options.expire_after_s = this->expire_after_s_;
  options.updates = this->updates_;
  options.relay = this->relay_;
#ifdef USE_DEEP_SLEEP
  options.stays_awake = this->deep_sleep_ == nullptr;
#else
  options.stays_awake = true;
#endif
  this->device_.emplace(port(), std::move(options));
  this->device_->on_log([](const char *text) { ESP_LOGW(TAG, "%s", text); });

  for (const Entry &entry : this->entries_) {
    // add() counts from 1
    const uint8_t id = static_cast<uint8_t>(&entry - this->entries_.data() + 1);
    e2m::DeviceDriver::CommandHandler obey;
    if (entry.obey) {
      obey = [&entry, id](const e2m::Value &value) {
        entry.obey(value);
        // The entity may have refused, or have made something else of it
        if (entry.report)
          entry.report(id);
      };
    }
    this->device_->add(entry.describe(), std::move(obey));
  }
  for (const Watch &watch : this->watches_) {
    this->device_->watch(watch.path, [&watch](const std::optional<std::string> &state) {
      watch.on_value->trigger(state.value_or("unknown"));
    });
  }
  if (!this->device_->begin()) {
    this->mark_failed(LOG_STR("Can't start, see the log above"));
    return;
  }

  uint8_t id = 0;
  for (const Entry &entry : this->entries_) {
    ++id;
    if (entry.subscribe)
      entry.subscribe(id);
  }
  for (e2m::Call &call : this->early_calls_)
    this->call(std::move(call));
  this->early_calls_.clear();
}

void Espnow2MqttDevice::loop() {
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
  if (this->sleep_when_delivered_ && !this->urgent_ && !this->device_->pairing() && this->still_reading_())
    return;
#endif
  this->device_->loop();
  // A device that searches waits only 40 ms on each channel for an answer through a relay
  this->high_freq_.set(this->relay_ || !this->device_->idle());
#ifdef USE_DEEP_SLEEP
  if (this->sleep_when_delivered_)
    this->maybe_sleep_();
#endif
}

#ifdef USE_DEEP_SLEEP
bool Espnow2MqttDevice::still_reading_() const {
  return std::any_of(this->entries_.begin(), this->entries_.end(),
                     [](const Entry &entry) { return entry.is_reading && !entry.entity->has_state(); });
}

void Espnow2MqttDevice::maybe_sleep_() {
  if (this->asked_to_sleep_ || this->still_reading_())
    return;
  if (!this->device_->finish()) {
    this->done_since_.reset();
    return;
  }
  const uint32_t now = millis();
  if (!this->done_since_)
    this->done_since_ = now;
  if (now - *this->done_since_ < SETTLE_MS)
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
  if (this->usable_())
    this->device_->suspend();
}

void Espnow2MqttDevice::call(e2m::Call call) {
  if (!this->device_.has_value()) {
    this->early_calls_.push_back(std::move(call));
  } else if (this->usable_() && this->device_->call(call)) {
    this->urgent_ = true;
  }
}

void Espnow2MqttDevice::pair() {
  if (this->usable_())
    this->device_->pair();
}

void Espnow2MqttDevice::dump_config() {
  ESP_LOGCONFIG(TAG, "espnow2mqtt device:");
  ESP_LOGCONFIG(TAG, "  Paired: %s", YESNO(this->device_->paired()));
  ESP_LOGCONFIG(TAG, "  Relay: %s", YESNO(this->relay_));
  ESP_LOGCONFIG(TAG, "  Entities: %u", static_cast<unsigned>(this->entries_.size()));
}

}  // namespace esphome::espnow2mqtt_device

#endif  // USE_ESP32 || USE_ESP8266
