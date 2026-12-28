// What the component uses of ESPHome. It behaves as in ESPHome 2026.12.2 where the component
// depends on it. The other headers in this folder only lead here.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#define USE_SENSOR
#define USE_BINARY_SENSOR
#define USE_SWITCH
#define USE_NUMBER
#define USE_EVENT
#define USE_CAMERA
#define USE_DEEP_SLEEP
#define USE_LOGGER
#define USE_ESPNOW2MQTT_LOG
#define ESPHOME_VARIANT "ESP32"
#define ESPHOME_VERSION "2026.12.2"

#define ESPHOME_LOG_TAG(name, text) [[maybe_unused]] static constexpr const char *name = text
#define ESPHOME_LOG_LEVEL_ERROR 1
#define ESPHOME_LOG_LEVEL_WARN 2
#define ESPHOME_LOG_LEVEL_DEBUG 5
#define ESP_LOGW(tag, ...) esphome::warn(tag, __VA_ARGS__)
#define ESP_LOGI(tag, ...) esphome::log(__VA_ARGS__)
#define ESP_LOGD(tag, ...) esphome::log(__VA_ARGS__)
#define ESP_LOGCONFIG(tag, ...) esphome::log(__VA_ARGS__)
#define LOG_STR(text) text
#define YESNO(value) ((value) ? "YES" : "NO")

namespace esphome {

/// Each line of the log since the start
inline std::vector<std::string> logged;
[[gnu::format(printf, 1, 2)]] void log(const char *format, ...);

/// A warning, which also goes to those who listen to the logger
[[gnu::format(printf, 2, 3)]] void warn(const char *tag, const char *format, ...);

namespace logger {

class Logger {
 public:
  using Listener = void (*)(void *, uint8_t, const char *, const char *, size_t);
  void add_log_callback(void *instance, Listener listener) { this->listeners_.emplace_back(instance, listener); }
  /// A line as ESPHome writes it, with the color for a terminal
  void write(uint8_t level, const char *tag, const std::string &text) {
    static constexpr const char *LEVELS[] = {"", "1m[E]", "3m[W]", "2m[I]", "5m[C]", "6m[D]", "7m[V]", "8m[VV]"};
    const std::string line = std::string("\033[0;3") + LEVELS[level] + "[" + tag + ":123]: " + text + "\033[0m";
    for (const auto &[instance, listener] : this->listeners_)
      listener(instance, level, tag, line.c_str(), line.size());
  }

 protected:
  std::vector<std::pair<void *, Listener>> listeners_;
};

inline Logger *global_logger = nullptr;

}  // namespace logger

/// The time since the start of the chip
uint32_t millis();

using std::clamp;  // ESPHome has one of its own

class StringRef {
 public:
  StringRef() = default;
  StringRef(const char *text) : text_(text) {}
  StringRef(const std::string &text) : text_(text) {}
  const char *c_str() const { return this->text_.c_str(); }
  size_t size() const { return this->text_.size(); }
  bool empty() const { return this->text_.empty(); }

 protected:
  std::string text_;
};

using ProgmemStr = const char *;
inline std::string progmem_string(ProgmemStr text) { return text; }

namespace setup_priority {
constexpr float LATE = -100;
}

class Component {
 public:
  virtual ~Component() = default;
  virtual void setup() {}
  virtual void loop() {}
  virtual void dump_config() {}
  virtual float get_setup_priority() const { return 0; }
  virtual bool teardown() { return true; }
  virtual void on_powerdown() {}
  void mark_failed(const char *) { this->failed_ = true; }
  bool is_failed() const { return this->failed_; }
  void status_set_warning(const char *) { this->warns = true; }
  void status_clear_warning() { this->warns = false; }
  bool warns{false};  // a status LED blinks

  /// ESPHome's scheduler calls these. A new one with the same name replaces the old one
  void set_timeout(const std::string &name, uint32_t after_ms, std::function<void()> &&callback) {
    this->timeouts_[name] = {millis() + after_ms, std::move(callback)};
  }
  bool cancel_timeout(const std::string &name) { return this->timeouts_.erase(name) > 0; }
  void run_timeouts() {
    for (auto at = this->timeouts_.begin(); at != this->timeouts_.end(); ++at) {
      if (at->second.first > millis())
        continue;
      const auto callback = std::move(at->second.second);
      this->timeouts_.erase(at);
      return callback();
    }
  }

