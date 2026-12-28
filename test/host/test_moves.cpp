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

TEST(the_epoch_after_a_move_is_above_all_that_had_the_key) {
  const auto after = [](uint32_t highest, uint32_t epoch, uint32_t may_use, uint32_t random) {
    return epoch_after_handover(highest, Offer{{}, {}, epoch, may_use}, random);
  };
  CHECK(*after(5000, 11, 1034, 0) == 5000u + 0x100000);
  CHECK(*after(5000, 11, 1034, 0xFFFFFFFF) == 5000u + 0x1FFFFF);
  // Many devices that move one after the other need only one jump
  CHECK(*after(5000, 5000 + 0x100000, 5000 + 0x100000 + 1023, 7) == 5000u + 0x100000);
  // Too close, so it has to be above what the new bridge may use too
  CHECK(*after(5000, 6000, 7023, 0) == 7023u + 0x100000);
  CHECK_ERROR(after(0xFE000000, 1, 1, 0), Error::OutOfCounters);
  CHECK_ERROR(after(1, 1, 0xFE000000, 0), Error::OutOfCounters);
}

// Three bridges, and messages that somebody holds back or makes up

namespace {

const Mac kAttic = {0x34, 0x85, 0x18, 0x00, 0x00, 0x03};
const std::string kToGarage = "espnow2mqtt/garage/move";

struct Three {
  Broker broker;
  rig::Device device = hall_device();
  rig::Device second = other_device();  // of the garage
  Board* house;
  Board* garage;
  Board* attic;

  Three() {
    house = &broker.add(kHouse, {device});
    garage = &broker.add(kGarage, {second}, "garage");
    attic = &broker.add(kAttic, {}, "attic");
    house->epoch = 5000;
    for (Board* board : {house, garage, attic}) {
      board->backup = true;
      broker.boot(*board);
    }
    broker.run(8000);
    device.peer_epoch = 5001;
    broker.hears(*house, device, 1);
    broker.run(1000);
    CHECK_EQ(broker.owner_of(device), mac_text(kHouse));
  }

  bool has(const Board* board) const { return board->devices.count(device.mac) != 0; }
  void order(const std::string& to) { broker.publish({kNode + "set/e2m_move", to, false, true}); }

  std::string last(const std::string& topic) const {
    std::string text;
    for (const Publish& p : broker.log) {
      if (p.topic == topic) text = p.payload;
    }
    return text;
  }
  std::string result() const { return last("espnow2mqtt/bridge/move_result"); }

  // Its messages about it, and those that the house would get, are lost
  void take_unheard(Board& taker, const std::string& name) {
    const std::string owner = broker.retained[owner_topic(device.mac)];
    order(name);
    for (int i = 0; i < 2000 && !has(&taker); ++i) broker.run(10);
    CHECK(has(&taker));
    broker.retained[owner_topic(device.mac)] = owner;
    house->inbox.clear();
    taker.connected = false;
    taker.bridge->on_mqtt_disconnected();
  }
  void take_and_vanish(Board& taker, const std::string& name) {
    take_unheard(taker, name);
    broker.run(20000);
    CHECK_EQ(result(), "246f28a1b2c3 " + name + " NoAnswer");
    CHECK(has(house));
  }
};

}  // namespace

TEST(a_bridge_that_took_a_device_unheard_never_shares_an_epoch_with_the_next_one) {
  for (const bool power_cut : {false, true}) {
    Three home;
    home.take_and_vanish(*home.garage, "garage");
    if (power_cut) {
      home.broker.boot(*home.house);
      home.broker.run(8000);
    }
    home.order("attic");
    home.broker.run(20000);
    CHECK_EQ(home.result(), std::string("246f28a1b2c3 attic moved"));
    CHECK(home.has(home.attic) && !home.has(home.house));
    CHECK(home.attic->epoch > home.garage->epoch);
    CHECK(home.attic->epoch - home.garage->epoch >= 0x100000 - kEpochBlock);
    // The last move counts, also for the one that comes back
    home.broker.connect(*home.garage);
    home.broker.run(20000);
    CHECK(home.has(home.attic) && !home.has(home.garage));
    CHECK_EQ(home.broker.owner_of(home.device), mac_text(kAttic));
  }
}

