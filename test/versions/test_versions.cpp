// An old release and the code as it is now: every bridge has to work with every device,
// and an update or the way back must not lose a pairing.
#include <algorithm>
#include <deque>
#include <map>
#include <string>
#include <string_view>

#include "check.h"
#include "espnow2mqtt/base64.h"
#include "espnow2mqtt/firmware.h"
#include "espnow2mqtt/ownership.h"
#include "sides.h"
#include "signer.h"

namespace versions {
namespace {

enum class Version { Old, New };
using enum Version;

const Signer& owner() {
  static const Signer signer;
  return signer;
}

const std::string kDevice = "espnow2mqtt/246f28a1b2c3/";

// If an MQTT subscription covers a topic
bool covers(std::string_view filter, std::string_view topic) {
  while (true) {
    const std::string_view wanted = filter.substr(0, filter.find('/'));
    const std::string_view part = topic.substr(0, topic.find('/'));
    if (wanted == "#") return true;
    if (wanted != "+" && wanted != part) return false;
    if (wanted.size() == filter.size() || part.size() == topic.size()) {
      return wanted.size() == filter.size() && part.size() == topic.size();
    }
    filter.remove_prefix(wanted.size() + 1);
    topic.remove_prefix(part.size() + 1);
  }
}

// One bridge or two, one device, and the MQTT broker between the bridges and Home Assistant.
class Home {
 public:
  Home(Version bridge, Version device, bool stays_awake, const std::string& code = "") {
    start_.stays_awake = stays_awake;
    start_.pairing_code = code;
    start_.has_tag = old_release::kKnowsTags || (bridge == New && device == New);
    world_.now = 100000;
    world_.to_bridge = [this](const Raw& frame) {
      for (Connected* bridge : {&house_, &garage_}) {
        if (bridge->side) use(*bridge, bridge->side->receive(frame, world_.now));
      }
    };
    garage_.flash.is_garage = true;
    start_bridge(bridge);
    if (!code.empty()) publish({"espnow2mqtt/bridge/set/pairing_code", code});
    publish({"espnow2mqtt/bridge/set/permit_join", "ON"});
    start_device(device);
  }

  // With what it has in its flash, as after an update.
  void start_bridge(Version version) { start(house_, version); }

  // A second one, and the device moves there.
  void move_to_garage() {
    start(garage_, New);
    publish({kDevice + "set/e2m_move", "garage"});
    run(8000);
    CHECK_EQ(house_.flash.devices.size(), size_t{0});
    CHECK_EQ(garage_.flash.devices.size(), size_t{1});
  }

  void replace_bridge(Version version) {
    house_.flash = BridgeFlash{};
    start_bridge(version);
  }

  void start_device(Version version) {
    version_ = version;
    boot(false);
    run(8000);
    device_->sleep();  // a device that stays awake doesn't
    run(1000);
  }

  size_t saved_devices() const { return house_.flash.devices.size(); }

  // Everything that the device reports arrives.
  void check_report() {
    const int n = ++round_;
    const std::string number = std::to_string(n);
    published_.clear();
    world_.heard.clear();
    send_commands();
    // They wait for a device that sleeps.
    if (device_->is_asleep()) {
      run(100);
      boot(true);
    }
    device_->report(n);
    run(6000);

    check_published("state/temperature", std::to_string(20 + n));
    check_published("state/door", n % 2 ? "OFF" : "ON");
    check_published("state/info", "round " + number);
    check_published("state/level", std::to_string(10 + n));
    check_published("state/mode", "slow");
    check_published("state/lamp", "\"brightness\":" + std::to_string(50 + n));
    check_published("state/blind", "\"position\":" + std::to_string(10 + n));
    check_published("state/heating", "\"current_temperature\":19.5");
    check_published("state/note", "note " + number);
    check_published("event/press", n % 2 ? "single" : "double");
    if (start_.has_tag) check_published("event/tag", "04-A1-" + number);
    check_published("call", "light.toggle");

    CHECK_EQ(device_->is_asleep(), !start_.stays_awake);
    for (const std::string& problem : world_.problems) check::fail(__FILE__, __LINE__, problem);
    world_.problems.clear();
  }

  // So does everything that Home Assistant sends, and the bridge shows the result.
  void check_round() {
    check_report();
    const int n = round_;
    check_heard(n % 2 ? "relay off" : "relay on");
    check_heard("level " + std::to_string(400 + 10 * n) + "/10");
    check_heard("mode option 1");
    check_heard("lamp ");
    check_heard("heating ");
    check_heard("note from home " + std::to_string(n));
    check_heard("reset on");
    check_heard("light.desk is state " + std::to_string(n));
    check_published("state/level", std::to_string(40 + n));
    check_published("state/mode", "fast");
    check_published("state/lamp", "\"brightness\":7");
    check_published("state/heating", "\"temperature\":22.5");
  }

