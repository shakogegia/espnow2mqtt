#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "espnow2mqtt/alarm.h"
#include "espnow2mqtt/description.h"
#include "espnow2mqtt/device.h"
#include "espnow2mqtt/firmware.h"
#include "espnow2mqtt/infrared.h"
#include "espnow2mqtt/radio.h"
#include "espnow2mqtt/payloads.h"
#include "espnow2mqtt/protocol.h"
#include "espnow2mqtt/report.h"
#include "espnow2mqtt/wake_pins.h"

namespace e2m {

// How long a device on mains power stops to look for a bridge after answers with a wrong
// pairing code. The time doubles, until the device restarts or its user calls pair().
constexpr uint32_t kFirstPairWaitMs = 30 * 1000;
constexpr uint32_t kLongestPairWaitMs = 60 * 60 * 1000;

// Reset is any start that isn't a wake from deep sleep, and Pin is any wake that
// isn't the timer's.
enum class WakeReason : uint8_t { Reset, Timer, Pin };

enum class Pull : uint8_t { None, Up, Down };

// Wakes the device when the level of the pin changes. A button that is held or
// a door that stays open doesn't wake it again and again.
struct WakePin {
  uint8_t gpio = 0;
  Pull pull = Pull::None;
  // The level that you reported, if you did. A change after that then wakes the
  // device at once. Without it, a change before the sleep goes unnoticed.
  std::optional<bool> reported{};
};

// Most chips take several pins. An ESP32, S2 or S3 can't combine all levels:
// docs/arduino.md says which. The first pins of the list go first there.
struct Sleep {
  uint64_t ms = 0;  // 0 for no limit
  std::vector<WakePin> pins{};
};

// A frame that arrived, and the MAC address of the radio that sent it.
struct HeardFrame {
  Mac from;
  Bytes bytes;
  std::optional<int8_t> rssi{};  // in dBm, if the chip measures it
};

// What DeviceDriver needs from the chip. esp32_device.h and esp8266_device.h have
// the real ones, and the host tests simulate one that loses power at any call.
class DevicePort {
 public:
  virtual Mac mac() = 0;
  virtual uint64_t now_ms() = 0;
  virtual WakeReason wake_reason() = 0;
  // Why the chip started, if wake_reason() is Reset. The bridge passes it on to Home Assistant.
  virtual StartReason start_reason() { return StartReason::None; }
  // The pins that ended the deep sleep, with the level that did it.
  virtual PinLevels wake_pins() { return {}; }

  // What keep_rtc() stored before the deep sleep, or anything after a reset.
  // It is gone from the RTC memory before this returns, so nothing can use it
  // a second time.
  virtual DeviceRtc take_rtc() = 0;
  virtual void keep_rtc(const DeviceRtc& rtc) = 0;
  // False if the chip has no memory for that.
  virtual bool has_rtc() { return true; }

  // A new device has DeviceFlash{}. nullopt if the flash can't be read.
  virtual std::optional<DeviceFlash> load() = 0;
  // True once a power loss can't undo it.
  virtual bool save(const DeviceFlash& flash) = 0;

  // hears_devices: receive() also returns what other devices send, for a relay.
  virtual bool start_radio(bool hears_devices) = 0;
  virtual void stop_radio() = 0;
  virtual void set_channel(uint8_t channel) = 0;
  virtual void send(const Frame& frame) = 0;
  // Sends with kLowPowerDbm from now on, or with full power again. start_radio() starts with
  // full power. A chip that can't do it has nothing to change here.
  virtual bool can_lower_power() { return false; }
  virtual void set_low_power(bool) {}
  virtual std::optional<HeardFrame> receive() = 0;  // the oldest frame that waits, if any
  virtual bool takes_long_frames() { return false; }  // more than kMaxFrame
  // Espressif's Long Range mode. A chip without it has nothing to change here. After
  // use_long_range(), which comes right after start_radio(), the radio hears both modes, and
  // send() uses it for the frames that say so.
  virtual bool has_long_range() { return false; }
  virtual void use_long_range() {}