TEST(a_bridge_with_a_high_epoch_goes_above_one_that_took_the_device_unheard) {
  // Without the epochs of the attic, the house couldn't know that this one is too close
  Three home;
  home.take_and_vanish(*home.garage, "garage");
  home.attic->epoch = home.garage->epoch + 100;
  home.broker.boot(*home.attic);
  home.broker.run(8000);
  home.order("attic");
  home.broker.run(20000);
  CHECK(home.has(home.attic) && !home.has(home.house));
  CHECK(home.attic->epoch - home.garage->epoch >= 0x100000 - kEpochBlock);
}

TEST(a_bridge_of_an_earlier_move_that_comes_back_does_not_end_the_next_one_as_done) {
  for (const bool attic_has_it : {false, true}) {
    Three home;
    home.take_and_vanish(*home.garage, "garage");
    if (attic_has_it) {
      home.take_unheard(*home.attic, "attic");
    } else {
      home.attic->subscribed.erase("espnow2mqtt/attic/move");
      home.order("attic");
      home.broker.run(1000);
    }
    const uint32_t given = home.house->given_epoch;
    home.broker.connect(*home.garage);
    home.broker.run(4000);
    CHECK_EQ(home.result(), std::string("246f28a1b2c3 attic UnknownDevice"));
    CHECK(home.has(home.garage) && !home.has(home.house));
    CHECK(home.house->given_epoch == given);
    if (!attic_has_it) continue;
    // The house gets it back, while the attic may still use the key
    home.order("bridge");
    home.broker.run(20000);
    CHECK(home.has(home.house) && home.has(home.attic));
    CHECK(home.house->epoch > home.attic->epoch);
    CHECK(home.house->epoch - home.attic->epoch >= 0x100000 - 2 * kEpochBlock);
    home.broker.connect(*home.attic);
    home.broker.run(20000);
    CHECK(home.has(home.house) && !home.has(home.attic));
  }
}

TEST(a_bridge_does_not_give_and_take_at_the_same_time) {
  for (const bool gives_first : {false, true}) {
    Three home;
    const auto give = [&] {
      home.broker.publish({"espnow2mqtt/" + mac_text(home.second.mac) + "/set/e2m_move", "attic",
                           false, true});
    };
    if (gives_first) give();
    home.order("garage");
    if (!gives_first) {
      while (home.last("espnow2mqtt/bridge/move").rfind("ready", 0) != 0) home.broker.run(10);
      give();
    }
    home.broker.run(30000);
    const std::string second = home.last("espnow2mqtt/garage/move_result");
    CHECK_EQ(home.result(), std::string("246f28a1b2c3 garage ") + (gives_first ? "Busy" : "moved"));
    CHECK_EQ(second, mac_text(home.second.mac) + " attic " + (gives_first ? "moved" : "Busy"));
    // The other one works a moment later
    if (gives_first) {
      home.order("garage");
    } else {
      give();
    }
    home.broker.run(20000);
    CHECK(home.has(home.garage) && !home.has(home.house));
    CHECK(home.attic->devices.count(home.second.mac) == 1);
    CHECK(home.garage->devices.count(home.second.mac) == 0);
  }
}

TEST(a_bridge_refuses_an_epoch_that_is_too_close) {
  for (const uint32_t distance : {100u, 0x7FF00u, 0x100000u}) {
    Three home;
    home.broker.publish({kToGarage, "ask attic 246f28a1b2ff", false, true});
    home.broker.run(500);
    const std::string ready = home.last("espnow2mqtt/attic/move");
    const Result<Offer> offer = open_offer(kKey, ready.substr(ready.rfind(' ') + 1));
    REQUIRE_OK(offer);
    Handover handover;
    handover.challenge = offer->challenge;
    handover.mac = offer->mac;
    handover.key.bytes = {1};
    handover.epoch = offer->highest + distance;
    home.broker.publish({kToGarage, "give attic " + *seal_handover(kKey, handover), false, true});
    home.broker.run(500);
    const bool took = home.garage->devices.count(handover.mac) == 1;
    CHECK(took == (distance == 0x100000u));
    if (!took) {
      CHECK_EQ(home.last("espnow2mqtt/attic/move"),
               std::string("refused garage 246f28a1b2ff BadValue"));
    }
  }
}

TEST(a_new_bridge_from_the_backup_goes_above_one_that_took_the_device_unheard) {
  Three home;
  home.take_and_vanish(*home.garage, "garage");
  const std::string text = home.broker.retained["espnow2mqtt/bridge/backup"];
  const Result<Backup> backup = open_backup(kKey, text);
  REQUIRE_OK(backup);
  CHECK(backup->epoch + kEpochBlock > home.garage->epoch);
}

