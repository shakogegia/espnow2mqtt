#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "espnow2mqtt/attributes.h"
#include "espnow2mqtt/description.h"
#include "espnow2mqtt/payloads.h"
#include "espnow2mqtt/report.h"

namespace e2m {

// Home Assistant's commands for one device. They leave in batches. A batch
// keeps its id until the device confirms it, so the device can tell a resent
// batch from a new one and applies each command once. A batch can lose commands
// but never gets another one.
class CommandQueue {
 public:
  struct Lifetime {
    std::optional<uint64_t> deadline;  // nullopt for never, which makes it a setting
    // It waits for a device that is out of reach for long, so no other command for the same
    // entity can wait next to it.
    bool patient = false;
    std::optional<uint64_t> after_restart{};  // the deadline once the device has started again
  };

  struct Command {
    EntityKind kind;
    ReportItem item;
    Lifetime life;
  };

  struct Batch {
    Seq id;
    std::vector<Command> commands;

    std::vector<ReportItem> items() const {
      std::vector<ReportItem> items;
      for (const Command& command : commands) items.push_back(command.item);
      return items;
    }
  };

  // The newest command per entity wins, unless the older one is in a batch, where only a
  // patient one takes the place of another or makes room for it. Attributes
  // add up: a thermostat gets its mode and its temperature one after the other. A Part
  // replaces nothing.
  void push(EntityKind kind, ReportItem item, const Lifetime& life) {
    drop_from_batch([&](const Command& c) {
      return c.item.entity_id == item.entity_id && (life.patient || c.life.patient);
    });
    add(pending_, Command{kind, std::move(item), life});
  }

  // Whether the device has not confirmed every command for this entity.
  bool waits_for(uint8_t entity_id) const {
    auto is_for = [entity_id](const Command& c) { return c.item.entity_id == entity_id; };
    return std::any_of(pending_.begin(), pending_.end(), is_for) ||
           (batch_ && std::any_of(batch_->commands.begin(), batch_->commands.end(), is_for));
  }

  size_t waiting_parts() const {
    auto is_part = [](const Command& c) { return std::holds_alternative<Part>(c.item.value); };
    const auto waiting = std::count_if(pending_.begin(), pending_.end(), is_part);
    return static_cast<size_t>(waiting) +
           (batch_ ? std::count_if(batch_->commands.begin(), batch_->commands.end(), is_part) : 0);
  }

  // Drops the content for this entity that waits for longest, unless it has begun to leave.
  bool drop_oldest_content(uint8_t entity_id) {
    auto starts = [&](const Command& c) {
      const Part* part = std::get_if<Part>(&c.item.value);
      return part && c.item.entity_id == entity_id && part->index == 0;
    };
    const auto first = std::find_if(pending_.begin(), pending_.end(), starts);
    if (first == pending_.end()) return false;
    const auto count = std::get<Part>(first->item.value).count;
    pending_.erase(first, first + count);  // its parts came in one go
    return true;
  }

  bool empty() const { return !batch_ && pending_.empty(); }
  bool needs_batch() const { return !batch_ && !pending_.empty(); }
  bool has_more() const { return !pending_.empty(); }
  const std::optional<Batch>& batch() const { return batch_; }

  // Moves the oldest pending commands that fit one Set into the batch.
  void freeze(Seq id) {
    size_t size = 0;
    auto end = std::find_if(pending_.begin(), pending_.end(), [&](const Command& command) {
      size += encoded_size(command.item);
      return size > kMaxSetItems;
    });
    batch_ = Batch{id, std::vector<Command>(pending_.begin(), end)};
    pending_.erase(pending_.begin(), end);
  }

  // The newest setting per entity that the device has not confirmed.
  std::vector<ReportItem> settings() const {
    Batch newest;
    auto add_setting = [&](const Command& command) {
      if (!command.life.deadline) add(newest.commands, command);
    };
    if (batch_) std::for_each(batch_->commands.begin(), batch_->commands.end(), add_setting);
    std::for_each(pending_.begin(), pending_.end(), add_setting);
    return newest.items();
  }

  void confirm(Seq id) {
    if (batch_ && batch_->id == id) batch_.reset();
  }

  // Whoever turned it on may want something else by now.
  void device_restarted() {
    auto shorten = [](std::vector<Command>& commands) {
      for (Command& c : commands) {
        if (c.life.after_restart) c.life.deadline = c.life.after_restart;
      }
    };
    shorten(pending_);
    if (batch_) shorten(batch_->commands);
  }

  // Returns the entities of the commands that it drops.
  std::vector<uint8_t> drop_expired(uint64_t now) {
    std::vector<uint8_t> dropped;
    drop_everywhere([&](const Command& c) {
      const bool expired = c.life.deadline && now >= *c.life.deadline;
      if (expired) dropped.push_back(c.item.entity_id);
      return expired;
    });
    return dropped;
  }

  // Drops the commands whose control differs between the two descriptions.
  void keep_same_controls(const Description& before, const Description& after) {
    drop_everywhere([&](const Command& command) {
      const Entity* a = find_entity(before, command.item.entity_id);
      const Entity* b = find_entity(after, command.item.entity_id);
      return !a || !b || a->kind != b->kind || a->key != b->key || a->options != b->options ||
             !(a->range == b->range) || !(a->attributes == b->attributes);
    });
  }

 private:
  static void add(std::vector<Command>& commands, Command newest) {
    if (std::holds_alternative<Part>(newest.item.value)) {
      commands.push_back(std::move(newest));
      return;
    }
    const auto older = std::find_if(commands.begin(), commands.end(), [&](const Command& c) {
      return c.item.entity_id == newest.item.entity_id;
    });
    if (older != commands.end()) {
      const Attributes* before = std::get_if<Attributes>(&older->item.value);
      const Attributes* after = std::get_if<Attributes>(&newest.item.value);
      if (before && after) {
        Attributes both = *before;
        update_command(newest.kind, both, *after);
        newest.item.value = std::move(both);
      }
      commands.erase(older);
    }
    commands.push_back(std::move(newest));
  }

  template <class Predicate>
  static void drop_if(std::vector<Command>& commands, Predicate predicate) {
    commands.erase(std::remove_if(commands.begin(), commands.end(), predicate), commands.end());
  }

  template <class Predicate>
  void drop_everywhere(Predicate predicate) {
    drop_if(pending_, predicate);
    drop_from_batch(predicate);
  }

  template <class Predicate>
  void drop_from_batch(Predicate predicate) {
    if (!batch_) return;
    drop_if(batch_->commands, predicate);
    if (batch_->commands.empty()) batch_.reset();
  }

  std::optional<Batch> batch_;
  std::vector<Command> pending_;
};

}  // namespace e2m
