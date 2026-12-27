#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "espnow2mqtt/toolchain.h"

namespace e2m {

// The state of an AlarmPanel. Its index is what travels.
enum class AlarmState : uint8_t {
  Disarmed,
  ArmedHome,
  ArmedAway,
  ArmedNight,
  ArmedVacation,
  ArmedCustomBypass,
  Pending,    // someone came in, and has a moment to disarm it
  Arming,     // someone goes out, and has a moment for it
  Disarming,
  Triggered,
};

inline constexpr uint8_t kAlarmStates = 10;

// As in Home Assistant, such as armed_away.
std::string_view alarm_state_name(AlarmState state);

enum class AlarmAction : uint8_t {
  Disarm,
  ArmHome,
  ArmAway,
  ArmNight,
  ArmVacation,
  ArmCustomBypass,
  Trigger,
};

// What the options of an AlarmPanel can be: what it can do, and if it wants a code. The
// device checks the code, and nobody else knows it.
inline constexpr std::string_view kAlarmCode = "code";             // digits, to disarm
inline constexpr std::string_view kAlarmCodeText = "code_text";    // or any characters
inline constexpr std::string_view kAlarmCodeToArm = "code_to_arm";  // to arm, too
bool is_alarm_feature(std::string_view option);  // such as arm_home or trigger
bool is_alarm_option(std::string_view option);

struct AlarmCommand {
  AlarmAction action = AlarmAction::Disarm;
  std::string code{};  // what someone typed. Empty for none
};

// The action, such as ARM_AWAY, and the code after a space if there is one.
std::optional<AlarmCommand> parse_alarm_command(std::string_view text);

}  // namespace e2m