 protected:
  bool failed_{false};
  std::map<std::string, std::pair<uint32_t, std::function<void()>>> timeouts_;
};

class Application {
 public:
  const StringRef &get_name() const { return this->name; }
  const StringRef &get_friendly_name() const { return this->friendly_name; }
  void safe_reboot() { this->restarts = true; }
  StringRef name{"node"}, friendly_name{"Node"};
  bool restarts{false};
};
inline Application App;

/// The chip keeps them while it is off
inline std::map<uint32_t, uint32_t> saved_preferences;

class ESPPreferenceObject {
 public:
  ESPPreferenceObject() = default;
  explicit ESPPreferenceObject(uint32_t key) : key_(key) {}
  bool save(const uint32_t *value) {
    saved_preferences[this->key_] = *value;
    return true;
  }
  bool load(uint32_t *value) {
    const auto at = saved_preferences.find(this->key_);
    if (at == saved_preferences.end())
      return false;
    *value = at->second;
    return true;
  }

 protected:
  uint32_t key_{0};
};
struct Preferences {
  template<typename T> ESPPreferenceObject make_preference(uint32_t key, bool) { return ESPPreferenceObject(key); }
  bool sync() { return true; }
};
inline Preferences *global_preferences = new Preferences;

inline uint32_t fnv1_hash_extend(uint32_t hash, const char *text) {
  for (; *text; ++text)
    hash = (hash * 16777619) ^ static_cast<uint8_t>(*text);
  return hash;
}
inline uint32_t fnv1_hash(const char *text) { return fnv1_hash_extend(2166136261, text); }

class HighFrequencyLoopRequester {
 public:
  void set(bool) {}
};

// Automations

template<typename... Ts> class Trigger {
 public:
  void trigger(const Ts &...x) {
    if (this->on_trigger)
      this->on_trigger(x...);
  }
  void stop_action() {}
  std::function<void(const Ts &...)> on_trigger;
};
template<typename... Ts> class Action {
 public:
  virtual ~Action() = default;
  virtual void play(const Ts &...x) = 0;
};
template<typename... Ts> class Condition {
 public:
  virtual ~Condition() = default;
  virtual bool check(const Ts &...x) = 0;
};
template<typename T> class Parented {
 public:
  void set_parent(T *parent) { this->parent_ = parent; }

 protected:
  T *parent_{nullptr};
};
template<typename T, typename... Ts> class TemplatableValue {
 public:
  TemplatableValue() = default;
  /// A fixed value, or code that works it out
  template<typename V> TemplatableValue(V value) {
    if constexpr (std::is_invocable_v<V, Ts...>) {
      this->get_ = [value](const Ts &...x) { return T(value(x...)); };
    } else {
      this->get_ = [fixed = T(std::move(value))](const Ts &...) { return fixed; };
    }
  }
  T value(const Ts &...x) const { return this->get_ ? this->get_(x...) : T{}; }

 protected:
  std::function<T(const Ts &...)> get_;
};
#define TEMPLATABLE_VALUE(type, name) \
 protected: \
  TemplatableValue<type, Ts...> name##_{}; \
\
 public: \
  void set_##name(type value) { this->name##_ = std::move(value); }

// Instead of ArduinoJson: what an action builds for its data
struct JsonNode {
  char kind{'v'};  // a value, an object or a list
  std::string text{"null"};
  std::vector<std::pair<std::string, std::shared_ptr<JsonNode>>> parts;

