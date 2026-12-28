// A device that moves to another bridge: two bridges on one broker, and a real DeviceSession
// that finds the one that has it now.

#include <algorithm>
#include <functional>

#include "broker_rig.h"
#include "espnow2mqtt/device.h"

using namespace e2m;
using namespace rig;

namespace {

const Mac kHouse = {0x34, 0x85, 0x18, 0x00, 0x00, 0x01};
const Mac kGarage = {0x34, 0x85, 0x18, 0x00, 0x00, 0x02};
const std::string kNode = "espnow2mqtt/246f28a1b2c3/";

Description node() {
  Description d = hall_node();
  Entity relay = make_entity(3, EntityKind::Switch, "relay", "Relay");
  Entity led = make_entity(4, EntityKind::Switch, "led", "LED");
  led.entity_category = "config";
  d.entities.push_back(relay);
  d.entities.push_back(led);
  return d;
}

struct Home {
  Broker broker;
  Board* house = nullptr;
  Board* garage = nullptr;
  std::map<const Board*, uint8_t> channels;
  std::set<const Board*> in_reach;

  rig::Device secrets = hall_device();  // its key and its description
  DeviceConfig config;
  DeviceFlash flash;
  DeviceRtc rtc;
  std::optional<DeviceSession> session;
  uint8_t channel = 0;
  bool answers_get_lost = false;
  std::vector<ReportItem> commands;
  int presses = 0;

  std::map<std::pair<uint32_t, uint32_t>, Bytes> sealed;  // by the bridges, with the key
  size_t checked = 0;

  explicit Home(bool awake, uint8_t other_channel = 6) {
    secrets.set(node());
    house = &broker.add(kHouse, {secrets});
    garage = &broker.add(kGarage, {}, "garage");
    house->backup = garage->backup = true;
    house->epoch = 5000;
    channels = {{house, 1}, {garage, other_channel}};
    in_reach = {house, garage};
    broker.boot(*house);
    broker.boot(*garage);
    config.mac = secrets.mac;
    config.description = node();
    config.listening = awake;
    flash.key = secrets.key;
    flash.bridge = kHouse;
    flash.paired = 1;
    flash.channel = 1;
    broker.run(kSettled);
    start();
    run(1000);
    report(20);
    run(3000);
    CHECK_EQ(broker.owner_of(secrets), mac_text(kHouse));
  }

  static constexpr uint32_t kSettled = 8000;

  void start() {
    session.emplace(std::move(*DeviceSession::boot(config, flash)));
    channel = 0;
  }
  void sleep() {
    rtc = session->sleep();
    session.reset();
  }
  void wake() {
    session.emplace(std::move(*DeviceSession::wake(config, rtc)));
    channel = 0;
  }

  void report(float temperature) { CHECK(session->set_value(1, temperature).ok()); }
  void press() {
    ++presses;
    CHECK(session->add_event(2, 0).ok());
  }

  void carry_out(const DeviceEffects& effects) {
    if (effects.save) flash = *effects.save;
    commands.insert(commands.end(), effects.commands.begin(), effects.commands.end());
    if (effects.channel) channel = *effects.channel;
    if (!effects.send) return;
    const Frame frame = *effects.send;
    for (Board& board : broker.boards) {
      if (!board.connected || in_reach.count(&board) == 0 || channels[&board] != channel) continue;
      if (frame.to != kBroadcast && frame.to != board.id.mac) continue;
      const size_t before = broker.sent.size();
      broker.carry_out(board, board.bridge->receive(frame.bytes, {config.mac, -50}, broker.now));
      const std::vector<Frame> answers(broker.sent.begin() + before, broker.sent.end());
      if (answers_get_lost) continue;
      for (const Frame& answer : answers) hear(answer, board);
    }
  }

  void hear(const Frame& frame, const Board& board) {
    if (!session || frame.to != config.mac || channels[&board] != channel) return;
    carry_out(session->receive(frame.bytes, board.id.mac, broker.now));
  }

  // Two different packets with one key and one number would break the encryption
  void check_nonces() {
    for (; checked < broker.sent.size(); ++checked) {
      Bytes bytes = broker.sent[checked].bytes;
      const Result<Packet> packet = open(secrets.key, bytes);
      if (!packet) continue;
      const Seq& seq = packet->header.seq;
      const auto [known, is_new] = sealed.try_emplace({seq.epoch, seq.counter}, bytes);
      if (!is_new) CHECK(known->second == bytes);
    }
  }

