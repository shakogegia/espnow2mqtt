// Several bridges on one broker. The last test makes up random homes: E2M_HOMES=20000 tries more of
// them, and E2M_FIRST_HOME=1234 E2M_HOMES=1 only number 1234, and says what happens in it.

#include <cstdio>
#include <cstdlib>
#include <deque>
#include <map>
#include <memory>
#include <random>
#include <set>

#include "bridge_rig.h"
#include "espnow2mqtt/backup.h"
#include "topics.h"

using namespace e2m;
using namespace rig;

namespace {

const Mac kLow = {0x34, 0x85, 0x18, 0x00, 0x00, 0x01};
const Mac kHigh = {0x34, 0x85, 0x18, 0x00, 0x00, 0x02};
const BackupKey kKey = {1, 2, 3, 4};

// The program that a board runs, and its flash.
struct Board {
  BridgeId id;
  bool may_rename = true;
  bool backup = false;
  uint32_t epoch = 10;  // the highest that a boot has reserved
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

  Board& add(const Mac& mac, const std::vector<rig::Device>& devices = {},
             const std::string& name = kDefaultBridgeName) {
    Board& board = boards.emplace_back(Board{BridgeId(mac, name)});
    for (const rig::Device& d : devices) board.devices[d.mac] = {d.key, d.description};
    return board;
  }