TEST(a_move_that_worked_costs_the_old_bridge_no_epochs) {
  Three home;
  const uint32_t before = home.house->epoch;
  home.order("garage");
  home.broker.run(20000);
  CHECK_EQ(home.result(), std::string("246f28a1b2c3 garage moved"));
  CHECK(home.house->epoch == before && home.house->given_epoch == 0);
  const Result<Backup> backup =
      open_backup(kKey, home.broker.retained["espnow2mqtt/bridge/backup"]);
  REQUIRE_OK(backup);
  CHECK(backup->epoch == before && backup->devices.empty());
}

TEST(a_handover_that_comes_late_is_of_no_use_however_often_somebody_asks) {
  Three home;
  home.order("garage");
  while (home.last("espnow2mqtt/bridge/move").rfind("ready", 0) != 0) home.broker.run(10);
  home.garage->subscribed.erase(kToGarage);  // somebody keeps each one back
  home.broker.run(12000);
  const std::string give = home.last(kToGarage);
  CHECK_EQ(give.substr(0, 5), std::string("give "));
  home.garage->subscribed.insert(kToGarage);
  for (int i = 0; i < 20; ++i) {
    home.broker.publish({kToGarage, "ask bridge 246f28a1b2c3", false, true});
    home.broker.run(1000);
  }
  home.broker.publish({kToGarage, give, false, true});
  home.broker.run(1000);
  CHECK(!home.has(home.garage) && home.has(home.house));
}

TEST(nobody_can_keep_a_bridge_silent) {
  Three home;
  home.garage->subscribed.erase(kToGarage);
  const auto ready = [](uint8_t number, const BackupKey& key) {
    const Offer offer{{number}, hall_device().mac, 1, 1024};
    return Publish{"espnow2mqtt/bridge/move", "ready garage 246f28a1b2c3 " + *seal_offer(key, offer),
                   false, true};
  };
  // Without the key, it only ends the move
  home.order("garage");
  home.broker.run(500);
  home.broker.publish(ready(1, BackupKey{9}));
  home.broker.run(500);
  CHECK_EQ(home.result(), std::string("246f28a1b2c3 garage AuthFailed"));
  CHECK(home.house->given_epoch == 0);
  // With one that somebody kept, it takes no longer than any other move
  home.order("garage");
  home.broker.run(500);
  for (uint8_t i = 1; i <= 4; ++i) {
    home.broker.publish(ready(i, kKey));
    home.broker.run(3000);
  }
  CHECK_EQ(home.result(), std::string("246f28a1b2c3 garage NoAnswer"));
  const size_t before = home.broker.sent.size();
  home.broker.hears(*home.house, home.device, 42);
  CHECK(home.broker.sent.size() > before);
}

TEST(a_bridge_expects_one_device_at_a_time) {
  Three home;
  home.order("garage");
  while (home.last("espnow2mqtt/bridge/move").rfind("ready", 0) != 0) home.broker.run(10);
  home.broker.publish({kToGarage, "ask attic 246f28a1b2ff", false, true});
  home.broker.run(500);
  CHECK_EQ(home.last("espnow2mqtt/attic/move"), std::string("refused garage 246f28a1b2ff Busy"));
  home.broker.run(15000);
  CHECK_EQ(home.result(), std::string("246f28a1b2c3 garage moved"));
}

TEST(a_bridge_that_can_not_read_its_backup_takes_no_device) {
  Three home;
  Board& shed = home.broker.add({0x34, 0x85, 0x18, 0x00, 0x00, 0x09}, {}, "shed");
  shed.backup = true;
  const std::string topic = "espnow2mqtt/shed/backup";
  const Backup of_dead_bridge{{1, 2, 3, 4, 5, 6}, 77, {{other_device().mac, other_device().key}}};
  const std::string text = *seal_backup(BackupKey{9}, of_dead_bridge);
  home.broker.retained[topic] = text;
  home.broker.boot(shed);
  home.broker.run(8000);
  home.order("shed");
  home.broker.run(15000);
  CHECK_EQ(home.result(), std::string("246f28a1b2c3 shed UnreadableBackup"));
  CHECK_EQ(home.broker.retained[topic], text);
  CHECK(home.has(home.house));
}