  void run(uint32_t ms) {
    for (uint32_t i = 0; i < ms; i += 10) {
      const size_t before = broker.sent.size();
      broker.run(10);
      if (session) {
        // Nudges
        const std::vector<Frame> sent(broker.sent.begin() + before, broker.sent.end());
        for (const Frame& frame : sent) {
          for (const Board& board : broker.boards) {
            const Result<Header> header = peek_header(frame.bytes);
            if (header && header->origin == board.id.mac && in_reach.count(&board)) hear(frame, board);
          }
        }
        carry_out(session->tick(broker.now));
      }
      check_nonces();
    }
  }

  void order(const std::string& to, const std::string& more = "") {
    broker.publish({kNode + "set/e2m_move", to + more, false, true});
  }

  std::vector<std::string> said(const std::string& topic) const {
    std::vector<std::string> out;
    for (const Publish& p : broker.log) {
      if (p.topic == topic) out.push_back(p.payload);
    }
    return out;
  }
  std::string last_said(const std::string& topic) const {
    const std::vector<std::string> all = said(topic);
    return all.empty() ? "(nothing)" : all.back();
  }
  std::string result() const { return last_said("espnow2mqtt/bridge/move_result"); }

  bool has_key(const Board& board) const { return board.devices.count(config.mac) == 1; }

  // Everything works with this bridge, and the other one has nothing left
  void check_at(Board& board, const char* file, int line) {
    const int failures = check::failures();
    Board& other = &board == house ? *garage : *house;
    CHECK(has_key(board));
    CHECK(!has_key(other));
    CHECK_EQ(broker.owner_of(secrets), mac_text(board.id.mac));
    CHECK(broker.shown_by(secrets, board));
    CHECK(listens_to(board.subscribed, kNode + "set/relay"));
    CHECK(!listens_to(other.subscribed, kNode + "set/relay"));
    static float next = 100;
    if (!session) wake();
    report(++next);
    run(20000);
    CHECK_EQ(last_said(kNode + "state/temperature"), std::to_string(static_cast<int>(next)));
    commands.clear();
    broker.publish({kNode + "set/relay", "ON", false, true});
    run(1000);
    if (!config.listening) {
      sleep();
      wake();
      session->poll();
      run(4000);
    }
    CHECK_EQ(commands.size(), 1u);
    CHECK_EQ(flash.bridge == board.id.mac, true);
    if (check::failures() != failures) check::fail(file, line, "called from here");
  }
};

#define CHECK_AT(home, board) (home).check_at(*(home).board, __FILE__, __LINE__)

}  // namespace

TEST(a_device_that_is_always_on_moves_to_another_bridge) {
  for (const uint8_t channel : {1, 6}) {
    Home home(true, channel);
    home.order("garage");
    home.run(8000);
    CHECK_EQ(home.result(), std::string("246f28a1b2c3 garage moved"));
    // It has searched already, and not only at its next Hello
    CHECK(home.flash.bridge == kGarage);
    CHECK_AT(home, garage);
    // The key is still the one that the user allowed things for
    CHECK(parse_owner(home.broker.retained[owner_topic(home.config.mac)])->key_mark ==
          key_mark(home.secrets.key));
    for (const std::string& config : home.said(kHallTopic)) CHECK(!config.empty());
    home.order("bridge");
    home.run(8000);
    CHECK_AT(home, house);
  }
}

TEST(a_device_that_sleeps_moves_while_it_sleeps) {
  for (const uint8_t channel : {1, 6}) {
    Home home(false, channel);
    home.sleep();
    home.run(5000);
    home.order("garage");
    home.run(8000);
    // Home Assistant shows it there before it wakes
    CHECK(home.broker.shown_by(home.secrets, *home.garage));
    CHECK_EQ(home.broker.retained[reachable_topic(home.config.mac)], std::string("online"));
    CHECK_AT(home, garage);
  }
}

TEST(a_device_goes_back_if_its_new_bridge_is_out_of_reach) {
  Home home(true);
  home.in_reach.erase(home.garage);
  home.order("garage");
  home.run(4000);
  CHECK(home.has_key(*home.garage));
  home.run(20000);
  CHECK_AT(home, house);
}

TEST(a_device_that_sleeps_goes_back_after_it_searched_in_vain) {
  Home home(false);
  home.in_reach.erase(home.garage);
  home.sleep();
  home.order("garage");
  home.run(8000);
  CHECK(!home.has_key(*home.house));
  for (int i = 0; i < 3 && !home.has_key(*home.house); ++i) {
    home.wake();
    home.report(30);
    home.run(4000);
    home.sleep();
    home.run(60000);
  }
  CHECK_AT(home, house);
}

