#include "espnow2mqtt/alarm.h"

#include <algorithm>
#include <iterator>

namespace e2m {
namespace {

constexpr std::string_view kStateNames[] = {
    "disarmed",       "armed_home",           "armed_away", "armed_night", "armed_vacation",
    "armed_custom_bypass", "pending",         "arming",     "disarming",   "triggered",
};
static_assert(std::size(kStateNames) == kAlarmStates);

constexpr std::string_view kActions[] = {  // in the order of AlarmAction
    "DISARM",       "ARM_HOME",          "ARM_AWAY", "ARM_NIGHT",
    "ARM_VACATION", "ARM_CUSTOM_BYPASS", "TRIGGER",
};

constexpr std::string_view kFeatures[] = {
    "arm_home", "arm_away", "arm_night", "arm_vacation", "arm_custom_bypass", "trigger",
};

}  // namespace

std::string_view alarm_state_name(AlarmState state) {
  return kStateNames[static_cast<size_t>(state)];
}

bool is_alarm_feature(std::string_view option) {
  return std::find(std::begin(kFeatures), std::end(kFeatures), option) != std::end(kFeatures);
}

bool is_alarm_option(std::string_view option) {
  return is_alarm_feature(option) || option == kAlarmCode || option == kAlarmCodeText ||
         option == kAlarmCodeToArm;
}

std::optional<AlarmCommand> parse_alarm_command(std::string_view text) {
  const std::string_view word = text.substr(0, text.find(' '));
  const auto found = std::find(std::begin(kActions), std::end(kActions), word);
  if (found == std::end(kActions)) return std::nullopt;
  AlarmCommand command;
  command.action = static_cast<AlarmAction>(found - std::begin(kActions));
  if (word.size() < text.size()) command.code = text.substr(word.size() + 1);
  return command;
}

}  // namespace e2m
