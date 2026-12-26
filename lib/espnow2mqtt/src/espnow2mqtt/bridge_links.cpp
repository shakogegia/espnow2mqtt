// The bridge's part in links: it does by itself what the user wants to happen after an
// event. For the devices in a link, that works without MQTT too.

#include <algorithm>
#include <utility>

#include "espnow2mqtt/bridge.h"
#include "espnow2mqtt/report.h"

namespace e2m {
namespace {

// Who asks for something now doesn't want it later. A device that listens gets it at once.
constexpr uint64_t kLinkLifetimeMs = 60 * 1000;

bool can_toggle(EntityKind kind) {
  return kind == EntityKind::Light || kind == EntityKind::Switch || kind == EntityKind::Fan ||
         kind == EntityKind::Siren || kind == EntityKind::Humidifier;
}

}  // namespace

void Bridge::restore_links(std::string_view text) {
  if (Result<std::vector<ControlLink>> links = parse_links(text)) links_ = std::move(*links);
}

// The list

void Bridge::on_links(std::string_view text, Effects& out) {
  if (link_ == Link::Away) return;
  Result<std::vector<ControlLink>> links =
      text.empty() ? std::vector<ControlLink>() : parse_links(text);
  if (!links) {
    out.refused = links.error();
    links = links_;  // the message of a newer version stays as it is
  }
  heard_links_ = std::move(*links);
  // Until then, the message can be that of another bridge with this name
  if (link_ == Link::Settled || link_ == Link::Taken) take_links(out);
}

void Bridge::take_links(Effects& out) {
  if (!heard_links_) return;
  const bool same = *heard_links_ == links_;
  links_ = std::move(*heard_links_);
  heard_links_.reset();
  if (same) return;
  out.links = links_text(links_);
  out.news.push_back("Links from events to controls: " + std::to_string(links_.size()));
}

// Without a message, the broker has lost it. An empty list is a message too.
void Bridge::settle_links(Effects& out) {
  if (!heard_links_ && !links_.empty()) {
    out.publish.push_back(Publish{own_.topic(kLinksPart), links_text(links_), true, true});
  }
  take_links(out);
}

// What happens

// The value can be a report or a command that the device is going to follow.
void Bridge::note_on(Device& device, const Entity& entity, const Value& value) {
  if (!can_toggle(entity.kind)) return;
  if (const bool* on = std::get_if<bool>(&value)) {
    device.on[entity.id] = *on;
  } else if (const Attributes* all = std::get_if<Attributes>(&value)) {
    if (const std::optional<float> on = all->get(Attr::On)) device.on[entity.id] = *on > 0;
  }
}

bool Bridge::starts(const ControlLink& link, const Mac& mac, const Device& device,
                    const Entity& entity, const ReportItem& item) const {
  const EnumIndex* type = std::get_if<EnumIndex>(&item.value);
  return entity.kind == EntityKind::Event && type && type->index < entity.options.size() &&
         link.source == mac && link.key_mark == device.key_mark && link.event == entity.key &&
         link.event_type == entity.options[type->index];
}

void Bridge::follow_links(const Mac& mac, Device& device, const Description& description,
                          const Report& report, uint64_t now, Effects& out) {
  for (const ReportItem& item : report.items) {
    const Entity& entity = *find_entity(description, item.entity_id);
    device.on.erase(entity.id);
    note_on(device, entity, item.value);
    for (const ControlLink& link : links_) {
      if (!starts(link, mac, device, entity, item)) continue;
      if (Result<void> done = follow(link, now, out); !done) {
        out.news.push_back("The link to " + link.control + " of " + mac_text(link.target) +
                           " did nothing: " + error_text(done.error()));
      }
    }
  }
}

Result<void> Bridge::follow(const ControlLink& link, uint64_t now, Effects& out) {
  auto found = devices_.find(link.target);
  if (found == devices_.end() || found->second.elsewhere) return Error::UnknownDevice;
  Device& target = found->second;
  if (!target.stored) return Error::UnknownEntity;
  const Description description = target.stored->decode();
  const Entity* entity = find_entity(description, link.control);
  if (!entity) return Error::UnknownEntity;
  // Whoever can write to the broker could do it anyway, but then it is no mistake
  if (!can_be_linked(*entity)) return Error::Unsupported;
  std::string_view command = link.command;
  if (command == kToggle) {
    if (!can_toggle(entity->kind)) return Error::BadValue;
    const auto on = target.on.find(entity->id);
    command = on != target.on.end() && on->second ? "OFF" : "ON";
  }
  return set_control(link.target, target, description, *entity, command, now + kLinkLifetimeMs,
                     now, out);
}

// Without MQTT

bool Bridge::is_linked(const Mac& mac) const {
  return std::any_of(links_.begin(), links_.end(), [&](const ControlLink& link) {
    return link.source == mac || link.target == mac;
  });
}

// The answer makes the device forget what it sent. So without MQTT, the bridge takes only
// what it can do itself or keep.
bool Bridge::works_offline(const Device& device, const Packet& packet) const {
  const Header& header = packet.header;
  if (device.elsewhere || !device.stored || device.stored->hash != header.desc_hash) return false;
  if (header.type == PacketType::Hello) return true;
  if (header.type != PacketType::Report) return false;
  const Result<Report> report = decode_report(packet.payload);
  if (!report) return false;
  const Description description = device.stored->decode();
  for (const ReportItem& item : report->items) {
    const Entity* entity = find_entity(description, item.entity_id);
    if (!entity || std::holds_alternative<Part>(item.value)) return false;
    if (std::any_of(links_.begin(), links_.end(), [&](const ControlLink& link) {
          return starts(link, header.origin, device, *entity, item);
        })) {
      return true;
    }
  }
  const Result<std::vector<Message>> messages =
      report_messages(header.origin, description, *report);
  return messages && recent_.size() + messages->size() <= kMaxRecent &&
         std::all_of(messages->begin(), messages->end(),
                     [](const Message& m) { return m.is_value && m.retain; });
}

}  // namespace e2m