  // A new firmware. A chip that can't update has nothing to change here.
  virtual bool can_update() { return false; }
  // Whether the old firmware is still there while the new one is on trial. Without it, a
  // firmware that doesn't work can only be repaired over USB.
  virtual bool keeps_old_firmware() { return true; }
  // store_firmware() gets it piece by piece, from offset 0 again after a failure.
  // With the last piece, it makes the chip start it after restart().
  virtual std::optional<UpdateProblem> store_firmware(const FirmwarePart&) {
    return UpdateProblem::NoRoom;
  }
  // Whether the radio takes frames in the meantime. If not, nobody sends any to it then.
  virtual bool hears_while_storing() { return true; }
  // True after the first start of a new firmware. Any restart before
  // keep_firmware() then brings the old one back.
  virtual bool firmware_on_trial() { return false; }
  virtual void keep_firmware() {}

  virtual void deep_sleep(const Sleep& sleep) = 0;
  virtual void restart() = 0;
  virtual void log(const char* text) = 0;

 protected:
  ~DevicePort() = default;
};

struct DeviceOptions {
  std::string name{};
  std::string model{};
  std::string sw_version{};
  // Where the device is, such as "Kitchen". Home Assistant puts the device there when it sees
  // it for the first time. With it, the device needs a bridge from 0.32.0 on
  std::string area{};
  std::string pairing_code{};   // such as 6 random digits, which the user enters to pair it; may be empty
  // Then its values become unavailable; 0 for never. A device that stays_awake repeats
  // the last value of a BinarySensor and a TextSensor before that, but not of a Sensor.
  uint16_t expire_after_s = 0;
  // The radio stays on, so commands and states arrive at once. For mains power.
  bool stays_awake = false;
  // Passes on the packets of devices that are too far from the bridge. Needs stays_awake.
  bool relay = false;
  // For a device that is far away. It sends in Espressif's Long Range mode, which reaches farther
  // and is much slower, if the bridge hears that: somebody has to turn it on for the bridge.
  // Else it uses the normal mode. An ESP8266 and an ESP32-C2 don't have it.
  bool long_range = false;
  // Lets the device get new firmware through the bridge. A constant that lives as
  // long as the program. Its version replaces sw_version.
  const Updates* updates = nullptr;
  // An ESP8266 takes updates only with this. It copies the new firmware over the old one, so
  // it needs a USB cable if the new one doesn't work, or if the power fails during the copy.
  bool accept_update_risk = false;
  // Adds a switch "Live log" with the key live_log. While it is on, the device sends every line
  // of log(), also info() and debug(), as it is written. It turns itself off after 10 minutes.
  // Needs stays_awake. Anybody who can read the MQTT broker can read these lines.
  bool live_log = false;
};

// Any number, text, bool, EnumIndex or AlarmState as a Value. NaN is an unknown value.
template <class T>
Value to_value(const T& value) {
  if constexpr (std::is_same_v<T, bool> || std::is_same_v<T, EnumIndex> ||
                std::is_same_v<T, Value> || std::is_same_v<T, Unknown> ||
                std::is_same_v<T, Attributes>) {
    return value;
  } else if constexpr (std::is_same_v<T, AlarmState>) {
    return EnumIndex{static_cast<uint8_t>(value)};
  } else if constexpr (std::is_arithmetic_v<T>) {
    if (std::is_integral_v<T> && static_cast<double>(value) >= INT32_MIN &&
        static_cast<double>(value) <= INT32_MAX) {
      return static_cast<int32_t>(value);
    }
    const float number = static_cast<float>(value);
    return std::isnan(number) ? Value() : Value(number);
  } else {
    return std::string(value);
  }
}

// A device: its entities, what to do on commands and states, and the whole
// protocol behind them. Call everything from one task.
//
// The functions that return a bool return false for something that can't be
// used, such as a value for an unknown entity. The log says why.
class DeviceDriver {
 public:
  using CommandHandler = std::function<void(const Value&)>;
  using StateHandler = std::function<void(const std::optional<std::string>&)>;
  using NoticeHandler = std::function<void(Notice)>;
  using LogHandler = std::function<void(const char*)>;

