#pragma once

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

#include "espnow2mqtt/description.h"
#include "espnow2mqtt/payloads.h"
#include "espnow2mqtt/report.h"

namespace e2m {

// Home Assistant's commands for one device. They leave in batches. A batch
// keeps its id and its items until the device confirms it, so the device can
// tell a resent batch from a new one and applies each command once.
class CommandQueue {
 public:
  struct Batch {
    Seq id;
    std::vector<ReportItem> items;
  };

  // The newest command per entity wins, unless the older one is in a batch.
  void push(ReportItem command) {
    drop_if(pending_, [&](const ReportItem& c) { return c.entity_id == command.entity_id; });
    pending_.push_back(std::move(command));
  }

  bool empty() const { return !batch_ && pending_.empty(); }
  bool needs_batch() const { return !batch_ && !pending_.empty(); }
  bool has_more() const { return !pending_.empty(); }
  const std::optional<Batch>& batch() const { return batch_; }

  // Moves the oldest pending commands that fit one Set into the batch.
  void freeze(Seq id) {
    size_t size = 0;
    auto end = std::find_if(pending_.begin(), pending_.end(), [&](const ReportItem& command) {
      size += encoded_size(command);
      return size > kMaxSetItems;
    });
    batch_ = Batch{id, std::vector<ReportItem>(pending_.begin(), end)};
    pending_.erase(pending_.begin(), end);
  }

  void confirm(Seq id) {
    if (batch_ && batch_->id == id) batch_.reset();
  }

  // Drops the commands whose control differs between the two descriptions.
  void keep_same_controls(const Description& before, const Description& after) {
    auto changed = [&](const ReportItem& command) {
      const Entity* a = find_entity(before, command.entity_id);
      const Entity* b = find_entity(after, command.entity_id);
      return !a || !b || a->kind != b->kind || a->key != b->key || a->options != b->options ||
             !(a->range == b->range);
    };
    drop_if(pending_, changed);
    if (!batch_) return;
    drop_if(batch_->items, changed);
    if (batch_->items.empty()) batch_.reset();
  }

 private:
  template <class Predicate>
  static void drop_if(std::vector<ReportItem>& items, Predicate predicate) {
    items.erase(std::remove_if(items.begin(), items.end(), predicate), items.end());
  }

  std::optional<Batch> batch_;
  std::vector<ReportItem> pending_;
};

}  // namespace e2m
