#include "bridge_rig.h"
#include "espnow2mqtt/alarm.h"

using namespace rig;

namespace {

const std::string kAlarmTopic = "espnow2mqtt/246f28a1b2c3/state/alarm";

Description panel(std::vector<std::string> options) {
  Description d;
  d.name = "Panel";
  d.entities = {make_entity(1, EntityKind::AlarmPanel, "alarm", "Alarm")};
  d.entities[0].options = std::move(options);
  return d;
}

std::string discovery(std::vector<std::string> options) {
  return discovery_payload(kClose.source, {kBridge}, panel(std::move(options)));
}

bool has(const std::string& text, const std::string& part) {
  return text.find(part) != std::string::npos;
}

}  // namespace

TEST(an_alarm_command_can_have_a_code) {
  CHECK(parse_alarm_command("DISARM")->action == AlarmAction::Disarm);
  CHECK(parse_alarm_command("DISARM")->code.empty());
  const std::optional<AlarmCommand> away = parse_alarm_command("ARM_AWAY 0042 a");
  REQUIRE(away.has_value());
  CHECK(away->action == AlarmAction::ArmAway);
  CHECK_EQ(away->code, std::string("0042 a"));  // with its zeros
  CHECK(parse_alarm_command("TRIGGER")->action == AlarmAction::Trigger);
  for (const char* bad : {"", "disarm", "OPEN", " DISARM", "ARM"}) {
    CHECK(!parse_alarm_command(bad));
  }
}

TEST(an_alarm_gets_only_what_it_can_do) {
  const Description d = panel({"arm_away", "code"});
  const Entity& alarm = d.entities[0];
  CHECK(bool(parse_command(alarm, "DISARM 0042")));
  CHECK(bool(parse_command(alarm, "ARM_AWAY")));
  CHECK_ERROR(parse_command(alarm, "ARM_HOME"), Error::BadValue);
  CHECK_ERROR(parse_command(alarm, "TRIGGER"), Error::BadValue);
  CHECK_ERROR(parse_command(alarm, "DISARM " + std::string(60, '1')), Error::BadString);
  CHECK_ERROR(encode(panel({})), Error::MissingOptions);
  CHECK_ERROR(encode(panel({"arm_moon"})), Error::BadAttribute);
}

TEST(home_assistant_asks_for_the_code_and_does_not_know_it) {
  const std::string with_code = discovery({"arm_home", "arm_away", "code", "code_to_arm"});
  CHECK(has(with_code, R"("supported_features":["arm_home","arm_away"],"code":"REMOTE_CODE",)"
                       R"("code_arm_required":true)"));
  CHECK(has(discovery({"arm_away", "code"}), R"("code":"REMOTE_CODE","code_arm_required":false)"));
  CHECK(has(discovery({"arm_away", "code_text"}), R"("code":"REMOTE_CODE_TEXT")"));
  CHECK(!has(discovery({"arm_away", "code_to_arm"}), R"("code")"));
}

TEST(an_alarm_reports_states_and_never_a_code) {
  Device device = hall_device();
  device.set(panel({"arm_away", "code"}));
  Bridge bridge = bridge_with({device});
  describe(bridge, device);
  auto report = [&](Value value) {
    return receive(bridge, device.report(Report{{{1, std::move(value)}}}));
  };
  CHECK_EQ(payload_on(report(EnumIndex{2}), kAlarmTopic), std::string("armed_away"));
  CHECK_EQ(payload_on(report(EnumIndex{9}), kAlarmTopic), std::string("triggered"));
  CHECK_EQ(payload_on(report(Unknown()), kAlarmTopic), std::string("None"));
  CHECK(report(EnumIndex{kAlarmStates}).refused == Error::BadValue);
  CHECK(report(std::string("DISARM 0042")).refused == Error::BadValue);
}