  void boot(Board& board) {
    board.bridge = std::make_unique<Bridge>(board.id, board.epoch + 1, now, board.may_rename);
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

constexpr uint32_t kLong = 10000;

}  // namespace

TEST(bridge_names_can_not_be_mistaken_for_other_topics) {
  for (const char* name : {"bridge", "garage", "bridge_0d0e0f", "a", "2", "firmware_2", "1234567890123"}) {
    CHECK(valid_bridge_name(name));
  }
  for (const char* name : {"", "Garage", "a/b", "a+", "#", "a b", "ä", "firmware", "246f28a1b2c3",
                           "a12345678901234567890123456789012"}) {
    CHECK(!valid_bridge_name(name));
  }
  CHECK_EQ(bridge_name_from(kBridge), std::string("bridge_0d0e0f"));
  CHECK(valid_bridge_name(bridge_name_from(kBridge)));
}

TEST(a_bridge_knows_the_part_of_its_own_topics) {
  const BridgeId garage(kBridge, "garage");
  for (const char* part : {kClaimPart, kPermitJoinPart, kBackupPart}) {
    CHECK_EQ(std::string(garage.part_of(garage.topic(part))), std::string(part));
  }
  // Of another bridge, of one whose name only starts or ends the same, of a device, and no part
  for (const char* topic : {"espnow2mqtt/bridge/claim", "espnow2mqtt/garage_2/claim",
                            "espnow2mqtt/gar/age/claim", "espnow2mqtt/246f28a1b2c3/owner",
                            "espnow2mqtt/garage/", "espnow2mqtt/garage", "espnow2mqtt/garageXclaim",
                            "homeassistant/garage/claim", "garage/claim", ""}) {
    CHECK(garage.part_of(topic).empty());
  }
}

TEST(claims_and_owners_survive_the_trip_and_garbage_does_not) {
  const std::optional<Claim> claim = parse_claim(claim_text({kBridge, true}));
  REQUIRE(claim.has_value());
  CHECK(claim->bridge == kBridge && claim->answer);
  CHECK_EQ(claim_text({kBridge}), std::string("3485180d0e0f ask"));
  for (const char* text : {"", "ask", "3485180d0e0f", "3485180d0e0f ", "3485180d0e0f maybe",
                           "3485180d0e0 ask", "zz85180d0e0f ask", "3485180d0e0f ask "}) {
    CHECK(!parse_claim(text));
  }
  const std::string text = owner_text({kBridge, 4294967295u, 0x0123456789abcdefu});
  CHECK_EQ(text, std::string("3485180d0e0f 4294967295 0123456789abcdef"));
  const std::optional<Owner> owner = parse_owner(text);
  REQUIRE(owner.has_value());
  CHECK(owner->bridge == kBridge && owner->epoch == 4294967295u &&
        owner->key_mark == 0x0123456789abcdefu);
  for (const char* bad : {"", "announce", "3485180d0e0f 1", "3485180d0e0f x 1", "3485180d0e0f 1 ",
                          "3485180d0e0f 4294967296 1", "3485180d0e0f -1 1", "3485180d0e0f 1 1 1"}) {
    CHECK(!parse_owner(bad));
  }
  CHECK(parse_owner_topic("espnow2mqtt/246f28a1b2c3/owner") == kClose.source);
  CHECK(!parse_owner_topic("espnow2mqtt/246f28a1b2c3/ownex"));
  CHECK(!parse_owner_topic("espnow2mqtt/246f28a1b2cx/owner"));
}

TEST(the_mark_of_a_key_differs_and_does_not_have_the_key) {
  const Key key = hall_device().key;
  CHECK(key_mark(key) != key_mark(other_device().key));
  CHECK_EQ(key_mark(key), key_mark(key));
  CHECK(owner_text({kBridge, 1, key_mark(key)}).find("0102030405060708") == std::string::npos);
}

TEST(a_second_bridge_renames_itself_and_the_first_stays_online) {
  Broker broker;
  Board& first = broker.add(kHigh);  // also if its address is the higher one
  broker.boot(first);
  broker.run(kLong);
  Board& second = broker.add(kLow);
  broker.boot(second);
  broker.run(kLong);
  CHECK_EQ(second.id.name, std::string("bridge_000001"));
  CHECK_EQ(second.restarts, 1);
  CHECK_EQ(first.id.name, std::string("bridge"));
  CHECK_EQ(first.restarts, 0);
  // Each has its own state and its own device in Home Assistant
  CHECK(broker.retained.count("espnow2mqtt/bridge/state") == 1);
  CHECK(broker.retained.count("espnow2mqtt/bridge_000001/state") == 1);
  CHECK(broker.retained[bridge_discovery_topic(kLow)].find("ESP-NOW Bridge bridge_000001") !=
        std::string::npos);

  broker.publish({"espnow2mqtt/bridge/availability", "offline", true, true});
  broker.run(100);
  CHECK_EQ(broker.retained["espnow2mqtt/bridge/availability"], std::string("online"));
}

TEST(two_bridges_that_start_together_agree_on_one) {
  for (bool low_first : {true, false}) {
    Broker broker;
    Board& a = broker.add(low_first ? kLow : kHigh);
    Board& b = broker.add(low_first ? kHigh : kLow);
    broker.boot(a);
    broker.boot(b);
    broker.run(kLong);
    CHECK_EQ(a.restarts + b.restarts, 1);
    CHECK_EQ((low_first ? a : b).id.name, std::string("bridge"));
    CHECK_EQ((low_first ? b : a).id.name, std::string("bridge_000002"));
  }
}

TEST(a_name_from_the_yaml_stays_and_the_log_says_that_it_is_taken) {
  Broker broker;
  Board& first = broker.add(kLow, {}, "garage");
  Board& second = broker.add(kHigh, {hall_device()}, "garage");
  first.may_rename = second.may_rename = false;
  broker.boot(first);
  broker.run(kLong);
  const std::string state = broker.retained["espnow2mqtt/garage/state"];
  broker.boot(second);
  broker.run(kLong);
  CHECK_EQ(second.restarts, 0);
  CHECK(!second.news.empty() && second.news.back().find("has the name garage") != std::string::npos);
  CHECK(second.subscribed.count("espnow2mqtt/garage/set/permit_join") == 0);
  CHECK(first.subscribed.count("espnow2mqtt/garage/set/permit_join") == 1);
  // Its devices work
  Device hall = hall_device();
  CHECK(broker.hears(second, hall));
  CHECK_EQ(broker.retained["espnow2mqtt/garage/state"], state);
}

TEST(a_bridge_works_if_its_claim_gets_no_echo) {
  Device device = hall_device();
  Bridge bridge(kBridge, kBridgeEpoch, 0);
  bridge.restore({device.mac, {device.key, device.description}});
  bridge.on_mqtt_connected(kNow);
  int asked = 0;
  for (uint64_t now = kNow; now < kNow + 2990; now += 10) asked += bridge.tick(now).publish.size();
  CHECK_EQ(asked, 5);
  CHECK(bridge.tick(kNow + 3000).publish.size() > 0);
  CHECK(!receive(bridge, device.report(Report{}), kNow + 3010).refused);
}

TEST(a_device_can_pair_with_another_bridge_while_both_run) {
  Broker broker;
  Device device = hall_device();
  Board& old_home = broker.add(kLow, {device});
  Board& new_home = broker.add(kHigh, {}, "garage");
  broker.boot(old_home);
  broker.boot(new_home);
  broker.run(kLong);
  CHECK(broker.hears(old_home, device));

  const Device paired = broker.pair(new_home, device);
  CHECK(!(paired.key.bytes == device.key.bytes));
  broker.run(1000);
  CHECK_EQ(old_home.bridge->device_count(), 0u);
  CHECK_EQ(new_home.bridge->device_count(), 1u);
  CHECK_EQ(broker.owner_of(device), mac_text(kHigh));
  CHECK(broker.shown_by(device, new_home));

  // Also after the next connect, before the device says something
  broker.cut(new_home);
  broker.connect(new_home);
  broker.log.clear();
  broker.run(kLong);
  CHECK(std::any_of(broker.log.begin(), broker.log.end(), [&](const Publish& p) {
    return p.topic == discovery_topic(device.mac);
  }));
}

TEST(a_device_moves_to_the_bridge_that_paired_it_last) {
  Broker broker;
  Device device = hall_device();
  Board& old_home = broker.add(kLow, {device});
  Board& new_home = broker.add(kHigh, {}, "garage");
  broker.boot(old_home);
  broker.boot(new_home);
  broker.run(kLong);
  CHECK(broker.hears(old_home, device));
  CHECK_EQ(broker.owner_of(device), mac_text(kLow));
  CHECK(broker.shown_by(device, old_home));

  // The new home knows it with a new key
  broker.cut(new_home);
  Device paired = device;
  paired.key = other_device().key;
  new_home.devices[device.mac] = {paired.key, paired.description};
  broker.boot(new_home);
  broker.run(kLong);
  CHECK(broker.hears(new_home, paired));
  broker.run(1000);
  CHECK_EQ(broker.owner_of(device), mac_text(kHigh));
  CHECK(broker.shown_by(device, new_home));
  CHECK_EQ(old_home.bridge->device_count(), 0u);
  CHECK(!listens_to(old_home.subscribed, "espnow2mqtt/246f28a1b2c3/set/e2m_forget"));
  CHECK(listens_to(new_home.subscribed, "espnow2mqtt/246f28a1b2c3/set/e2m_forget"));

  // A restart of the old home changes nothing in Home Assistant
  broker.cut(old_home);
  broker.boot(old_home);
  broker.log.clear();
  broker.run(kLong);
  for (const Publish& p : broker.log) CHECK(p.topic != discovery_topic(device.mac));
  CHECK_EQ(broker.owner_of(device), mac_text(kHigh));

  // The new home forgets it, and nothing of it stays
  broker.carry_out(new_home, new_home.bridge->on_mqtt_message(
                                 "espnow2mqtt/246f28a1b2c3/set/e2m_forget", "PRESS", broker.now));
  broker.run(1000);
  CHECK(broker.retained.count(owner_topic(device.mac)) == 0);
  CHECK(broker.retained.count(discovery_topic(device.mac)) == 0);
}

TEST(a_device_that_its_new_bridge_forgets_does_not_come_back_with_the_old_one) {
  Broker broker;
  Device device = hall_device();
  Board& old_home = broker.add(kLow, {device});
  Board& new_home = broker.add(kHigh, {}, "garage");
  broker.boot(old_home);
  broker.boot(new_home);
  broker.run(kLong);
  broker.pair(new_home, device);
  broker.run(1000);
  CHECK_EQ(old_home.devices.size(), 1u);  // in case that the owner message is wrong

  broker.publish({"espnow2mqtt/246f28a1b2c3/set/e2m_forget", "PRESS", false, true});
  broker.run(1000);
  CHECK(new_home.devices.empty());
  CHECK(old_home.devices.empty());
  broker.cut(old_home);
  broker.boot(old_home);
  broker.run(kLong);
  CHECK(broker.retained.count(discovery_topic(device.mac)) == 0);
}

TEST(a_device_that_was_forgotten_while_its_old_bridge_was_off_does_not_come_back) {
  Broker broker;
  Device device = hall_device();
  Board& old_home = broker.add(kLow, {device});
  Board& new_home = broker.add(kHigh, {}, "garage");
  broker.boot(old_home);
  broker.boot(new_home);
  broker.run(kLong);
  broker.pair(new_home, device);
  broker.run(1000);

  broker.cut(old_home);
  broker.publish({"espnow2mqtt/246f28a1b2c3/set/e2m_forget", "PRESS", false, true});
  broker.run(1000);
  broker.boot(old_home);
  broker.run(kLong);
  CHECK(broker.retained.count(discovery_topic(device.mac)) == 0);

  // But the key is there in case that the device is still ours
  CHECK_EQ(old_home.devices.size(), 1u);
  CHECK(broker.hears(old_home, device));
  CHECK(broker.shown_by(device, old_home));
}

TEST(a_device_that_comes_back_is_still_there_after_a_restart) {
  Broker broker;
  Device device = hall_device();
  Board& old_home = broker.add(kLow, {device});
  Board& new_home = broker.add(kHigh, {}, "garage");
  broker.boot(old_home);
  broker.boot(new_home);
  broker.run(kLong);
  broker.pair(new_home, device);
  CHECK(broker.hears(old_home, device));  // it never took the new key
  broker.run(1000);
  broker.cut(new_home);
  broker.cut(old_home);
  broker.retained.clear();
  broker.boot(old_home);
  broker.run(kLong);
  CHECK(broker.shown_by(device, old_home));
}

TEST(a_device_is_not_shown_by_its_old_bridge_after_the_broker_lost_everything) {
  Broker broker;
  Device device = hall_device();
  Board& old_home = broker.add(kLow, {device});
  Board& new_home = broker.add(kHigh, {}, "garage");
  broker.boot(old_home);
  broker.boot(new_home);
  broker.run(kLong);
  device = broker.pair(new_home, device);
  broker.run(1000);

  broker.cut(old_home);
  broker.cut(new_home);
  broker.retained.clear();
  broker.connect(new_home);
  broker.run(kLong);
  broker.boot(old_home);
  broker.run(kLong);
  CHECK(broker.shown_by(device, new_home));
  broker.cut(old_home);
  CHECK(broker.hears(new_home, device));
  broker.run(1000);
  CHECK(broker.shown_by(device, new_home));
}

TEST(an_old_packet_does_not_take_a_device_back) {
  Broker broker;
  Device device = hall_device();
  Board& old_home = broker.add(kLow, {device});
  broker.boot(old_home);
  broker.run(kLong);
  CHECK(broker.hears(old_home, device));
  const Bytes held = device.report(Report{{{1, 2.0f}}});  // only a measurement
  broker.run(kLong);
  broker.publish({owner_topic(device.mac), owner_text({kHigh, 1, 1234}), true, true});
  broker.run(1000);
  CHECK_EQ(old_home.bridge->device_count(), 0u);

  broker.carry_out(old_home, old_home.bridge->receive(held, kClose, broker.now));
  broker.run(1000);
  CHECK_EQ(old_home.bridge->device_count(), 0u);
  CHECK_EQ(broker.owner_of(device), mac_text(kHigh));
}

TEST(a_device_whose_owner_message_is_wrong_comes_back) {
  Broker broker;
  Device device = hall_device();
  Board& home = broker.add(kLow, {device});
  broker.retained[owner_topic(device.mac)] = owner_text({kHigh, 99, 1234});
  broker.boot(home);
  broker.run(kLong);
  CHECK_EQ(home.bridge->device_count(), 0u);
  CHECK(broker.retained.count(discovery_topic(device.mac)) == 0);
  CHECK_EQ(home.devices.size(), 1u);
  // Only a device that has this key can send this
  CHECK(broker.hears(home, device));
  broker.run(1000);
  CHECK_EQ(home.bridge->device_count(), 1u);
  CHECK(broker.shown_by(device, home));
  CHECK_EQ(broker.owner_of(device), mac_text(kLow));
}

TEST(an_old_board_that_comes_back_after_a_restore_gives_up_the_keys) {
  Broker broker;
  Device hall = hall_device();
  Device other = other_device();
  Board& old_board = broker.add(kLow, {hall, other});
  old_board.backup = true;
  broker.boot(old_board);
  broker.run(kLong);
  CHECK(broker.hears(old_board, hall));
  broker.cut(old_board);

  Board& new_board = broker.add(kHigh);
  new_board.backup = true;
  broker.boot(new_board);
  broker.run(kLong);
  CHECK_EQ(new_board.id.name, std::string("bridge"));
  CHECK_EQ(new_board.devices.size(), 2u);
  CHECK_EQ(new_board.restarts, 1);
  CHECK(broker.hears(new_board, hall));
  CHECK(broker.hears(new_board, other));

  broker.boot(old_board);
  broker.run(kLong);
  CHECK(old_board.devices.empty());
  CHECK_EQ(old_board.id.name, std::string("bridge_000001"));
  CHECK_EQ(new_board.bridge->device_count(), 2u);
  CHECK_EQ(broker.owner_of(hall), mac_text(kHigh));
  // And it can't restore them again, because the backup under its new name is its own
  broker.cut(old_board);
  broker.boot(old_board);
  broker.run(kLong);
  CHECK(old_board.devices.empty());
}

TEST(an_empty_bridge_restores_nothing_while_the_owner_of_the_backup_lives) {
  Broker broker;
  Board& home = broker.add(kHigh, {hall_device()});
  home.backup = true;
  broker.boot(home);
  broker.run(kLong);
  const std::string backup = broker.retained["espnow2mqtt/bridge/backup"];
  CHECK(!backup.empty());
  Board& second = broker.add(kLow);
  second.backup = true;
  broker.boot(second);
  broker.run(kLong);
  CHECK(second.devices.empty());
  CHECK_EQ(second.id.name, std::string("bridge_000001"));
  CHECK_EQ(broker.retained["espnow2mqtt/bridge/backup"], backup);
}

TEST(health_has_what_a_support_question_needs) {
  const Message message = health_message({kBridge, "garage"}, {90, 7, -61, 6, 120000, 3});
  CHECK_EQ(message.topic, std::string("espnow2mqtt/garage/health"));
  CHECK_EQ(message.payload,
           std::string(R"({"version":")") + kLibraryVersion +
               R"(","mac":"3485180d0e0f","uptime":90,"boots":7,"wifi_rssi":-61,"channel":6,)"
               R"("free_heap":120000,"devices":3,"max_devices":32,"max_links":64,"links_version":4,"connections":true})");
  CHECK(health_message(kBridge, {90, 7, -61, 6, 120000, 3, 42}).payload.find(R"("links_version":4,"connections":true,"temperature":42})") !=
        std::string::npos);
  BridgeHealth low;
  low.low_power = true;
  CHECK(health_message(kBridge, low).payload.find(R"("low_power":true})") != std::string::npos);
}

namespace {

struct RandomHome {
  static constexpr size_t kDevices = 3;
  static constexpr size_t kNobody = SIZE_MAX;