TEST(a_bridge_that_works_for_the_device_does_not_give_it_back) {
  for (const uint8_t channel : {1, 6}) {
    Home home(true, channel);
    home.order("garage");
    home.run(60000);
    home.order("bridge", " if_silent");
    home.run(8000);
    CHECK_EQ(home.said("espnow2mqtt/garage/move_result").size(), 0u);
    CHECK_AT(home, garage);
  }
}

// Somebody could record packets while the device looks for its bridge, and repeat them later
TEST(old_packets_do_not_bring_a_device_back) {
  Home home(true, 1);
  std::vector<Bytes> old;
  home.sleep();
  home.wake();
  rig::Device same = home.secrets;
  same.epoch = home.flash.epoch;
  same.peer_epoch = 5001;
  for (int i = 0; i < 2; ++i) old.push_back(same.report(Report{{{1, 9.0f}}}));
  home.report(21);
  home.run(500);
  home.order("garage");
  home.run(6000);
  home.sleep();
  for (int i = 0; i < 20; ++i) {
    for (const Bytes& frame : old) {
      home.broker.carry_out(*home.house, home.house->bridge->receive(frame, kClose, home.broker.now));
    }
    home.run(3000);
  }
  CHECK(home.has_key(*home.garage));
  CHECK(!home.has_key(*home.house));
}

TEST(a_press_during_a_move_counts_once) {
  for (uint32_t when = 0; when < 5000; when += 100) {
    for (const bool lost : {false, true}) {
      Home home(true, 1);
      home.order("garage");
      home.run(when);
      home.answers_get_lost = lost;
      home.press();
      home.run(200);
      home.answers_get_lost = false;
      home.run(15000);
      const size_t seen = home.said(kNode + "event/button").size();
      CHECK(seen <= 1);
      if (!lost) CHECK_EQ(home.has_key(*home.garage), true);
    }
  }
}

TEST(a_setting_that_waits_for_the_device_moves_with_it) {
  Home home(false);
  home.sleep();
  home.broker.publish({kNode + "set/led", "ON", false, true});
  home.run(100);
  home.order("garage");
  home.run(8000);
  // Also over a restart, because it is in the flash
  home.wake();
  home.commands.clear();
  home.session->poll();
  home.run(4000);
  REQUIRE(home.commands.size() == 1);
  CHECK_EQ(home.commands[0].entity_id, 4);
}

TEST(a_move_ends_with_one_bridge_whichever_message_gets_lost) {
  for (size_t lost = 0; lost < 6; ++lost) {
    Home home(true);
    size_t seen = 0;
    home.order("garage");
    for (int i = 0; i < 1500; ++i) {
      for (Board* board : {home.house, home.garage}) {
        auto& inbox = board->inbox;
        for (auto it = inbox.begin(); it != inbox.end(); ++it) {
          const bool is_move = it->first.find("/move") != std::string::npos;
          if (!is_move || seen > lost) continue;
          if (seen++ == lost) {
            inbox.erase(it);
            break;
          }
        }
      }
      home.run(10);
    }
    CHECK_AT(home, garage);
  }
}

TEST(a_move_survives_a_power_cut_at_any_time) {
  for (const bool of_house : {true, false}) {
    for (uint32_t when = 0; when < 4500; when += 50) {
      Home home(true, when % 100 ? 1 : 6);
      home.order("garage");
      home.run(when);
      Board& board = of_house ? *home.house : *home.garage;
      home.broker.cut(board);
      home.run(1000);
      home.broker.boot(board);
      home.run(40000);
      CHECK_EQ(home.has_key(*home.house) != home.has_key(*home.garage), true);
      if (home.has_key(*home.house)) {
        CHECK_AT(home, house);
      } else {
        CHECK_AT(home, garage);
      }
    }
  }
}

TEST(a_bridge_without_the_broker_during_a_move_does_no_harm) {
  for (const bool of_house : {true, false}) {
    for (uint32_t when = 0; when < 4500; when += 150) {
      Home home(true);
      home.order("garage");
      home.run(when);
      Board& board = of_house ? *home.house : *home.garage;
      home.broker.cut(board);
      home.run(20000);
      home.broker.connect(board);
      home.run(40000);
      if (home.has_key(*home.house)) {
        CHECK_AT(home, house);
      } else {
        CHECK_AT(home, garage);
      }
    }
  }
}