  static std::string quote(const std::string &text) {
    std::string json = "\"";
    for (const char c : text) {
      if (c == '"' || c == '\\')
        json += '\\';
      json += c;
    }
    return json + '"';
  }
  std::string str() const {
    if (this->kind == 'v')
      return this->text;
    std::string json;
    for (const auto &[key, part] : this->parts)
      json += (json.empty() ? "" : ",") + (this->kind == 'o' ? quote(key) + ":" : "") + part->str();
    return this->kind == 'o' ? "{" + json + "}" : "[" + json + "]";
  }
  JsonNode *add(const std::string &key = "") {
    this->parts.emplace_back(key, std::make_shared<JsonNode>());
    return this->parts.back().second.get();
  }
};
struct JsonRaw {
  const char *json;
};
inline JsonRaw serialized(const char *json) { return {json}; }
struct JsonObject {
  static constexpr char KIND = 'o';
  struct Member {
    JsonNode *node;
    void operator=(JsonRaw raw) { this->node->text = raw.json; }
    void operator=(bool value) { this->node->text = value ? "true" : "false"; }
    void operator=(const char *text) { this->node->text = JsonNode::quote(text); }
    void operator=(const std::string &text) { this->node->text = JsonNode::quote(text); }
    template<typename T> requires std::is_arithmetic_v<T> void operator=(T number) {
      char text[32];
      snprintf(text, sizeof(text), "%g", static_cast<double>(number));
      this->node->text = text;
    }
    template<typename T> T to() {
      this->node->kind = T::KIND;
      return T{this->node};
    }
  };
  JsonNode *node;
  Member operator[](const char *key) { return {this->node->add(key)}; }
};
struct JsonArray {
  static constexpr char KIND = 'a';
  JsonNode *node;
  template<typename T> T add() {
    JsonNode *item = this->node->add();
    item->kind = T::KIND;
    return T{item};
  }
};
namespace json {
inline std::string build_json(const std::function<void(JsonObject)> &fill) {
  JsonNode root;
  root.kind = JsonObject::KIND;
  fill(JsonObject{&root});
  return root.str();
}
}  // namespace json

// Entities

constexpr size_t ENTITY_NAME_BUF_SIZE = 121;
constexpr size_t MAX_DEVICE_CLASS_LENGTH = 48;
constexpr size_t MAX_ICON_LENGTH = 64;
enum EntityCategory : uint8_t { ENTITY_CATEGORY_NONE, ENTITY_CATEGORY_CONFIG, ENTITY_CATEGORY_DIAGNOSTIC };

class EntityBase {
 public:
  std::string name{"Entity"}, device_class, icon;
  EntityCategory category{ENTITY_CATEGORY_NONE};

  size_t write_name_to(char *to, size_t size) const {
    const size_t length = std::min(this->name.size(), size - 1);
    std::memcpy(to, this->name.data(), length);
    to[length] = 0;
    return length;
  }
  const char *get_device_class_to(char (&)[MAX_DEVICE_CLASS_LENGTH]) const { return this->device_class.c_str(); }
  const char *get_icon_to(char (&)[MAX_ICON_LENGTH]) const { return this->icon.c_str(); }
  EntityCategory get_entity_category() const { return this->category; }
  bool is_disabled_by_default() const { return false; }
  bool has_state() const { return this->has_state_; }

 protected:
  bool has_state_{false};
};

template<typename T> class StatefulEntity : public EntityBase {
 public:
  T state{};
  void publish_state(T value) {
    this->has_state_ = true;
    this->state = value;
    for (const auto &callback : this->callbacks_)
      callback(value);
  }
  void add_on_state_callback(std::function<void(const T &)> &&callback) {
    this->callbacks_.push_back(std::move(callback));
  }

 protected:
  std::vector<std::function<void(const T &)>> callbacks_;
};

namespace sensor {
enum StateClass : uint8_t { STATE_CLASS_NONE, STATE_CLASS_MEASUREMENT };
inline const char *state_class_to_string(StateClass) { return "measurement"; }
class Sensor : public StatefulEntity<float> {
 public:
  int8_t accuracy_decimals{1};
  std::string unit;
  StateClass state_class{STATE_CLASS_NONE};
  int8_t get_accuracy_decimals() const { return this->accuracy_decimals; }
  StringRef get_unit_of_measurement_ref() const { return this->unit; }
  StateClass get_state_class() const { return this->state_class; }
};
}  // namespace sensor

namespace binary_sensor {
class BinarySensor : public StatefulEntity<bool> {
 public:
  void publish_state(bool value) {
    if (this->has_state_ && this->state == value)
      return;
    // As in ESPHome, unless the YAML has trigger_on_initial_state
    const bool is_first = !this->has_state_;
    const std::optional<bool> before = is_first ? std::nullopt : std::optional<bool>(this->state);
    this->has_state_ = true;
    this->state = value;
    for (const auto &callback : this->full_callbacks_)
      callback(before, value);
    if (!is_first)
      StatefulEntity::publish_state(value);
  }
  void add_full_state_callback(std::function<void(std::optional<bool>, std::optional<bool>)> &&callback) {
    this->full_callbacks_.push_back(std::move(callback));
  }