  // The device's button opens its own blind, if this is true. Returns whether that worked.
  bool press_opens_blind(const std::string& only_if) {
    e2m::Key key;
    const Raw& saved = house_.flash.devices.at(0).key;
    std::copy(saved.begin(), saved.end(), key.bytes.begin());
    std::string links = "e2m-links-1";
    for (const char* press : {"single", "double"}) {
      links += "\n246f28a1b2c3 " + e2m::mark_text(e2m::key_mark(key)) + " press 246f28a1b2c3 blind OPEN " + press + only_if;
    }
    publish({"espnow2mqtt/bridge/links", links, true});
    run(1000);
    check_report();
    return std::any_of(world_.heard.begin(), world_.heard.end(),
                       [](const std::string& line) { return line.starts_with("blind "); });
  }

  // The device gets a new firmware through the bridge.
  void check_update() {
    start_.update_key = e2m::to_base64(owner().public_key());
    start_device(version_);
    Raw image(30100);
    for (size_t i = 0; i < image.size(); ++i) image[i] = static_cast<uint8_t>(i * 7 + i / 256);
    release(image);
    run(1000);
    publish({kDevice + "set/e2m_update", "INSTALL"});
    if (device_->is_asleep()) {
      run(100);
      boot(true);
      device_->report(++round_);
    }
    for (int i = 0; i < 20000 && !world_.updated; ++i) run(1);
    CHECK(world_.updated);
    CHECK(world_.firmware == image);
    run(1000);
    check_published("update", "\"update_percentage\":100");
    for (const std::string& problem : world_.problems) check::fail(__FILE__, __LINE__, problem);
  }

 private:
  struct Connected {
    BridgeFlash flash;
    std::unique_ptr<BridgeSide> side;
    std::vector<std::string> subscriptions;
    std::deque<Message> inbox;
    bool restart = false;
  };

  void start(Connected& bridge, Version version) {
    bridge.side = version == Old ? old_release::make_bridge(bridge.flash, world_.now)
                                 : this_code::make_bridge(bridge.flash, world_.now);
    bridge.inbox.clear();
    bridge.subscriptions.clear();
    use(bridge, bridge.side->connect(world_.now));
    run(11000);
    if (std::exchange(bridge.restart, false)) start(bridge, version);
  }

  void release(const Raw& image) {
    e2m::Manifest manifest;
    manifest.product = "everything";
    manifest.version = "2.0.0";
    manifest.build = 2;
    manifest.size = static_cast<uint32_t>(image.size());
    e2m::Sha256 hash;
    hash.add(image);
    manifest.sha256 = *hash.finish();
    const e2m::Bytes unsigned_ = *encode(manifest);
    manifest.signature =
        owner().sign(e2m::ByteView(unsigned_).first(unsigned_.size() - manifest.signature.size()));
    const auto put = [this](const std::string& topic, e2m::ByteView data) {
      publish({topic, std::string(data.begin(), data.end()), true});
    };
    for (uint32_t i = 0; i * e2m::kFirmwareBlock < image.size(); ++i) {
      put(e2m::block_topic(manifest.product, manifest.build, i),
          e2m::ByteView(image).skip(i * e2m::kFirmwareBlock).first(e2m::kFirmwareBlock));
    }
    put(e2m::manifest_topic(manifest.product), *encode(manifest));
  }

  void boot(bool from_sleep) {
    device_.reset();
    world_.to_device.clear();
    DeviceStart start = start_;
    start.from_sleep = from_sleep;
    device_ = version_ == Old ? old_release::make_device(memory_, world_, start)
                              : this_code::make_device(memory_, world_, start);
  }

  void send_commands() {
    command("relay", round_ % 2 ? "OFF" : "ON");
    command("level", std::to_string(40 + round_));
    command("mode", "fast");
    command("lamp", "ON,brightness=7");
    command("heating", "temperature=22.5");
    command("note", "from home " + std::to_string(round_));
    command("reset", "PRESS");
    publish({"statestream/light/desk/state", "state " + std::to_string(round_), true});
  }

  void command(const std::string& key, const std::string& payload) {
    publish({kDevice + "set/" + key, payload});
  }

  void publish(const Message& message) {
    if (message.retain) retained_[message.topic] = message;
    for (Connected* bridge : {&house_, &garage_}) {
      const auto& filters = bridge->subscriptions;
      if (std::any_of(filters.begin(), filters.end(),
                      [&](const std::string& filter) { return covers(filter, message.topic); })) {
        bridge->inbox.push_back(message);
      }
    }
  }

  void use(Connected& bridge, const Output& output) {
    for (const std::string& topic : output.unsubscribe) std::erase(bridge.subscriptions, topic);
    for (const std::string& filter : output.subscribe) {
      bridge.subscriptions.push_back(filter);
      for (const auto& [topic, message] : retained_) {
        if (covers(filter, topic)) bridge.inbox.push_back(message);
      }
    }
    for (const Message& message : output.publish) {
      published_.push_back(message);
      publish(message);
    }
    for (const Raw& frame : output.send) world_.to_device.push_back(frame);
    bridge.restart |= output.restart;
  }