  Broker broker{};
  std::mt19937 random;
  bool tells;
  std::vector<rig::Device> devices{};
  std::vector<size_t> home = std::vector<size_t>(kDevices, kNobody);  // the bridge that paired it last
  std::vector<bool> has_power{};
  bool heard_all = true;  // no bridge was ever away, so each knows which devices were forgotten

  RandomHome(uint32_t number, bool tells) : random(number), tells(tells) {}

  uint32_t below(uint32_t end) { return random() % end; }
  bool one_in(uint32_t n) { return below(n) == 0; }

  void tell(const char* what, size_t which) {
    if (tells) std::printf("  %llu %s %zu\n", static_cast<unsigned long long>(broker.now), what, which);
  }

  void build() {
    for (size_t i = 0; i < kDevices; ++i) {
      rig::Device device = hall_device();
      device.mac[5] = static_cast<uint8_t>(0xc0 + i);
      devices.push_back(device);
    }
    const bool backups = one_in(2);
    const size_t bridges = 2 + below(2);
    for (size_t i = 0; i < bridges; ++i) {
      Mac mac = kLow;
      mac[5] = static_cast<uint8_t>(i + 1);
      Board& board = broker.add(mac, {}, one_in(3) ? "bridge_" + std::to_string(i) : kDefaultBridgeName);
      board.backup = backups && !one_in(3);
      has_power.push_back(true);
      broker.boot(board);
      broker.run(below(5000));
    }
    broker.run(kLong);
  }

