#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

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
  struct Command {
    ReportItem item;
    std::optional<uint64_t> deadline;  // nullopt for never, which makes it a setting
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

  // The newest command per entity wins, unless the older one is in a batch.
  void push(ReportItem item, std::optional<uint64_t> deadline) {
    drop_if(pending_, [&](const Command& c) { return c.item.entity_id == item.entity_id; });
    pending_.push_back(Command{std::move(item), deadline});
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
    std::vector<ReportItem> items;
    auto add = [&](const Command& command) {
      if (command.deadline) return;
      items.erase(std::remove_if(items.begin(), items.end(),
                                 [&](const ReportItem& item) {
                                   return item.entity_id == command.item.entity_id;
                                 }),
                  items.end());
      items.push_back(command.item);
    };
    if (batch_) std::for_each(batch_->commands.begin(), batch_->commands.end(), add);
    std::for_each(pending_.begin(), pending_.end(), add);
    return items;
  }

  void confirm(Seq id) {
    if (batch_ && batch_->id == id) batch_.reset();
  }

  void drop_expired(uint64_t now) {
    drop_everywhere([now](const Command& c) { return c.deadline && now >= *c.deadline; });
  }

  // Drops the commands whose control differs between the two descriptions.
  void keep_same_controls(const Description& before, const Description& after) {
    drop_everywhere([&](const Command& command) {
      const Entity* a = find_entity(before, command.item.entity_id);
      const Entity* b = find_entity(after, command.item.entity_id);
      return !a || !b || a->kind != b->kind || a->key != b->key || a->options != b->options ||
             !(a->range == b->range);
    });
  }

 private:
  template <class Predicate>
  static void drop_if(std::vector<Command>& commands, Predicate predicate) {
    commands.erase(std::remove_if(commands.begin(), commands.end(), predicate), commands.end());
  }

  template <class Predicate>
  void drop_everywhere(Predicate predicate) {
    drop_if(pending_, predicate);
    if (!batch_) return;
    drop_if(batch_->commands, predicate);
    if (batch_->commands.empty()) batch_.reset();
  }

  std::optional<Batch> batch_;
  std::vector<Command> pending_;
};

}  // namespace e2m
