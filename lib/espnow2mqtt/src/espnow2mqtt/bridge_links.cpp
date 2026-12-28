// The bridge's part in links: it does by itself what the user wants to happen after an
// event, or when a sensor has a value. For the devices in a link, that works without MQTT too.
//
// A link that sets something back is open from when it has set it until then. Meanwhile it
// follows its sensor. An event is over as soon as it is there.

// An ESP8266 can only be a device. Its compiler lacks what the bridge needs.
#ifndef ESP8266

#include <algorithm>
#include <utility>

#include "espnow2mqtt/bridge.h"
#include "espnow2mqtt/report.h"

namespace e2m {
namespace {

// Who asks for something now doesn't want it later. A device that listens gets it at once.
constexpr uint64_t kLinkLifetimeMs = 60 * 1000;
// But a pump must not run on because it was out of reach when its time was over.
constexpr uint64_t kPatientLifetimeMs = 24 * 60 * 60 * 1000;

constexpr std::string_view kGap = "\n\n";  // an older version skips it and what follows

bool can_toggle(EntityKind kind) {
  return kind == EntityKind::Light || kind == EntityKind::Switch || kind == EntityKind::Fan ||
         kind == EntityKind::Siren || kind == EntityKind::Humidifier;
}

// Those of which the bridge keeps the last value as a number.
bool is_sensor(EntityKind kind) {
  return kind == EntityKind::Sensor || kind == EntityKind::BinarySensor;
}

bool is_event(const ControlLink& link, const Entity& entity, const Value& value) {
  const EnumIndex* type = std::get_if<EnumIndex>(&value);
  return entity.kind == EntityKind::Event && type && type->index < entity.options.size() &&
         link.when == entity.options[type->index];
}

// What the link sets back in the end, and to what.
bool sets_back(const ControlLink& link, const Mac& target, std::string_view control,
               std::string_view to) {
  return link.target == target && link.control == control &&
         opposite(parse_action(link.command).command) == to;
}

bool looks_at(const ControlLink& link, const Mac& mac, const Entity& entity) {
  const std::optional<OnlyIf> only_if = parse_only_if(link.only_if);
  return only_if && only_if->device == mac && only_if->key == entity.key &&
         can_check(*only_if, entity);
}

// The devices and entities of which a link has to know how they are.
std::vector<std::pair<Mac, std::string>> needed_states(const ControlLink& link) {
  std::vector<std::pair<Mac, std::string>> needed = {{link.target, link.control}};
  const std::optional<OnlyIf> only_if = parse_only_if(link.only_if);
  if (only_if && only_if->kind != OnlyIf::Kind::Time) {
    needed.emplace_back(only_if->device, only_if->key);
  }
  return needed;
}

}  // namespace

void Bridge::restore_links(std::string_view links, std::string_view open_links) {
  Result<std::vector<ControlLink>> list = parse_links(links);
  if (!list) return;
  links_.clear();
  for (ControlLink& link : *list) links_.push_back(RunningLink{std::move(link)});
  auto finder = [](std::string_view text) {
    Result<std::vector<ControlLink>> list = parse_links(text);
    if (!list) list = std::vector<ControlLink>();
    return [list = std::move(*list)](const ControlLink& link) {
      return std::find(list.begin(), list.end(), link) != list.end();
    };
  };
  auto next = [&open_links] {
    const std::string_view part = open_links.substr(0, open_links.find(kGap));
    open_links.remove_prefix(std::min(open_links.size(), part.size() + kGap.size()));
    return part;
  };
  const auto was_open = finder(next());
  const auto was_over = finder(next());
  const auto was_due = finder(next());
  for (RunningLink& running : links_) {
    running.open = was_open(running.link);
    if (!running.open) continue;
    if (was_over(running.link)) start_countdown(running, booted_);
    if (was_due(running.link)) {
      running.back_at = booted_;
      continue;
    }
    // Of a sensor, the next value says if it is over. An older version didn't save the end
    const auto source = devices_.find(running.link.source);
    if (source == devices_.end() || !source->second.stored) continue;
    const Description description = source->second.stored->decode();
    const Entity* entity = find_entity(description, running.link.trigger);
    if (entity && entity->kind == EntityKind::Event) start_countdown(running, booted_);
  }
}

// The list

void Bridge::on_links(std::string_view text, Effects& out) {
  if (link_ == Link::Away) return;
  Result<std::vector<ControlLink>> links =
      text.empty() ? std::vector<ControlLink>() : parse_links(text);
  if (links) {
    heard_links_ = std::move(*links);
  } else {
    // The message of a newer version stays as it is
    out.refused = links.error();
    heard_links_ = control_links();
  }
  // Until then, the message can be that of another bridge with this name
  if (link_ == Link::Settled || link_ == Link::Taken) take_links(out);
}

std::vector<ControlLink> Bridge::control_links() const {
  std::vector<ControlLink> links;
  for (const RunningLink& running : links_) links.push_back(running.link);
  return links;
}

void Bridge::take_links(Effects& out) {
  if (!heard_links_) return;
  const std::vector<ControlLink> heard = std::move(*heard_links_);
  heard_links_.reset();
  if (heard == control_links()) return;
  // A link that stays goes on with what it does
  std::vector<RunningLink> links;
  for (const ControlLink& link : heard) {
    const auto old = std::find_if(links_.begin(), links_.end(),
                                  [&](const RunningLink& r) { return r.link == link; });
    links.push_back(old == links_.end() ? RunningLink{link} : *old);
  }
  auto count_open = [](const std::vector<RunningLink>& all) {
    return std::count_if(all.begin(), all.end(), [](const RunningLink& r) { return r.open; });
  };
  const bool same_open = count_open(links) == count_open(links_);
  links_ = std::move(links);
  ask_known_states(out);
  if (!same_open) save_open_links(out);
  out.links = links_text(heard);
  out.news.push_back("Links between devices: " + std::to_string(links_.size()));
}

// Without a message, the broker has lost it. An empty list is a message too.
void Bridge::settle_links(Effects& out) {
  if (!heard_links_ && !links_.empty()) {
    out.publish.push_back(
        Publish{own_.topic(kLinksPart), links_text(control_links()), true, true});
  }
  take_links(out);
  ask_known_states(out);
}

// Those that are open, then once more those that only have to set something back, and then
// those that wait only for the device.
void Bridge::save_open_links(Effects& out) const {
  std::vector<ControlLink> open;
  std::vector<ControlLink> over;
  std::vector<ControlLink> due;
  for (const RunningLink& running : links_) {
    if (!running.open) continue;
    open.push_back(running.link);
    if (running.over()) over.push_back(running.link);
    if (running.setting_back) due.push_back(running.link);
  }
  out.open_links = links_text(open);
  if (!over.empty()) *out.open_links += std::string(kGap) + links_text(over);
  if (!due.empty()) *out.open_links += std::string(kGap) + links_text(due);
}

// What the bridge knows

// The value can be a report or a command that the device is going to follow.
void Bridge::note_state(Device& device, const Entity& entity, const Value& value) {
  if (entity.kind == EntityKind::Cover) return note_cover(device.known[entity.id], value);
  if (!can_toggle(entity.kind)) return;
  KnownState& known = device.known[entity.id];
  if (std::exchange(known.from_broker, false)) known.on.reset();
  if (const bool* on = std::get_if<bool>(&value)) {
    known.on = *on;
  } else if (const Attributes* all = std::get_if<Attributes>(&value)) {
    if (const std::optional<float> on = all->get(Attr::On)) known.on = *on > 0;
    if (const auto brightness = all->get(Attr::Brightness)) known.brightness = brightness;
  }
}

void Bridge::note_command(Device& device, const Entity& entity, const Value& value) {
  if (can_toggle(entity.kind) || entity.kind == EntityKind::Cover) {
    device.known_before.emplace(entity.id, device.known[entity.id]);
  }
  note_state(device, entity, value);
}

// What a device has missed didn't change anything, or the next press would do nothing.
void Bridge::drop_expired(Device& device, uint64_t now) {
  for (const uint8_t entity : device.commands.drop_expired(now)) {
    const auto before = device.known_before.find(entity);
    if (before == device.known_before.end() || device.commands.waits_for(entity)) continue;
    device.known[entity] = before->second;
    device.known_before.erase(before);
  }
}

// Where a cover goes, or where it went the last time. A cover that stopped on its way keeps
// that, so the next press sends it back.
void Bridge::note_cover(KnownState& known, const Value& value) {
  const Attributes* all = std::get_if<Attributes>(&value);
  if (!all) return;
  known.from_broker = false;
  if (const std::optional<float> motion = all->get(Attr::Motion)) {
    known.moving = *motion > 0;
    if (known.moving) known.up = *motion == static_cast<float>(Motion::Opening);
  }
  if (const std::optional<float> position = all->get(Attr::Position)) {
    if (*position >= 100 || *position <= 0 || !known.up) known.up = *position > 0;
  }
}

// How a control is without the commands that its device may still miss.
KnownState& Bridge::said_state(Device& device, uint8_t entity) {
  const auto before = device.known_before.find(entity);
  return before == device.known_before.end() ? device.known[entity] : before->second;
}

// What the bridge has to know of an entity before it can run this link.
bool Bridge::knows_enough(const ControlLink& link, const Mac& mac, const Entity& entity) {
  Device& device = devices_.at(mac);
  if (looks_at(link, mac, entity) && !says(*parse_only_if(link.only_if), device, entity)) {
    return false;
  }
  if (link.target != mac || link.control != entity.key) return true;
  const KnownState& known = said_state(device, entity.id);
  if (entity.kind == EntityKind::Cover) {
    return parse_action(link.command).command != kNext || known.up.has_value();
  }
  return !can_toggle(entity.kind) || known.on.has_value();
}

KnownState Bridge::known_state(const ControlLink& link) const {
  const auto target = devices_.find(link.target);
  if (target == devices_.end() || !target->second.stored) return {};
  const Description description = target->second.stored->decode();
  const Entity* entity = find_entity(description, link.control);
  if (!entity) return {};
  const auto known = target->second.known.find(entity->id);
  return known == target->second.known.end() ? KnownState{} : known->second;
}

// A bridge that has just started doesn't know if a light is on, but the broker does.
void Bridge::ask_known_states(Effects& out) {
  if (!connected()) return;
  std::vector<std::string> used;
  std::vector<std::string> missing;
  for (const RunningLink& running : links_) {
    for (const auto& [mac, key] : needed_states(running.link)) {
      used.push_back(state_topic(mac, key));
      const auto device = devices_.find(mac);
      if (device == devices_.end() || !device->second.stored) continue;
      const Description description = device->second.stored->decode();
      const Entity* entity = find_entity(description, key);
      if (entity && !knows_enough(running.link, mac, *entity)) missing.push_back(used.back());
    }
  }
  const auto unused = std::stable_partition(
      asked_states_.begin(), asked_states_.end(), [&](const std::string& topic) {
        return std::find(used.begin(), used.end(), topic) != used.end();
      });
  std::move(unused, asked_states_.end(), std::back_inserter(out.unsubscribe));
  asked_states_.erase(unused, asked_states_.end());
  for (std::string& topic : missing) {
    if (std::find(asked_states_.begin(), asked_states_.end(), topic) != asked_states_.end()) {
      continue;
    }
    out.subscribe.push_back(topic);
    asked_states_.push_back(std::move(topic));
  }
}

bool Bridge::hear_known_state(std::string_view topic, std::string_view payload, Effects& out) {
  const auto asked = std::find(asked_states_.begin(), asked_states_.end(), topic);
  if (asked == asked_states_.end()) return false;
  for (const RunningLink& running : links_) {
    for (const auto& [mac, key] : needed_states(running.link)) {
      if (state_topic(mac, key) == topic) take_known_state(running.link, mac, key, payload);
    }
  }
  out.unsubscribe.push_back(std::move(*asked));
  asked_states_.erase(asked);
  return true;
}

void Bridge::take_known_state(const ControlLink& link, const Mac& mac, std::string_view key,
                              std::string_view payload) {
  const auto device = devices_.find(mac);
  if (device == devices_.end() || !device->second.stored) return;
  const Description description = device->second.stored->decode();
  const Entity* entity = find_entity(description, key);
  // What the device has said since then is newer
  if (!entity || knows_enough(link, mac, *entity)) return;
  if (is_sensor(entity->kind)) {
    return note_number(device->second, entity->id, parse_number(payload));
  }
  KnownState& known = said_state(device->second, entity->id);
  known = parse_known_state(payload);
  known.from_broker = true;
}

// What has to be true

std::optional<bool> Bridge::says(const OnlyIf& only_if, const Entity& entity, const Value& value) {
  std::optional<float> number = number_of(value);
  if (const Attributes* all = std::get_if<Attributes>(&value)) number = all->get(Attr::On);
  if (!number || !can_check(only_if, entity)) return std::nullopt;
  return is_true(only_if, *number);
}

std::optional<bool> Bridge::says(const OnlyIf& only_if, const Device& device,
                                 const Entity& entity) {
  if (!is_sensor(entity.kind)) {
    const auto known = device.known.find(entity.id);
    if (known == device.known.end() || !known->second.on) return std::nullopt;
    return says(only_if, entity, *known->second.on);
  }
  const auto last = std::find_if(device.values.begin(), device.values.end(),
                                 [&](const auto& value) { return value.first == entity.id; });
  if (last == device.values.end()) return std::nullopt;
  return is_true(only_if, last->second);
}

void Bridge::note_number(Device& device, uint8_t entity, std::optional<float> number) {
  const auto last = std::find_if(device.values.begin(), device.values.end(),
                                 [&](const auto& value) { return value.first == entity; });
  if (last == device.values.end()) {
    if (number) device.values.emplace_back(entity, *number);
  } else if (number) {
    last->second = *number;
  } else {
    device.values.erase(last);
  }
}

Bridge::Check Bridge::check(const ControlLink& link, uint64_t now) {
  const std::optional<OnlyIf> only_if = parse_only_if(link.only_if);
  if (!only_if) return Check::True;
  if (only_if->kind == OnlyIf::Kind::Time) {
    if (!epoch_ms_ || !local_time_) return Check::True;
    const int64_t seconds = (*epoch_ms_ + static_cast<int64_t>(now)) / 1000;
    return is_between(*only_if, local_time_->at(seconds)) ? Check::True : Check::False;
  }
  const auto found = devices_.find(only_if->device);
  if (found == devices_.end() || found->second.elsewhere || !found->second.stored) {
    return Check::Gone;
  }
  Device& device = found->second;
  const Description description = device.stored->decode();
  const Entity* entity = find_entity(description, only_if->key);
  if (!entity || !can_check(*only_if, *entity)) return Check::Gone;
  // The last value of a sensor with an empty battery can be from the brightest day
  if (is_silent(device, booted_, now)) return Check::True;
  drop_expired(device, now);
  return says(*only_if, device, *entity).value_or(true) ? Check::True : Check::False;
}

// A lamp that is on makes it bright, but whoever is still there needs it. So as long as a link has
// it on, no new motion has to pass the same test again.
bool Bridge::goes_on(const ControlLink& link) const {
  const LinkAction action = parse_action(link.command);
  if (!action.back_after_s) return false;
  return std::any_of(links_.begin(), links_.end(), [&](const RunningLink& r) {
    return r.open && r.link.only_if == link.only_if &&
           sets_back(r.link, link.target, link.control, opposite(action.command));
  });
}

// What happens

void Bridge::follow_links(const Mac& mac, Device& device, const Description& description,
                          const Report& report, uint64_t now, Effects& out) {
  struct Started {
    RunningLink* running;
    const Entity* entity;
    const Value* value;
    Check checked;
  };
  for (const ReportItem& item : report.items) {
    const Entity& entity = *find_entity(description, item.entity_id);
    if (const auto known = device.known.find(entity.id); known != device.known.end()) {
      known->second.on.reset();
    }
    note_state(device, entity, item.value);
    if (is_sensor(entity.kind)) note_number(device, entity.id, number_of(item.value));
    device.known_before.erase(entity.id);
  }
  // Before any of them runs, because what one does can be what the next one looks at. Otherwise
  // "on if it is off" and "off if it is on" would both run after the same press.
  std::vector<Started> all;
  for (const ReportItem& item : report.items) {
    const Entity* entity = find_entity(description, item.entity_id);
    for (RunningLink& running : links_) {
      if (!is_from(running.link, mac, device, *entity)) continue;
      all.push_back({&running, entity, &item.value, check(running.link, now)});
    }
  }
  for (const auto& [running, entity, value, checked] : all) {
    if (is_event(running->link, *entity, *value)) {
      begin(*running, Wanted::Now, checked, now, out);
      end(*running, now, out);
    } else {
      follow_value(*running, *entity, *value, checked, now, out);
    }
  }
}

void Bridge::follow_value(RunningLink& running, const Entity& entity, const Value& value,
                          Check checked, uint64_t now, Effects& out) {
  if (std::holds_alternative<Unknown>(value)) {
    running.met.reset();
    return end(running, now, out);
  }
  // Between the limits, it stays what it was
  const bool met = is_met(entity, running.link.when, value)
                       .value_or(running.met.value_or(running.open));
  const std::optional<bool> before = std::exchange(running.met, met);
  if (before == met) return;
  if (!met) return end(running, now, out);
  // The first value after a restart is no change. But what follows the sensor has to be
  // as it says.
  const bool sets_back = parse_action(running.link.command).back_after_s.has_value();
  if (!before && !sets_back) return;
  begin(running, sets_back ? Wanted::WhileMet : Wanted::Now, checked, now, out);
}

void Bridge::begin(RunningLink& running, Wanted wanted, Check checked, uint64_t now,
                   Effects& out) {
  const ControlLink& link = running.link;
  if (checked != Check::True && !goes_on(link)) {
    return tell_result(checked == Check::Gone ? "unchecked" : "unmet", link_line(link), out);
  }
  const LinkAction action = parse_action(link.command);
  const auto target = devices_.find(link.target);
  if (target != devices_.end()) drop_expired(target->second, now);
  const KnownState known = known_state(link);
  const std::string command = command_for(action.command, known);
  if (command.empty()) return tell_result("nothing", link_line(link), out);
  const bool can_end = !opposite(action.command).empty();
  // Without one, nothing sets it back. A toggle that turns it off has nothing to undo
  const bool ends = action.back_after_s && !(action.command == kToggle && command == "OFF");
  const std::string_view back = ends ? opposite(action.command) : "";
  Description description;
  if (target != devices_.end() && target->second.stored) {
    description = target->second.stored->decode();
  }
  const Entity* entity = find_entity(description, link.control);
  const bool ends_others = back.empty() && entity && ends_links(link.target, *entity, command);
  const Result<void> done =
      action.back_after_s && !can_end
          ? Result<void>(Error::BadValue)
          : control(link, command, ends_others ? Wanted::Back : wanted, now, out);
  if (!done) return tell_failure(link, done.error(), out);
  tell_result(listens_now(link.target, now) ? "ran" : "waits", link_line(link), out);
  if (ends_others) return end_links(link.target, *entity, command, out);
  // What was on already stays on, unless that was a link too. After a power cut, the broker
  // can be wrong, and then nothing would turn it off.
  const bool was_so = known.on && !known.from_broker && *known.on != (back == "ON") &&
                      !is_open(link.target, link.control, back);
  close_links(link.target, link.control, back, out);
  const bool was_over = running.open && running.over();
  running.back_at.reset();
  running.setting_back.reset();
  if (!running.open && (back.empty() || was_so)) return;
  if (running.open && !was_over) return;
  running.open = true;
  save_open_links(out);
}

// What started it is over.
void Bridge::end(RunningLink& running, uint64_t now, Effects& out) {
  if (!running.open || running.over()) return;
  start_countdown(running, now);
  save_open_links(out);
}

void Bridge::start_countdown(RunningLink& running, uint64_t now) {
  const uint32_t seconds = parse_action(running.link.command).back_after_s.value_or(0);
  running.back_at = now + uint64_t{seconds} * 1000;
}

void Bridge::set_back(uint64_t now, Effects& out) {
  for (RunningLink& running : links_) {
    if (!running.open) continue;
    if (running.setting_back) {
      if (!still_sets_back(running)) close(running, out);
      continue;
    }
    const ControlLink& link = running.link;
    const auto source = devices_.find(link.source);
    if (source == devices_.end() || source->second.key_mark != link.key_mark ||
        source->second.elsewhere || is_silent(source->second, booted_, now)) {
      running.met.reset();
      end(running, now, out);
    }
    if (running.back_at && now >= *running.back_at) set_back(running, now, out);
  }
}

// The link stays open until the device has the command, so that it isn't lost with a restart
// of the bridge.
void Bridge::set_back(RunningLink& running, uint64_t now, Effects& out) {
  const ControlLink& link = running.link;
  const std::string_view back = opposite(parse_action(link.command).command);
  // The last one that is done sets it back
  const bool last = std::none_of(links_.begin(), links_.end(), [&](const RunningLink& r) {
    return &r != &running && r.open && !r.setting_back &&
           sets_back(r.link, link.target, link.control, back);
  });
  if (!last) return close(running, out);
  const Result<void> done = control(link, back, Wanted::Back, now, out);
  if (!done) {
    tell_failure(link, done.error(), out);
    return close(running, out);
  }
  tell_result("back", link_line(link), out);
  const Description description = devices_.at(link.target).stored->decode();
  running.back_at.reset();
  running.setting_back = find_entity(description, link.control)->id;
  save_open_links(out);
}

bool Bridge::still_sets_back(const RunningLink& running) const {
  const auto target = devices_.find(running.link.target);
  return target != devices_.end() && !target->second.elsewhere &&
         target->second.commands.waits_for(*running.setting_back);
}

void Bridge::close(RunningLink& running, Effects& out) const {
  running.open = false;
  running.back_at.reset();
  running.setting_back.reset();
  save_open_links(out);
}

bool Bridge::is_open(const Mac& target, std::string_view control, std::string_view back) const {
  return std::any_of(links_.begin(), links_.end(), [&](const RunningLink& r) {
    return r.open && sets_back(r.link, target, control, back);
  });
}

// Something else has set it, so no link sets it back any more, except to the same.
void Bridge::close_links(const Mac& target, std::string_view control, std::string_view back,
                         Effects& out) {
  for (RunningLink& running : links_) {
    if (!running.open || running.link.target != target || running.link.control != control ||
        sets_back(running.link, target, control, back)) {
      continue;
    }
    close(running, out);
  }
}

// Whether somebody wants what an open link does in the end, only earlier. Then it may not get
// lost, as nothing would do it any more.
bool Bridge::ends_links(const Mac& target, const Entity& entity, std::string_view command) const {
  const std::string_view to = turned_to(entity, command);
  return can_wait(entity, to) && is_open(target, entity.key, to);
}

// Somebody has already sent what they set back in the end.
void Bridge::end_links(const Mac& target, const Entity& entity, std::string_view command,
                       Effects& out) {
  const std::string_view back = turned_to(entity, command);
  for (RunningLink& running : links_) {
    if (!running.open || !sets_back(running.link, target, entity.key, back)) continue;
    running.back_at.reset();
    running.setting_back = entity.id;
  }
  save_open_links(out);
}

// It has another firmware, so its entities can mean something else.
void Bridge::restart_links(const Mac& mac, uint64_t now, Effects& out) {
  for (RunningLink& running : links_) {
    if (running.link.source != mac) continue;
    running.met.reset();
    end(running, now, out);
  }
}

void Bridge::tell_failure(const ControlLink& link, Error error, Effects& out) const {
  out.news.push_back("The link to " + link.control + " of " + mac_text(link.target) +
                     " did nothing: " + error_text(error));
  tell_result(error_name(error), link_line(link), out);
}

// Not retained: it says what happened now. With another bridge's name, it would be that one's.
void Bridge::tell_result(std::string_view result, std::string_view line, Effects& out) const {
  if (link_ != Link::Settled) return;
  std::string text(result);
  text.append(" ").append(line);
  out.publish.push_back(Publish{own_.topic(kLinkResultPart), std::move(text), false, false});
}

// A device that sleeps or that is gone gets the command when it is back, if that is in time.
bool Bridge::listens_now(const Mac& mac, uint64_t now) const {
  const auto device = devices_.find(mac);
  return device != devices_.end() && device->second.listening &&
         !is_silent(device->second, listens_since_, now);
}

// The user wants to see what a link does, without a walk to its button. The bridge acts as if
// that was pressed. A sensor that says now that its condition holds also says when it is over.
void Bridge::try_link(std::string_view line, uint64_t now, Effects& out) {
  if (link_ != Link::Settled) return;
  const std::optional<ControlLink> link = parse_link(line);
  const auto running = std::find_if(links_.begin(), links_.end(), [&](const RunningLink& r) {
    return link && r.link == *link;
  });
  if (running == links_.end()) return tell_result("unknown", line, out);
  begin(*running, Wanted::Now, check(running->link, now), now, out);
  if (!running->met.value_or(false)) end(*running, now, out);
}

Result<void> Bridge::control(const ControlLink& link, std::string_view command, Wanted wanted,
                             uint64_t now, Effects& out) {
  auto found = devices_.find(link.target);
  if (found == devices_.end() || found->second.elsewhere) return Error::UnknownDevice;
  Device& target = found->second;
  if (!target.stored) return Error::UnknownEntity;
  const Description description = target.stored->decode();
  const Entity* entity = find_entity(description, link.control);
  if (!entity) return Error::UnknownEntity;
  // Whoever can write to the broker could do it anyway, but then it is no mistake
  if (!can_be_linked(*entity)) return Error::Unsupported;
  const std::string_view word = parse_action(link.command).command;
  if (word == kToggle && !can_toggle(entity->kind)) return Error::BadValue;
  if (word == kNext && entity->kind != EntityKind::Cover) return Error::BadValue;
  const std::optional<uint64_t> usual =
      command_deadline(description, *entity, target.listening, now);
  CommandQueue::Lifetime life{usual};
  if (wanted != Wanted::Now && can_wait(*entity, command)) {
    life = back_lifetime(usual, now);
    if (wanted != Wanted::Back) life.after_restart.reset();
  } else if (wanted != Wanted::Back) {
    life.deadline = std::min(usual.value_or(now + kLinkLifetimeMs), now + kLinkLifetimeMs);
  }
  return set_control(link.target, target, *entity, command, life, now, out);
}

// Of a command that turns something on or off, also if it says more, such as OFF,transition=2.
// Empty for all others.
std::string_view Bridge::turned_to(const Entity& entity, std::string_view command) {
  const Result<Value> value = parse_command(entity, command);
  if (!value || !can_toggle(entity.kind)) return {};
  std::optional<bool> on;
  if (const bool* state = std::get_if<bool>(&*value)) {
    on = *state;
  } else if (const Attributes* all = std::get_if<Attributes>(&*value)) {
    if (const std::optional<float> state = all->get(Attr::On)) on = *state > 0;
  }
  if (!on) return {};
  return *on ? "ON" : "OFF";
}

// A cover would move when nobody expects it, and a siren would sound.
bool Bridge::can_wait(const Entity& entity, std::string_view command) {
  return can_toggle(entity.kind) && (command == "OFF" || !acts_now_or_never(entity));
}

CommandQueue::Lifetime Bridge::back_lifetime(std::optional<uint64_t> usual, uint64_t now) {
  CommandQueue::Lifetime life{now + kPatientLifetimeMs};
  life.patient = true;
  // Whoever gives a lamp power at its wall switch wants light
  life.after_restart = usual;
  return life;
}

// An old measurement must not switch anything.
bool Bridge::changes_a_link(const Device& device, Incoming& incoming) const {
  if (incoming.header().type != PacketType::Report) return false;
  const Result<Report>& report = incoming.report();
  if (!report) return false;
  const Description& description = incoming.description();
  return std::any_of(report->items.begin(), report->items.end(), [&](const ReportItem& item) {
    const Entity* entity = find_entity(description, item.entity_id);
    return entity && std::any_of(links_.begin(), links_.end(), [&](const RunningLink& r) {
             if (looks_at(r.link, incoming.header().origin, *entity)) {
               const OnlyIf only_if = *parse_only_if(r.link.only_if);
               const std::optional<bool> is_so = says(only_if, *entity, item.value);
               if (is_so && is_so != says(only_if, device, *entity)) return true;
             }
             if (!is_from(r.link, incoming.header().origin, device, *entity)) return false;
             const std::optional<bool> met = is_met(*entity, r.link.when, item.value);
             return met && met != r.met;
           });
  });
}

// Without MQTT

bool Bridge::is_from(const ControlLink& link, const Mac& mac, const Device& device,
                     const Entity& entity) {
  return link.source == mac && link.key_mark == device.key_mark && link.trigger == entity.key;
}

bool Bridge::is_linked(const Mac& mac) const {
  return std::any_of(links_.begin(), links_.end(), [&](const RunningLink& r) {
    const std::optional<OnlyIf> only_if = parse_only_if(r.link.only_if);
    return r.link.source == mac || r.link.target == mac || (only_if && only_if->device == mac);
  });
}

// The answer makes the device forget what it sent. So without MQTT, the bridge takes only
// what it can do itself or keep, and the values of a sensor in a link: they expire anyway.
bool Bridge::works_offline(const Device& device, Incoming& incoming) const {
  const Header& header = incoming.header();
  if (device.elsewhere || !incoming.is_described()) return false;
  if (header.type == PacketType::Hello) return true;
  if (header.type != PacketType::Report || !is_linked(header.origin)) return false;
  const Result<Report>& report = incoming.report();
  if (!report) return false;
  const Description& description = incoming.description();
  bool has_value = false;
  for (const ReportItem& item : report->items) {
    const Entity* entity = find_entity(description, item.entity_id);
    if (!entity || std::holds_alternative<Part>(item.value)) return false;
    for (const RunningLink& running : links_) {
      has_value |= looks_at(running.link, header.origin, *entity);
      if (!is_from(running.link, header.origin, device, *entity)) continue;
      if (is_event(running.link, *entity, item.value)) return true;
      has_value |= entity->kind != EntityKind::Event;
    }
  }
  const Result<std::vector<Message>> messages =
      report_messages(header.origin, description, *report);
  if (!messages) return false;
  const auto is_new = [this](const Message& m) {
    return std::none_of(recent_.begin(), recent_.end(),
                        [&](const Recent& r) { return r.message.topic == m.topic; });
  };
  const auto added = std::count_if(messages->begin(), messages->end(), is_new);
  return recent_.size() + static_cast<size_t>(added) <= kMaxWaitingValues &&
         std::all_of(messages->begin(), messages->end(), [&](const Message& m) {
           return m.is_value && (m.retain || has_value);
         });
}

// The device keeps its description and its values, and sends them again later. But it drops
// events, pictures and updates when it gives up. So these get no answer, and MQTT has as long
// as possible to come back.
bool Bridge::can_wait(const Device& device, Incoming& incoming) {
  const Header& header = incoming.header();
  if (device.elsewhere) return false;
  if (header.type == PacketType::Hello || header.type == PacketType::Describe) return true;
  if (header.type != PacketType::Report || !incoming.is_described()) return false;
  const Result<Report>& report = incoming.report();
  if (!report) return false;
  const Description& description = incoming.description();
  return std::all_of(report->items.begin(), report->items.end(), [&](const ReportItem& item) {
    const Entity* entity = find_entity(description, item.entity_id);
    return entity && !happens_once(entity->kind);
  });
}

}  // namespace e2m

#endif