  bool is_online(size_t i) { return has_power[i] && broker.boards[i].connected; }

  void boot(size_t i) {
    if (is_online(i)) broker.cut(broker.boards[i]);
    has_power[i] = true;
    broker.boot(broker.boards[i]);
  }

  void something_happens() {
    const size_t d = below(kDevices), b = below(static_cast<uint32_t>(broker.boards.size()));
    Board& board = broker.boards[b];
    switch (below(9)) {
      case 0:
      case 1:
        if (!is_online(b) || !board.bridge->has_name()) break;
        if (one_in(5)) {
          tell("the answer to a pairing gets lost, device", d);
          broker.try_to_pair(board, devices[d], true);
        } else if (const auto paired = broker.try_to_pair(board, devices[d])) {
          // Not if the bridge has it already, or is busy with another one
          tell("device", d);
          tell("  pairs with bridge", b);
          devices[d] = *paired;
          home[d] = b;
        }
        break;
      case 2:
      case 3:
        if (home[d] == kNobody || !has_power[home[d]]) break;
        tell("report of device", d);
        broker.hears(broker.boards[home[d]], devices[d]);
        break;
      case 4:
        if (!is_online(b)) break;
        tell("no connection for bridge", b);
        heard_all = false;
        broker.cut(board);
        break;
      case 5:
        if (!has_power[b] || board.connected) break;
        tell("connection for bridge", b);
        broker.connect(board);
        break;
      case 6:
        tell("start of bridge", b);
        boot(b);
        break;
      case 7:
        if (!has_power[b]) break;
        tell("no power for bridge", b);
        heard_all = false;
        if (board.connected) broker.cut(board);
        has_power[b] = false;
        break;
      case 8:
        if (one_in(4)) {
          tell("the broker loses everything", 0);
          broker.retained.clear();
          for (size_t i = 0; i < broker.boards.size(); ++i) {
            if (!is_online(i)) continue;
            broker.cut(broker.boards[i]);
            broker.connect(broker.boards[i]);
          }
        } else if (one_in(3)) {
          tell("somebody forgets device", d);
          broker.publish({forget_topic(d), "PRESS", false, true});
          if (home[d] != kNobody && listens_for(broker.boards[home[d]], d)) home[d] = kNobody;
        }
        break;
    }
    broker.run(one_in(3) ? below(12000) : below(400));
  }

