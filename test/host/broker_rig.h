#pragma once

// Several bridges on one broker. Each has a flash that outlives its program.

#include <deque>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "bridge_rig.h"
#include "espnow2mqtt/backup.h"
#include "topics.h"

namespace rig {

inline const Mac kLow = {0x34, 0x85, 0x18, 0x00, 0x00, 0x01};
inline const Mac kHigh = {0x34, 0x85, 0x18, 0x00, 0x00, 0x02};
inline const BackupKey kKey = {1, 2, 3, 4};

// The program that a board runs, and its flash.
struct Board {
  BridgeId id;
  bool may_rename = true;
  bool backup = false;
  uint32_t epoch = 10;  // the highest that a boot has reserved
  uint32_t given_epoch = 0;
  std::map<Mac, SavedDevice> devices{};

  std::unique_ptr<Bridge> bridge{};
  bool connected = false;
  std::set<std::string> subscribed{};
  std::deque<std::pair<std::string, std::string>> inbox{};
  std::vector<std::string> news{};
  int restarts = 0;
};

struct Broker {
  std::map<std::string, std::string> retained;
  std::vector<Publish> log;
  std::deque<Board> boards;
  uint64_t now = kNow;
  std::vector<Frame> sent;  // by all bridges, in the order in which they left

  Board& add(const Mac& mac, const std::vector<rig::Device>& devices = {},
             const std::string& name = kDefaultBridgeName) {
    Board& board = boards.emplace_back(Board{BridgeId(mac, name)});
    for (const rig::Device& d : devices) board.devices[d.mac] = {d.key, d.description};
    return board;
  }

  void boot(Board& board) {
    board.bridge = std::make_unique<Bridge>(board.id, board.epoch + 1, now, board.may_rename);
    board.bridge->set_given_epoch(board.given_epoch);
    board.epoch += kEpochBlock;
    for (const auto& [mac, saved] : board.devices) board.bridge->restore({mac, saved});
    if (board.backup) board.bridge->enable_backup(kKey, board.devices.empty());
    board.connected = false;
    connect(board);
  }

  void connect(Board& board) {
    if (board.connected) board.bridge->on_mqtt_disconnected();
    board.subscribed.clear();
    board.inbox.clear();
    board.connected = true;
    publish({board.id.topic(kAvailabilityPart), "online", true, true});
    carry_out(board, board.bridge->on_mqtt_connected(now));
  }

  // The broker notices that the board is gone.
  void cut(Board& board) {
    board.connected = false;
    board.bridge->on_mqtt_disconnected();
    publish({board.id.topic(kAvailabilityPart), "offline", true, true});
  }

  void publish(const Publish& p) {
    log.push_back(p);
    if (p.retain) p.payload.empty() ? void(retained.erase(p.topic)) : void(retained[p.topic] = p.payload);
    for (Board& board : boards) {
      if (board.connected && listens_to(board.subscribed, p.topic)) {
        board.inbox.emplace_back(p.topic, p.payload);
      }
    }
  }

  void carry_out(Board& board, const Effects& effects) {
    if (effects.epoch) board.epoch = *effects.epoch;
    if (effects.given_epoch) board.given_epoch = *effects.given_epoch;
    board.news.insert(board.news.end(), effects.news.begin(), effects.news.end());
    for (const DeviceRecord& record : effects.save) board.devices[record.mac] = record.saved;
    for (const Mac& mac : effects.erase) board.devices.erase(mac);
    for (const std::string& topic : effects.unsubscribe) board.subscribed.erase(topic);
    clear_retained(retained, board.subscribed, effects.clear);
    for (const std::string& topic : effects.subscribe) {
      board.subscribed.insert(topic);
      each_retained(retained, topic, [&](const auto& found, const auto& payload) {
        board.inbox.emplace_back(found, payload);
      });
    }
    for (const Publish& p : effects.publish) publish(p);
    sent.insert(sent.end(), effects.send.begin(), effects.send.end());
    if (effects.rename) {
      board.id.name = *effects.rename;
      ++board.restarts;
      boot(board);
    } else if (effects.restore) {
      board.epoch = *epoch_after_restore(effects.restore->epoch, board.epoch, 1);
      for (const Backup::Device& d : effects.restore->devices) board.devices[d.mac] = {d.key, {}};
      ++board.restarts;
      boot(board);
    }
  }

  void run(uint32_t ms) {
    for (const uint64_t end = now + ms; now < end; now += 10) {
      for (Board& board : boards) {
        if (!board.connected) continue;
        if (!board.inbox.empty()) {
          const auto message = board.inbox.front();
          board.inbox.pop_front();
          carry_out(board, board.bridge->on_mqtt_message(message.first, message.second, now));
        } else {
          carry_out(board, board.bridge->tick(now));
        }
      }
    }
  }

  // The device sends a report. Returns whether the bridge used it.
  bool hears(Board& board, rig::Device& device, float value = 1) {
    auto report = [&] { return device.report(Report{{{1, value}}}); };
    Effects effects = exchange(*board.bridge, device, report, now);
    const Result<rig::Answer> answer = opened(device, effects);
    carry_out(board, effects);
    if (answer && answer->ack().describe_again) {
      carry_out(board, exchange(*board.bridge, device, [&] { return device.describe()[0]; }, now));
      effects = exchange(*board.bridge, device, report, now);
      carry_out(board, effects);
    }
    return !effects.refused;
  }

  // Returns the device with its new key, or nothing if it keeps the old one.
  std::optional<rig::Device> try_to_pair(Board& board, const rig::Device& device,
                                         bool answer_gets_lost = false) {
    Joiner joiner{device};
    carry_out(board, board.bridge->on_mqtt_message(board.id.topic(kPermitJoinPart), "ON", now));
    const Effects answer = board.bridge->receive(joiner.request(), kClose, now);
    if (answer_gets_lost || !joiner.accept(answer)) return std::nullopt;
    // The first one only tells it the epoch
    for (int i = 0; i < 2; ++i) {
      carry_out(board, exchange(*board.bridge, joiner.device,
                                [&] { return joiner.device.describe()[0]; }, now));
    }
    return joiner.device;
  }

  rig::Device pair(Board& board, const rig::Device& device) {
    const std::optional<rig::Device> paired = try_to_pair(board, device);
    CHECK(paired.has_value());
    return paired.value_or(device);
  }

  std::string owner_of(const rig::Device& device) {
    const std::optional<Owner> owner = parse_owner(retained[owner_topic(device.mac)]);
    return owner ? mac_text(owner->bridge) : "nobody";
  }

  // Which bridge Home Assistant asks whether the device is available
  bool shown_by(const rig::Device& device, const Board& board) {
    return retained[discovery_topic(device.mac)].find(board.id.topic(kAvailabilityPart)) !=
           std::string::npos;
  }
};

}  // namespace rig