// Somebody who can read the broker keeps the message with the key, and sends it again later
TEST(an_old_handover_is_of_no_use) {
  Home home(true);
  home.order("garage");
  home.run(8000);
  std::vector<Publish> old;
  for (const Publish& p : home.broker.log) {
    if (p.topic == "espnow2mqtt/garage/move") old.push_back(p);
  }
  REQUIRE(!old.empty());
  home.order("bridge");
  home.run(8000);
  CHECK(home.has_key(*home.house));
  for (const Publish& p : old) {
    home.broker.publish(p);
    home.run(500);
  }
  home.run(20000);
  CHECK(!home.has_key(*home.garage));
  CHECK_AT(home, house);
  // Nor on the way of another move, because each one has a new challenge
  home.broker.publish({"espnow2mqtt/garage/move", "ask bridge 246f28a1b2c3", false, true});
  home.run(100);
  for (const Publish& p : old) {
    if (p.payload.rfind("give", 0) == 0) home.broker.publish(p);
  }
  home.run(1000);
  CHECK(!home.has_key(*home.garage));
}

TEST(the_messages_of_a_move_do_not_show_the_key) {
  Home home(true);
  home.order("garage");
  home.run(8000);
  const Handover handover{{1}, 2, home.config.mac, home.secrets.key, true, {3}, {4, 5}};
  const std::string text = *seal_handover(kKey, handover);
  const Result<Handover> same = open_handover(kKey, text);
  REQUIRE_OK(same);
  CHECK(same->key.bytes == handover.key.bytes);
  CHECK(same->stays_awake && same->mac == handover.mac && same->epoch == 2);
  CHECK(same->settings == handover.settings && same->description == handover.description);
  CHECK_ERROR(open_handover(BackupKey{7}, text), Error::AuthFailed);
  // A backup is no handover, and the other way around
  CHECK(!open_backup(kKey, text).ok());
  CHECK(!open_handover(kKey, *seal_backup(kKey, Backup{kHouse, 1, {}})).ok());
  const std::string key(home.secrets.key.bytes.begin(), home.secrets.key.bytes.end());
  for (const Publish& p : home.broker.log) CHECK(p.payload.find(key) == std::string::npos);
}

TEST(a_bridge_says_why_a_device_can_not_move) {
  const auto refused = [](const std::function<void(Home&)>& change, const std::string& to = "garage") {
    Home home(true);
    change(home);
    home.run(5000);
    home.order(to);
    home.run(9000);
    CHECK(home.has_key(*home.house));
    const std::string result = home.result();
    CHECK_AT(home, house);
    const size_t start = std::string("246f28a1b2c3 ").size() + to.size() + 1;
    return result.size() > start ? result.substr(start) : result;
  };
  CHECK_EQ(refused([](Home&) {}, "bridge"), std::string("BadValue"));
  CHECK_EQ(refused([](Home&) {}, "attic"), std::string("NoAnswer"));
  CHECK_EQ(refused([](Home& home) {
             home.garage->backup = false;
             home.broker.boot(*home.garage);
           }),
           std::string("NoBackupKey"));
  CHECK_EQ(refused([](Home& home) { home.garage->bridge->enable_backup(BackupKey{9}, true); }),
           std::string("AuthFailed"));
  CHECK_EQ(refused([](Home& home) { home.garage->bridge->set_free_memory([] { return 1000; }); }),
           std::string("NoMemory"));
  CHECK_EQ(refused([](Home& home) {
             for (size_t i = 0; i < kMaxDevices; ++i) {
               rig::Device other = other_device();
               other.mac[5] = static_cast<uint8_t>(i);
               home.garage->devices[other.mac] = {other.key, other.description};
             }
             home.broker.boot(*home.garage);
           }),
           std::string("TooManyDevices"));
}

TEST(the_epoch_after_a_move_is_above_what_the_old_bridge_uses) {
  CHECK(*epoch_after_handover(5000, 11, 0) == 5000u + 0x100000);
  CHECK(*epoch_after_handover(5000, 11, 0xFFFFFFFF) == 5000u + 0x1FFFFF);
  // Many devices that move one after the other need only one jump
  CHECK(*epoch_after_handover(5000, 5000 + 0x100000, 7) == 5000u + 0x100000);
  CHECK_ERROR(epoch_after_handover(0xFE000000, 1, 0), Error::OutOfCounters);
}