  DeviceDriver(DevicePort& port, DeviceOptions options);
  DeviceDriver(const DeviceDriver&) = delete;
  DeviceDriver& operator=(const DeviceDriver&) = delete;

  // Call it before begin(). Returns the entity's id for set(), fire() and scan().
  //
  // on_command gets the bool of a Switch, the float of a Number, the EnumIndex
  // of a Select, the text of a Text, a Date, a Time or a DateTime, or true for a Button. For an
  // InfraredEmitter, signal_of() has what to send, and for a RadioTransmitter, radio_signal_of().
  // For an AlarmPanel, it gets a text, and
  // parse_alarm_command() has the action and the code in it: check the code. For a Notify,
  // it gets the message, which can be longer than any other text. For an Action, it gets the
  // values as JSON, and parse_action_values() reads them. For a light and the other kinds with
  // attributes, it gets the Attributes that change. The driver then reports
  // that value as the new state, unless on_command calls set() with another one. A cover,
  // a valve, a lock, a robot or an alarm decides itself, so it reports nothing for them: call set().
  uint8_t add(Entity entity, CommandHandler on_command = {});

  // Gets the state of light.desk, or the attribute of light.desk#brightness,
  // now and after every change. nullopt if Home Assistant has none.
  bool watch(std::string path, StateHandler on_state);

  void on_notice(NoticeHandler on_notice) { on_notice_ = std::move(on_notice); }

  // Gets what went wrong and how the pairing goes, instead of ESP-IDF's log.
  // Arduino hides that log, so print it there.
  void on_log(LogHandler on_log) { on_log_ = std::move(on_log); }

  // Continues after deep sleep or boots. A device without a bridge then looks
  // for one: for a minute after a reset, or until it finds one if it stays_awake.
  bool begin();

  // Call it as often as possible, at least every 10 ms while !idle().
  void loop();

  // The newest value wins if the last one has not left yet. Attributes change only what
  // is in them. A value of NaN is unknown, and Unknown() makes all of them unknown.
  template <class T>
  bool set(uint8_t entity, const T& value) {
    return queue_value(entity, to_value(value));
  }
  // All attributes of a light and the like, as set() and the commands left them. In
  // on_command, the command is already in them. They are gone after deep sleep.
  const Attributes& attributes(uint8_t entity) const;

  bool fire(uint8_t event, std::string_view option);
  // For a Tag, with the id of a tag that was just read, at most 63 bytes.
  bool scan(uint8_t scanner, std::string_view tag);
  // For an InfraredReceiver, with what it has just heard.
  bool hear(uint8_t receiver, const Signal& signal);
  // The same for a RadioReceiver. Call it for all that the receiver hears: this leaves out noise,
  // and the repeats that a remote sends for one press. It returns false for what it leaves out.
  bool hear_radio(uint8_t receiver, const RadioSignal& signal);
  // For a Picture, with a whole JPEG file of up to 64 KB, which stays in memory until it has
  // left. False while the last one is still on its way.
  bool send_picture(uint8_t camera, std::shared_ptr<const uint8_t> data, size_t size);
  bool sending_picture() const { return session_ && session_->sending_picture(); }
  bool call(const Call& call);

  // A warning or an error for the owner, who reads it on the device's page in Home Assistant
  // without a cable. Up to 120 bytes of text, also before begin(). A device that sleeps sends
  // one more packet for it before it sleeps, but not for a line that it already said in its
  // last wake. A device that is always on says a line again after an hour at the earliest.
  void warn(std::string_view text) { log(LogLevel::Warning, text); }
  void error(std::string_view text) { log(LogLevel::Error, text); }
  // These two only leave while the switch "Live log" is on
  void info(std::string_view text) { log(LogLevel::Info, text); }
  void debug(std::string_view text) { log(LogLevel::Debug, text); }
  void log(LogLevel level, std::string_view text);
  // If somebody reads along, so that a line is worth its text
  bool live_log() const { return live_until_.has_value(); }