  void run(int ms) {
    for (; ms > 0 && !house_.restart && !garage_.restart; --ms, ++world_.now) {
      for (Connected* bridge : {&house_, &garage_}) {
        if (!bridge->side) continue;
        use(*bridge, bridge->side->tick(world_.now));
        if (bridge->inbox.empty()) continue;
        const Message message = bridge->inbox.front();
        bridge->inbox.pop_front();
        use(*bridge, bridge->side->message(message, world_.now));
      }
      if (device_ && !device_->is_asleep()) device_->loop();
    }
  }

  void check_published(const std::string& topic, const std::string& part) {
    for (const Message& message : published_) {
      if (message.topic == kDevice + topic && message.payload.find(part) != std::string::npos) return;
    }
    std::string got;
    for (const Message& message : published_) {
      if (message.topic == kDevice + topic) got += "\n    got " + message.payload;
    }
    check::fail(__FILE__, __LINE__, "round " + std::to_string(round_) + ": no " + part + " on " + topic + got);
  }

  void check_heard(const std::string& start) {
    std::string all;
    for (const std::string& line : world_.heard) {
      if (line.compare(0, start.size(), start) == 0) return;
      all += "\n    got " + line;
    }
    check::fail(__FILE__, __LINE__,
                "round " + std::to_string(round_) + ": the device never heard " + start + all);
  }

  Connected house_;
  Connected garage_;
  DeviceMemory memory_;
  DeviceWorld world_;
  DeviceStart start_;
  Version version_ = New;
  std::unique_ptr<DeviceSide> device_;
  std::map<std::string, Message> retained_;
  std::vector<Message> published_;
  int round_ = 0;
};

TEST(an_old_device_pairs_with_this_bridge) {
  for (bool stays_awake : {true, false}) {
    Home home(New, Old, stays_awake);
    REQUIRE(home.saved_devices() == 1);
    home.check_round();
    home.check_round();
  }
}

TEST(this_device_pairs_with_an_old_bridge) {
  for (bool stays_awake : {true, false}) {
    Home home(Old, New, stays_awake);
    REQUIRE(home.saved_devices() == 1);
    home.check_round();
    home.check_round();
  }
}

// The answer that a device from before 0.21.0 needs would tell an attacker enough to try codes
// at home, so such a device has to be updated before it pairs with a new bridge. An old bridge
// still gives that answer.
TEST(a_pairing_code_works_unless_only_the_device_is_old) {
  for (const char* code : {"204816", "0123456789abcdef"}) {
    for (Version bridge : {Old, New}) {
      for (Version device : {Old, New}) {
        Home home(bridge, device, true, code);
        const bool refused = bridge == New && device == Old && !old_release::kHidesShortCodes;
        CHECK_EQ(home.saved_devices(), refused ? size_t{0} : size_t{1});
        if (!refused) home.check_round();
      }
    }
  }
}

TEST(an_update_of_the_bridge_and_the_way_back_keep_the_device) {
  for (bool stays_awake : {true, false}) {
    Home home(Old, Old, stays_awake);
    home.check_round();
    home.start_bridge(New);
    home.check_round();
    home.start_bridge(Old);
    home.check_round();
  }
}

// An old bridge doesn't know what "if" means. It must not take the link for one that always runs.
TEST(an_old_bridge_never_runs_a_link_with_a_condition) {
  if (!old_release::kHasLinks) return;
  const std::string only_if = " | if time 00:00 23:59";
  Home home(Old, New, true);
  CHECK(home.press_opens_blind(""));
  CHECK(!home.press_opens_blind(only_if));
  // It still has the link after the update
  home.start_bridge(New);
  home.check_report();
  CHECK(home.press_opens_blind(only_if));
  home.start_bridge(Old);
  CHECK(!home.press_opens_blind(only_if));
}

TEST(an_update_of_the_device_and_the_way_back_keep_the_pairing) {
  for (Version bridge : {Old, New}) {
    for (bool stays_awake : {true, false}) {
      Home home(bridge, Old, stays_awake);
      home.check_round();
      home.start_device(New);
      home.check_round();
      home.start_device(Old);
      home.check_round();
    }
  }
}

// The one that asks for several chunks at a time has to get on with the one that knows only one.
TEST(firmware_gets_through_between_an_old_and_a_new_one) {
  for (const auto& [bridge, device] : {std::pair{Old, New}, std::pair{New, Old}}) {
    for (bool stays_awake : {true, false}) {
      Home home(bridge, device, stays_awake);
      home.check_update();
    }
  }
}

// Only the two bridges need to know how to do that
TEST(an_old_device_moves_to_another_bridge) {
  for (Version device : {Old, New}) {
    for (bool stays_awake : {true, false}) {
      Home home(New, device, stays_awake);
      home.check_round();
      home.move_to_garage();
      home.check_round();
      home.check_round();
    }
  }
}

TEST(a_new_bridge_restores_the_backup_of_an_old_one) {
  for (bool stays_awake : {true, false}) {
    Home home(Old, Old, stays_awake);
    home.check_round();
    home.replace_bridge(New);
    REQUIRE(home.saved_devices() == 1);
    home.check_report();  // the backup has only the keys, so the device describes itself again
    home.check_round();
  }
}

}  // namespace
}  // namespace versions