 protected:
  std::vector<std::function<void(std::optional<bool>, std::optional<bool>)>> full_callbacks_;
};
}  // namespace binary_sensor

namespace switch_ {
class Switch : public StatefulEntity<bool> {
 public:
  bool assumed_state() { return false; }
  /// A real one decides what it does with a command
  std::function<void(bool)> write_state = [this](bool on) { this->publish_state(on); };
  void control(bool on) { this->write_state(on); }
};
}  // namespace switch_

namespace number {
enum NumberMode : uint8_t { NUMBER_MODE_AUTO, NUMBER_MODE_BOX, NUMBER_MODE_SLIDER };
struct Traits {
  float min{0}, max{100}, step{1};
  float get_min_value() const { return this->min; }
  float get_max_value() const { return this->max; }
  NumberMode get_mode() const { return NUMBER_MODE_AUTO; }
  float get_step() const { return this->step; }
};
class Number;
class NumberCall {
 public:
  explicit NumberCall(Number *parent) : parent_(parent) {}
  NumberCall &set_value(float value) {
    this->value_ = value;
    return *this;
  }
  void perform();

 protected:
  Number *parent_;
  float value_{NAN};
};
class Number : public StatefulEntity<float> {
 public:
  Traits traits;
  StringRef get_unit_of_measurement_ref() const { return {}; }
  NumberCall make_call() { return NumberCall(this); }
};
/// ESPHome refuses a value out of the range, and says nothing to who asked for it
inline void NumberCall::perform() {
  if (this->value_ >= this->parent_->traits.min && this->value_ <= this->parent_->traits.max)
    this->parent_->publish_state(this->value_);
}
}  // namespace number

namespace event {
class Event : public EntityBase {
 public:
  std::vector<const char *> types;
  const std::vector<const char *> &get_event_types() const { return this->types; }
  bool has_event() const { return this->last_ != nullptr; }
  StringRef get_last_event_type() const { return this->last_; }
  void trigger(const char *type) {
    this->last_ = type;
    for (const auto &callback : this->callbacks_)
      callback(type);
  }
  void add_on_event_callback(std::function<void(StringRef)> &&callback) {
    this->callbacks_.push_back(std::move(callback));
  }

 protected:
  const char *last_{nullptr};
  std::vector<std::function<void(StringRef)>> callbacks_;
};
}  // namespace event

namespace camera {
enum CameraRequester : uint8_t { IDLE, API_REQUESTER };
class CameraImage {
 public:
  CameraImage(std::string data, uint8_t requesters) : data_(std::move(data)), requesters_(requesters) {}
  uint8_t *get_data_buffer() { return reinterpret_cast<uint8_t *>(this->data_.data()); }
  size_t get_data_length() { return this->data_.size(); }
  bool was_requested_by(CameraRequester requester) const { return this->requesters_ & (1 << requester); }

 protected:
  std::string data_;
  uint8_t requesters_;
};
class CameraListener {
 public:
  virtual void on_camera_image(const std::shared_ptr<CameraImage> &) {}
};
class Camera : public EntityBase, public Component {
 public:
  void add_listener(CameraListener *listener) { this->listener_ = listener; }
  void request_image(CameraRequester requester) { this->requesters_ |= 1 << requester; }
  bool asked() const { return this->requesters_ != 0; }
  /// The camera has only one buffer, so it takes no picture while somebody still uses the last one
  bool take(const std::string &data) {
    if (this->last_.use_count() > 1)
      return false;
    this->last_ = std::make_shared<CameraImage>(data, std::exchange(this->requesters_, 0));
    this->listener_->on_camera_image(this->last_);
    return true;
  }

 protected:
  CameraListener *listener_{nullptr};
  std::shared_ptr<CameraImage> last_;
  uint8_t requesters_{0};
};
}  // namespace camera

namespace deep_sleep {
/// Tears everything down before it sleeps, as ESPHome does. `run_duration` calls begin_sleep(), too.
class DeepSleepComponent : public Component {
 public:
  void begin_sleep(bool manual = false) {
    if (this->prevent && !manual) {
      this->waits_ = true;
      return;
    }
    this->sleeps = true;
  }
  void prevent_deep_sleep() { this->prevent = true; }
  void allow_deep_sleep() { this->prevent = false; }
  void set_sleep_duration(uint32_t time_ms) { this->duration_ms = time_ms; }
  void loop() override {
    if (this->waits_)
      this->begin_sleep();
  }

  bool prevent{false};
  bool sleeps{false};
  std::optional<uint32_t> duration_ms;  // if it isn't that of the YAML

 protected:
  bool waits_{false};
};
}  // namespace deep_sleep

}  // namespace esphome