  // Looks for a bridge that permits joining, for a minute. An old pairing
  // stays until the new one works.
  void pair();

  bool paired() const { return session_ && session_->paired(); }
  // If the bridge answered the last packet. A device that stays_awake asks it at least once a
  // minute. Without Home Assistant or MQTT, the bridge still answers.
  bool connected() const { return session_ && session_->connected(); }
  bool pairing() const { return session_ && pairing_; }
  // If it sends in Long Range mode now, see DeviceOptions
  bool uses_long_range() const { return session_ && session_->uses_long_range(); }
  bool idle() const { return !session_ || session_->idle(); }
  WakeReason wake_reason() const { return port_.wake_reason(); }
  // True if this pin woke the device by going to this level. A short press is
  // over before the device can read its pin, but this still knows of it.
  bool woke_on(uint8_t gpio, bool level) const { return port_.wake_pins().has(gpio, level); }

  // Goes to deep sleep from loop(), once everything is delivered or given up
  // and the waiting commands are carried out. The device then starts again.
  // If a value didn't arrive, the time is shorter, see sleep_ms().
  void sleep(const Sleep& sleep);

  // The parts of sleep(), for a framework that enters deep sleep by itself.
  // Call finish() and loop() until finish() returns true. After suspend(), the
  // device does nothing more until the chip has slept or restarted.
  bool finish();
  void suspend();

  // How long to sleep instead of ms, if a value didn't arrive. It is a minute, then 2, 4, 8 and
  // so on until one does. A sleep without a time, 0, stays as it is. Call it before suspend().
  uint64_t sleep_ms(uint64_t ms) const;

 private:
  struct Watch {
    std::string path;
    StateHandler on_state;
    std::optional<StateValue> last;  // what on_state got
  };

  bool open_session(bool& woke, const std::optional<SigningKey>& update_key);
  bool queue_value(uint8_t entity, Value value);
  bool is_a(uint8_t id, EntityKind kind) const;
  void keep_repeating(ReportItem item);
  void repeat_values();
  bool expires(const Entity& entity) const;
  bool watch_all();
  bool start_radio();
  void carry_out(const DeviceEffects& effects);
  void obey(const ReportItem& command);
  void hand_out(const StateValue& state);
  void heed(Notice notice);
  void seek_bridge();
  void store(const FirmwarePart& part);
  void judge_firmware();
  bool accepted(const char* what, const Result<void>& result);
  void explain(Error error);
  void fail(const char* reason);
  void log(const char* text);

  DevicePort& port_;
  Description description_;
  std::string pairing_code_;
  bool stays_awake_;
  bool relay_;
  bool long_range_;
  std::vector<CommandHandler> on_command_;  // in the order of the entities
  std::vector<Attributes> attributes_;      // in the same order
  std::vector<Watch> watches_;
  std::map<uint8_t, RadioFilter> radio_filters_;  // by the id of the receiver
  std::vector<ReportItem> repeated_;  // the last values, to report them again
  uint64_t repeat_at_ = 0;
  uint64_t repeat_expiring_at_ = 0;
  NoticeHandler on_notice_;
  LogHandler on_log_;

  std::optional<DeviceSession> session_;  // from begin() to suspend() or fail()
  std::vector<LogLine> early_lines_;      // from before that
  std::optional<uint8_t> live_entity_;    // the switch "Live log"
  std::optional<uint64_t> live_until_;
  void set_live_log(bool on);
  bool radio_on_ = false;
  bool talked_ = false;  // sent something since begin()
  uint8_t failed_starts_ = 0;  // before this one, in a row
  bool pairing_ = false;
  std::optional<uint64_t> pair_at_;  // after answers with a wrong code
  uint32_t pair_wait_ms_ = kFirstPairWaitMs;
  bool low_power_ = false;  // the log says so
  std::optional<Sleep> sleep_;

  std::string update_key_;  // as in Updates, empty if the device can't update
  bool accept_update_risk_;
  bool wants_live_log_;
  std::optional<uint64_t> trial_ends_;  // of a new firmware
};

}  // namespace e2m
