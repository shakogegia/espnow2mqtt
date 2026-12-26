#include "espnow2mqtt/links.h"

#include <algorithm>
#include <tuple>
#include <utility>

#include "espnow2mqtt/attributes.h"
#include "espnow2mqtt/discovery.h"
#include "espnow2mqtt/ownership.h"

namespace e2m {
namespace {

constexpr std::string_view kFormat = "e2m-links-1";

auto parts(const ControlLink& link) {
  return std::tie(link.source, link.key_mark, link.event, link.event_type, link.target,
                  link.control, link.command);
}

std::optional<ControlLink> parse_link(std::string_view line) {
  ControlLink link;
  const std::optional<Mac> source = parse_mac(next_word(line));
  const std::optional<uint64_t> mark = parse_mark(next_word(line));
  link.event = next_word(line);
  const std::optional<Mac> target = parse_mac(next_word(line));
  link.control = next_word(line);
  link.command = next_word(line);
  link.event_type = line;  // last, because it can have spaces
  if (!source || !mark || !target || link.event.empty() || link.control.empty() ||
      link.command.empty() || link.event_type.empty()) {
    return std::nullopt;
  }
  link.source = *source;
  link.key_mark = *mark;
  link.target = *target;
  return link;
}

}  // namespace

bool operator==(const ControlLink& a, const ControlLink& b) { return parts(a) == parts(b); }

std::string links_text(const std::vector<ControlLink>& links) {
  std::string text(kFormat);
  for (const ControlLink& link : links) {
    text += "\n" + mac_text(link.source) + " " + mark_text(link.key_mark) + " " + link.event +
            " " + mac_text(link.target) + " " + link.control + " " + link.command + " " +
            link.event_type;
  }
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
