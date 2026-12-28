#include "espnow2mqtt/links.h"

// An ESP8266 can only be a device. Its compiler lacks what the bridge needs.
#ifndef ESP8266

#include <algorithm>
#include <charconv>
#include <cmath>
#include <tuple>
#include <utility>

#include "espnow2mqtt/attributes.h"
#include "espnow2mqtt/discovery.h"
#include "espnow2mqtt/ownership.h"

namespace e2m {
namespace {

constexpr std::string_view kFormat = "e2m-links-1";
constexpr uint32_t kMaxBackAfterS = 24 * 60 * 60;
// Behind what starts the link. A bridge that doesn't know it takes it for a part of that, which
// then never happens. So it doesn't run the link as if it had no condition.
constexpr std::string_view kOnlyIf = " | if ";
constexpr int32_t kDayS = 24 * 60 * 60;

constexpr float kStep = 51;  // of the brightness, a fifth of 255
constexpr float kDarkest = 13;
constexpr float kUsualBrightness = 128;

auto parts(const ControlLink& link) {
  return std::tie(link.source, link.key_mark, link.trigger, link.when, link.target,
                  link.control, link.command, link.only_if);
}

std::optional<float> number_in(const Value& value) {
  if (const int32_t* whole = std::get_if<int32_t>(&value)) return static_cast<float>(*whole);
  const float* number = std::get_if<float>(&value);
  if (number && std::isfinite(*number)) return *number;
  return std::nullopt;
}

std::optional<float> parse_limit(std::string_view word) {
  float limit = 0;
  const char* end = word.data() + word.size();
  const std::from_chars_result parsed = std::from_chars(word.data(), end, limit);
  if (parsed.ec != std::errc() || parsed.ptr != end || !std::isfinite(limit)) return std::nullopt;
  return limit;
}

template <class T>
std::optional<T> parse_whole(std::string_view word) {
  T number = 0;
  const char* end = word.data() + word.size();
  const std::from_chars_result parsed = std::from_chars(word.data(), end, number);
  if (parsed.ec != std::errc() || parsed.ptr != end) return std::nullopt;
  return number;
}

// Such as 06:30
std::optional<uint16_t> parse_clock(std::string_view word) {
  if (word.size() != 5 || word[2] != ':') return std::nullopt;
  const auto hours = parse_whole<uint16_t>(word.substr(0, 2));
  const auto minutes = parse_whole<uint16_t>(word.substr(3));
  if (!hours || !minutes || *hours > 23 || *minutes > 59) return std::nullopt;
  return static_cast<uint16_t>(*hours * 60 + *minutes);
}

std::optional<int32_t> parse_offset(std::string_view word) {
  const std::optional<int32_t> offset = parse_whole<int32_t>(word);
  return offset && *offset > -kDayS && *offset < kDayS ? offset : std::nullopt;
}

std::optional<bool> is_beyond(std::string_view when, float value) {
  const std::string_view side = next_word(when);
  const std::optional<float> begin = parse_limit(next_word(when));
  const std::optional<float> end = parse_limit(when);
  if (!begin || !end) return std::nullopt;
  if (side == "above" && *end <= *begin) {
    if (value > *begin) return true;
    if (value < *end) return false;
  } else if (side == "below" && *end >= *begin) {
    if (value < *begin) return true;
    if (value > *end) return false;
  }
  return std::nullopt;
}

}  // namespace

bool operator==(const ControlLink& a, const ControlLink& b) { return parts(a) == parts(b); }

std::string link_line(const ControlLink& link) {
  return mac_text(link.source) + " " + mark_text(link.key_mark) + " " + link.trigger + " " +
         mac_text(link.target) + " " + link.control + " " + link.command + " " + link.when +
         (link.only_if.empty() ? "" : std::string(kOnlyIf) + link.only_if);
}

std::optional<ControlLink> parse_link(std::string_view line) {
  ControlLink link;
  const std::optional<Mac> source = parse_mac(next_word(line));
  const std::optional<uint64_t> mark = parse_mark(next_word(line));
  link.trigger = next_word(line);
  const std::optional<Mac> target = parse_mac(next_word(line));
  link.control = next_word(line);
  link.command = next_word(line);
  if (const size_t at = line.rfind(kOnlyIf);
      at != line.npos && parse_only_if(line.substr(at + kOnlyIf.size()))) {
    link.only_if = line.substr(at + kOnlyIf.size());
    line = line.substr(0, at);
  }
  link.when = line;  // last, because it can have spaces
  if (!source || !mark || !target || link.trigger.empty() || link.control.empty() ||
      link.command.empty() || link.when.empty()) {
    return std::nullopt;
  }
  link.source = *source;
  link.key_mark = *mark;
  link.target = *target;
  return link;
}

std::string links_text(const std::vector<ControlLink>& links) {
  std::string text(kFormat);
  for (const ControlLink& link : links) text += "\n" + link_line(link);
  return text;
}

Result<std::vector<ControlLink>> parse_links(std::string_view text) {
  auto next_line = [&text] {
    const size_t end = std::min(text.find('\n'), text.size());
    const std::string_view line = text.substr(0, end);
    text.remove_prefix(std::min(end + 1, text.size()));
    return line;
  };
  if (next_line() != kFormat) return Error::BadVersion;
  std::vector<ControlLink> links;
  while (!text.empty() && links.size() < kMaxLinks) {
    std::optional<ControlLink> link = parse_link(next_line());
    if (link && std::find(links.begin(), links.end(), *link) == links.end()) {
      links.push_back(std::move(*link));
    }
  }
  return links;
}

std::optional<bool> is_met(const Entity& entity, std::string_view when, const Value& value) {
  if (entity.kind == EntityKind::BinarySensor) {
    const bool* on = std::get_if<bool>(&value);
    if (!on || (when != "on" && when != "off")) return std::nullopt;
    return *on == (when == "on");
  }
  if (entity.kind != EntityKind::Sensor) return std::nullopt;
  const std::optional<float> number = number_in(value);
  return number ? is_beyond(when, *number) : std::nullopt;
}

std::optional<OnlyIf> parse_only_if(std::string_view text) {
  OnlyIf only_if;
  const std::string_view first = next_word(text);
  if (first == "time") {
    const std::optional<uint16_t> from = parse_clock(next_word(text));
    const std::optional<uint16_t> until = parse_clock(text);
    if (!from || !until || *from == *until) return std::nullopt;
    only_if.kind = OnlyIf::Kind::Time;
    only_if.from = *from;
    only_if.until = *until;
    return only_if;
  }
  const std::optional<Mac> device = parse_mac(first);
  only_if.key = next_word(text);
  if (!device || only_if.key.empty()) return std::nullopt;
  only_if.device = *device;
  if (text == "on" || text == "off") {
    only_if.kind = text == "on" ? OnlyIf::Kind::On : OnlyIf::Kind::Off;
    return only_if;
  }
  const std::string_view side = next_word(text);
  const std::optional<float> limit = parse_limit(text);
  if ((side != "above" && side != "below") || !limit) return std::nullopt;
  only_if.kind = side == "above" ? OnlyIf::Kind::Above : OnlyIf::Kind::Below;
  only_if.limit = *limit;
  return only_if;
}

bool can_check(const OnlyIf& only_if, const Entity& entity) {
  switch (entity.kind) {
    case EntityKind::BinarySensor:
    case EntityKind::Light:
    case EntityKind::Switch:
    case EntityKind::Fan:
    case EntityKind::Siren:
    case EntityKind::Humidifier:
      return only_if.kind == OnlyIf::Kind::On || only_if.kind == OnlyIf::Kind::Off;
    case EntityKind::Sensor:
      return only_if.kind == OnlyIf::Kind::Above || only_if.kind == OnlyIf::Kind::Below;
    default:
      return false;
  }
}

bool is_true(const OnlyIf& only_if, float value) {
  switch (only_if.kind) {
    case OnlyIf::Kind::On:
      return value > 0;
    case OnlyIf::Kind::Off:
      return value <= 0;
    case OnlyIf::Kind::Above:
      return value > only_if.limit;
    case OnlyIf::Kind::Below:
      return value < only_if.limit;
    default:
      return false;
  }
}

bool is_between(const OnlyIf& only_if, uint16_t time) {
  const bool has_begun = time >= only_if.from;
  const bool is_over = time >= only_if.until;
  return only_if.from < only_if.until ? has_begun && !is_over : has_begun || !is_over;
}

std::optional<float> number_of(const Value& value) {
  if (const bool* on = std::get_if<bool>(&value)) return *on ? 1.0f : 0.0f;
  return number_in(value);
}

std::optional<float> parse_number(std::string_view payload) {
  if (payload == "ON") return 1.0f;
  if (payload == "OFF") return 0.0f;
  return parse_limit(payload);
}

uint16_t LocalTime::at(int64_t seconds) const {
  seconds += changes_at && seconds >= *changes_at ? next_offset_s : offset_s;
  return static_cast<uint16_t>(seconds % kDayS / 60);
}

std::optional<LocalTime> parse_local_time(std::string_view text) {
  LocalTime local;
  const std::optional<int32_t> offset = parse_offset(next_word(text));
  if (!offset) return std::nullopt;
  local.offset_s = *offset;
  if (text.empty()) return local;
  local.changes_at = parse_whole<int64_t>(next_word(text));
  const std::optional<int32_t> next = parse_offset(text);
  if (!local.changes_at || !next) return std::nullopt;
  local.next_offset_s = *next;
  return local;
}

LinkAction parse_action(std::string_view command) {
  const size_t plus = command.rfind('+');
  if (plus == std::string_view::npos || plus == 0) return {command, std::nullopt};
  uint32_t seconds = 0;
  const char* end = command.data() + command.size();
  const std::from_chars_result parsed =
      std::from_chars(command.data() + plus + 1, end, seconds);
  if (parsed.ec != std::errc() || parsed.ptr != end || seconds > kMaxBackAfterS) {
    return {command, std::nullopt};
  }
  return {command.substr(0, plus), seconds};
}

KnownState parse_known_state(std::string_view payload) {
  // The bridge itself wrote it, so there are no other spaces or names. In the text of an
  // effect, the quotes have a backslash.
  constexpr std::string_view kState = "\"state\":";
  constexpr std::string_view kBrightness = "\"brightness\":";
  KnownState known;
  std::string_view state = payload;
  if (const size_t at = payload.find(kState); at != payload.npos) {
    state = payload.substr(at + kState.size());
    if (state.substr(0, 1) == "\"") state.remove_prefix(1);
    state = state.substr(0, state.find('"'));
  }
  if (state == "ON" || state == "OFF") known.on = state == "ON";
  // A cover that stopped on its way counts as open, as its state says
  if (state == "open" || state == "opening") known.up = true;
  if (state == "closed" || state == "closing") known.up = false;
  if (const size_t at = payload.find(kBrightness); at != payload.npos) {
    std::string_view number = payload.substr(at + kBrightness.size());
    known.brightness = parse_limit(number.substr(0, number.find_first_of(",}")));
  }
  return known;
}

std::string command_for(std::string_view command, const KnownState& known) {
  const bool on = known.on.value_or(false);
  if (command == kToggle) return on ? "OFF" : "ON";
  if (command == kNext) {
    if (known.moving) return "STOP";
    return known.up.value_or(false) ? "CLOSE" : "OPEN";
  }
  const bool brighter = command == kBrighter;
  if (!brighter && command != kDarker) return std::string(command);
  float brightness = kStep;
  if (known.on.value_or(true)) {
    // To the next full step. A light can round, so one that is nearly there counts as there
    const float steps = known.brightness.value_or(kUsualBrightness) / kStep;
    brightness = kStep * (brighter ? std::floor(steps + 1.1f) : std::ceil(steps - 1.1f));
  } else if (!brighter) {
    return "";
  }
  return "ON,brightness=" +
         std::to_string(static_cast<int>(std::clamp(brightness, kDarkest, 5 * kStep)));
}

std::string_view opposite(std::string_view command) {
  command = command.substr(0, command.find(','));
  if (command == "ON" || command == kToggle) return "OFF";
  if (command == "OFF") return "ON";
  if (command == "OPEN") return "CLOSE";
  if (command == "CLOSE") return "OPEN";
  return {};
}

bool can_be_linked(const Entity& entity) {
  switch (entity.kind) {
    case EntityKind::Light:
    case EntityKind::Switch:
    case EntityKind::Fan:
    case EntityKind::Siren:
    case EntityKind::Humidifier:
    case EntityKind::Cover:
      return !opens_a_door(entity) && entity.entity_category != "config";
    default:
      return false;
  }
}

}  // namespace e2m

#endif