  // From then on, all is well
  void calm_down() {
    for (size_t i = 0; i < broker.boards.size(); ++i) {
      if (!is_online(i)) has_power[i] ? broker.connect(broker.boards[i]) : boot(i);
      broker.run(below(3000));
    }
    broker.run(20000);
    for (int i = 0; i < 3; ++i) {
      for (size_t d = 0; d < kDevices; ++d) {
        if (home[d] != kNobody) broker.hears(broker.boards[home[d]], devices[d], 42);
      }
      broker.run(4000);
    }
  }

  std::string forget_topic(size_t d) const {
    return "espnow2mqtt/" + mac_text(devices[d].mac) + "/set/e2m_forget";
  }
  bool listens_for(const Board& board, size_t d) const {
    return board.connected && listens_to(board.subscribed, forget_topic(d));
  }

  void check() {
    std::set<std::string> names;
    for (const Board& board : broker.boards) {
      CHECK(board.bridge->has_name());
      CHECK(names.insert(board.id.name).second);
      CHECK_EQ(broker.retained[board.id.topic(kAvailabilityPart)], std::string("online"));
    }
    for (size_t d = 0; d < kDevices; ++d) {
      if (home[d] == kNobody) {
        if (heard_all) CHECK(broker.retained.count(discovery_topic(devices[d].mac)) == 0);
        continue;
      }
      const Board& its = broker.boards[home[d]];
      CHECK(its.devices.count(devices[d].mac) == 1);
      CHECK_EQ(broker.owner_of(devices[d]), mac_text(its.id.mac));
      CHECK(broker.shown_by(devices[d], its));
      CHECK_EQ(broker.retained["espnow2mqtt/" + mac_text(devices[d].mac) + "/state/temperature"],
               std::string("42"));
      for (const Board& board : broker.boards) CHECK_EQ(listens_for(board, d), &board == &its);
    }
  }
};

uint32_t setting(const char* name, uint32_t usual) {
  const char* value = std::getenv(name);
  return value ? static_cast<uint32_t>(std::strtoul(value, nullptr, 10)) : usual;
}

}  // namespace

TEST(every_device_stays_with_the_bridge_that_paired_it_last_in_random_homes) {
  const uint32_t first = setting("E2M_FIRST_HOME", 0), homes = setting("E2M_HOMES", 60);
  for (uint32_t number = first; number < first + homes; ++number) {
    const int failures = check::failures();
    RandomHome home(number, homes == 1);
    home.build();
    for (uint32_t left = 10 + home.below(40); left > 0; --left) home.something_happens();
    home.calm_down();
    home.check();
    if (check::failures() != failures) std::printf("  in the random home %u\n", number);
  }
}
