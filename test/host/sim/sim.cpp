// Runs a real Bridge and several real DeviceSessions over a radio that loses,
// doubles, delays and reorders frames, while an attacker replays recorded
// frames and holds others back until later, every node crashes at any point and the applications block their
// loop. In half of the runs, some devices are out of the bridge's range and reach it
// through one or two others. Some boards are heard only or mostly at low power, and some have
// Long Range mode, which not every bridge hears. Checks
// after every step that
//
//   - no nonce seals two different contents under one key,
//   - every event reaches MQTT once if its device got the answer, and never twice,
//   - every command is applied at most once, in order, and the last one is applied
//     unless a reboot, a crash or a new pairing dropped it,
//   - a setting outlives a reboot of the bridge, and only then can come twice,
//   - values and states never go back, and end up equal on both sides,
//   - a message, an infrared signal or a picture arrives whole or not at all,
//   - a frame that was used once never has an effect again,
//   - an event, a call or a door that somebody held back never arrives late,
//   - a device gets only whole firmware that its owner signed, and never an older one,
//   - a new board that restores the backup knows every device,
//   - a lamp that follows a door goes on with it and off again some time after it,
//     also if it was out of reach meanwhile,
//   - a lost answer costs only time,
//   - nothing is left to do once the losses stop.
//
// Usage: sim <shard> <shards> [seed to trace]
// E2M_SIM_SEEDS sets how many seeds all shards run together, and E2M_SIM_FIRST where they start.

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "espnow2mqtt/bridge.h"
#include "espnow2mqtt/device.h"
#include "espnow2mqtt/firmware.h"
#include "espnow2mqtt/infrared.h"
#include "espnow2mqtt/links.h"

#include "../signer.h"
#include "../topics.h"

// The linker sends every call of e2m::ccm_seal() here (--wrap in the Makefile).
#define SEAL_SYMBOL "_ZN3e2m8ccm_sealERKNS_3KeyERKSt5arrayIhLm13EENS_8ByteViewES7_"
e2m::Result<e2m::Bytes> real_seal(const e2m::Key&, const e2m::Nonce&, e2m::ByteView,
                                  e2m::ByteView) asm("__real_" SEAL_SYMBOL);
e2m::Result<e2m::Bytes> watched_seal(const e2m::Key&, const e2m::Nonce&, e2m::ByteView,
                                     e2m::ByteView) asm("__wrap_" SEAL_SYMBOL);

using namespace e2m;

namespace {

uint64_t g_now = 0;
uint64_t g_seed = 0;
bool g_trace = false;
int g_failures = 0;

void trace(const char* format, ...) __attribute__((format(printf, 1, 2)));
void trace(const char* format, ...) {
  if (!g_trace) return;
  std::printf("%8llu  ", static_cast<unsigned long long>(g_now));
  va_list args;
  va_start(args, format);
  std::vprintf(format, args);
  va_end(args);
  std::printf("\n");
}

void violated(const char* format, ...) __attribute__((format(printf, 1, 2)));
void violated(const char* format, ...) {
  ++g_failures;
  std::printf("VIOLATED seed %llu at %llu ms: ", static_cast<unsigned long long>(g_seed),
              static_cast<unsigned long long>(g_now));
  va_list args;
  va_start(args, format);
  std::vprintf(format, args);
  va_end(args);
  std::printf("\n");
}

struct Random {
  uint64_t state;

  uint64_t next() {
    uint64_t z = (state += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
  }
  uint32_t below(uint32_t n) { return static_cast<uint32_t>(next() % n); }
  uint32_t between(uint32_t low, uint32_t high) { return low + below(high - low + 1); }
  bool chance(double p) { return static_cast<double>(next() >> 11) * 0x1p-53 < p; }
};

// How often each thing happened, to show that the runs exercise it.
struct Totals {
  uint64_t seals = 0, frames = 0, lost = 0, replays = 0, replays_of_used = 0, resyncs = 0;
  uint64_t replaced = 0, restored = 0;
  uint64_t bridge_reboots = 0, bridge_crashes = 0, device_sleeps = 0, device_cold = 0;
  uint64_t device_crashes = 0, mqtt_drops = 0, pairings = 0, forgets = 0;
  uint64_t events = 0, events_acked = 0, events_unsure = 0, events_unsure_seen = 0;
  uint64_t commands = 0, applied = 0, gave_up = 0, states = 0, nudges = 0;
  uint64_t passed_on = 0, far_answered = 0, choices = 0;
  uint64_t low_power = 0, distorted = 0, long_range = 0;
  uint64_t releases = 0, updates = 0, update_starts = 0, long_frames = 0, fast_frames = 0;
  uint64_t notes = 0, signals = 0, pictures = 0;
  uint64_t lamps_on = 0, lamps_checked = 0;
  uint64_t held = 0, refused_late = 0, refused_paired = 0;
};
Totals g_totals;

std::map<std::pair<std::array<uint8_t, 16>, Nonce>, Bytes> g_sealed;

struct Air {
  uint64_t at;
  uint8_t channel;
  Mac from;
  Mac to;
  Bytes bytes;
  bool long_range = false;
};

struct Settings {
  double loss, twice, slow, attack, crash, reboot, busy, hold;
  uint32_t delay_ms;
};

constexpr uint32_t kHeartbeatMs = 50 * 1000;
constexpr int kDirectAnswers = 8;  // as in device.cpp
constexpr uint32_t kLateMs = 6000;  // for a packet that can make something happen
const std::string kStateTopic = "espnow2mqtt/bridge/state";
const std::string kPermitJoinTopic = "espnow2mqtt/bridge/set/permit_join";
const std::string kPairingCodeTopic = "espnow2mqtt/bridge/set/pairing_code";
const std::string kLinksTopic = "espnow2mqtt/bridge/links";
const std::string kConnectionsTopic = "espnow2mqtt/bridge/connections";
const std::string kBackupTopic = "espnow2mqtt/bridge/backup";
constexpr BackupKey kBackupKey = {9, 9, 9};

// Signing takes long, so all runs share the releases. Any other signature is wrong.
struct Release {
  Bytes image;
  Bytes manifest;
  Bytes forged;
};

const Signer& owner() {
  static const Signer signer;
  return signer;
}

const Release& release_of(uint32_t build) {
  static std::map<uint32_t, Release> releases;
  auto [found, fresh] = releases.try_emplace(build);
  Release& release = found->second;
  if (!fresh) return release;
  Random content{build};
  release.image.resize(content.between(1, 9000));
  for (uint8_t& byte : release.image) byte = static_cast<uint8_t>(content.next());
  Manifest m;
  m.product = "sim";
  m.version = std::to_string(build);
  m.build = build;
  m.size = static_cast<uint32_t>(release.image.size());
  Sha256 hash;
  hash.add(release.image);
  m.sha256 = *hash.finish();
  const Bytes empty = *encode(m);
  m.signature = owner().sign(ByteView(empty).first(empty.size() - m.signature.size()));
  release.manifest = *encode(m);
  m.signature[5] ^= 1;
  release.forged = *encode(m);
  return release;
}

constexpr uint8_t kCount = 1, kDoor = 2, kButton = 3, kLevel = 4, kPress = 5, kLamp = 6;
constexpr uint8_t kNote = 7, kRemote = 8, kCamera = 10;

struct Node {
  DeviceConfig config;
  int version = 0;
  DeviceFlash flash;
  DeviceRtc rtc;
  std::optional<DeviceSession> session;
  uint8_t channel = 0;
  bool low_power = false;
  double lost_at_full_power = 0;  // on a board that distorts its own signal
  uint64_t wake_at = 0;
  uint64_t next_input = 0;
  uint64_t busy_until = 0;  // the application does something else
  std::vector<Air> inbox;   // meanwhile the frames wait
  uint32_t give_ups_in_a_row = 0;
  bool wants_pairing = true;
  bool will_hear_of_it = false;  // the user has pressed Forget, and the device doesn't know yet
  int place = 0;             // see World::distance()
  bool knows_route = true;   // false: like a device from before there were relays

  uint32_t build = 1;       // of the firmware that runs
  uint32_t next_build = 0;  // of the one that starts next, 0 for the same
  Bytes other;              // the partition that doesn't run

  // The application's own state.
  int count = 0;
  bool door = false;
  float level = 0;
  bool lamp = false;
  bool lamp_is_free = false;  // the user took away what sets it back
  std::optional<bool> lamp_wanted;  // the user has set it, and that counts more than a link
  bool report_all = true;

  // Bookkeeping for the checks.
  int events = 0;                 // issued, numbered from 0
  std::set<int> open;             // queued, not known to be answered
  std::set<int> unsure;           // the session gave up or crashed
  std::map<int, int> published;   // event -> how often
  int last_event_seen = -1;
  std::map<int, std::string> signals;  // event -> what Home Assistant has to get
  std::set<int> cut;  // a bridge that started again has lost the first parts of these
  int count_seen = -1;
  int note_seen = 0;
  int pictures = 0;  // taken, numbered from 1
  std::string picture_seen;
  std::string door_seen;
  std::string level_seen;
  int presses = 0;
  std::map<std::string, int> states;
  std::set<std::string> watched;
  std::unordered_set<std::string> used;
};

// What Home Assistant sends as a message, or a camera as a picture.
std::string content_of(int number, uint32_t max) {
  Random random{static_cast<uint64_t>(number)};
  std::string text = std::to_string(number) + ":";
  for (uint32_t left = random.below(max); left > 0; --left) {
    text += static_cast<char>('a' + random.below(26));
  }
  return text;
}

constexpr uint32_t kMaxNote = 900;
constexpr uint32_t kMaxSimPicture = 3000;

std::string text(const Bytes& bytes) { return std::string(bytes.begin(), bytes.end()); }

// The copies of a packet differ only in the tries, the ttl and the mode.
std::string packet_text(const Bytes& bytes) {
  Frame frame{{}, bytes};
  set_tries(frame.bytes, 0);
  set_ttl(frame.bytes, 0);
  set_long_range(frame, false);
  return text(frame.bytes);
}

class World {
 public:
  World(uint64_t seed, int device_count) : random_{seed * 7919 + 1} {
    settings_.loss = 0.05 * random_.below(9);
    settings_.twice = 0.05 * random_.below(5);
    settings_.slow = 0.02 * random_.below(3);
    settings_.attack = random_.below(4) * 0.004;
    settings_.crash = random_.below(3) * 0.01;
    settings_.reboot = random_.below(4) * 0.00002;
    settings_.busy = random_.below(3) * 0.0002;
    settings_.delay_ms = random_.between(1, 60);
    settings_.hold = random_.below(3) * 0.02;
    chooses_ = random_.below(3) * 0.0002;
    fast_loss_ = random_.below(3) * 0.5;
    long_loss_ = random_.below(3) * 0.5;
    code_ = random_.chance(0.5) ? "204816" : "";
    nodes_.resize(static_cast<size_t>(device_count));
    for (size_t i = 0; i < nodes_.size(); ++i) {
      Node& node = nodes_[i];
      node.config.mac = {0x02, 0, 0, 0, 0, static_cast<uint8_t>(i + 1)};
      node.config.listening = i % 2 == 1;
      node.config.pairing_code = code_;
      if (i % 3 != 2) node.config.update_key = owner().public_key();
      describe(node);
      node.wake_at = random_.below(500);
      node.config.relay = node.config.listening;
      node.config.can_lower_power = random_.chance(0.7);
      node.config.hears_while_storing = random_.chance(0.5);
      node.config.takes_long_frames = random_.chance(0.6);
      node.config.long_range = random_.chance(0.3);
      if (node.config.can_lower_power && random_.chance(0.4)) {
        node.lost_at_full_power = random_.chance(0.7) ? 1 : 0.8;
      }
    }
    bridge_hears_far_ = random_.chance(0.7);
    if (random_.chance(0.5)) spread_out();
    for (int i = 0; i < 6; ++i) set_home_state(i);
    if (random_.chance(0.6)) plan_links();
    boot_bridge();
    connect_at_ = g_now + 100;
  }

  void run() {
    const uint64_t end = g_now + 45000;
    while (g_now < end && g_failures == 0) {
      disturb();
      step();
    }
    calm();
    settle();
    if (g_failures == 0) check_lost_answers();
    if (g_failures == 0) check_lamps();
    if (g_failures == 0) final_checks();
    if (g_failures == 0) check_silence();
  }

 private:
  // Who hears whom

  // Everybody hears the places next to their own, and one more in Long Range mode. The bridge is at 0, and device 1 at 1
  // is the relay for those at 2. With four devices, one of those is a relay too.
  void spread_out() {
    nodes_[0].place = 2;
    nodes_[1].place = 1;
    if (nodes_.size() > 2) nodes_[2].place = 2;
    if (nodes_.size() > 3) {
      nodes_[2].place = 3;
      nodes_[3].place = 2;
    }
    for (size_t i = 0; i < nodes_.size(); i += 2) nodes_[i].knows_route = random_.chance(0.5);
  }

  // A user pairs a device near the bridge and then takes it to its place.
  static int place_of(const Node& node) { return node.wants_pairing ? 0 : node.place; }

  bool in_range(const Mac& from, int place, bool long_range) const {
    if (from == kAttacker) return true;
    int other = 0;
    for (const Node& node : nodes_) {
      if (node.config.mac == from) other = place_of(node);
    }
    return std::abs(other - place) <= (long_range ? 2 : 1);
  }

  // The lamps of the devices that listen follow the doors of others.
  void plan_links() {
    for (size_t source = 0; source < nodes_.size(); ++source) {
      for (size_t target = 1; target < nodes_.size(); target += 2) {
        if (source != target && random_.chance(0.7)) {
          plan_.push_back(Plan{source, target, random_.below(4)});
        }
      }
    }
  }

  // The user makes the links once all devices are there, and again after a new pairing.
  void make_links() {
    std::vector<ControlLink> links;
    for (const Plan& plan : plan_) {
      const Mac& source = nodes_[plan.source].config.mac;
      const auto known = bridge_flash_.find(source);
      if (known == bridge_flash_.end() || nodes_[plan.source].wants_pairing ||
          nodes_[plan.target].wants_pairing) {
        return;
      }
      links.push_back(ControlLink{source, key_mark(known->second.key), "door", "on",
                                  nodes_[plan.target].config.mac, "lamp",
                                  "ON+" + std::to_string(plan.seconds)});
    }
    std::string& there = broker_[kLinksTopic];
    const std::string text = links_text(links);
    if (there == text) return;
    free_lamps();
    there = text;
    trace("the user sets %zu links", links.size());
    if (listens_to(subscriptions_, kLinksTopic)) tell_bridge(kLinksTopic, text);
  }

  // The user chooses how some devices reach the bridge. That can be a way that doesn't work.
  void choose_connections() {
    std::string text;
    for (const Node& node : nodes_) {
      if (random_.chance(0.3)) continue;
      const Mac& radio = nodes_[random_.below(static_cast<uint32_t>(nodes_.size()))].config.mac;
      text += mac_text(node.config.mac) + "=" + (radio == node.config.mac ? "direct" : mac_text(radio)) + " ";
    }
    ++g_totals.choices;
    set_connections(text);
  }

  void set_connections(const std::string& text) {
    broker_[kConnectionsTopic] = text;
    trace("the user chooses the connections %s", text.c_str());
    if (listens_to(subscriptions_, kConnectionsTopic)) tell_bridge(kConnectionsTopic, text);
  }

  void free_lamps() {
    if (broker_[kLinksTopic].empty()) return;
    for (Node& node : nodes_) {
      node.lamp_is_free = true;
      node.lamp_wanted.reset();  // if it has not arrived, a bridge that starts again forgets it
    }
  }

  // Nothing but a link turns a lamp on. It is off if the door was open before its device
  // started.
  bool lamp_is_right(size_t target) const {
    const Node& node = nodes_[target];
    if (node.lamp_wanted) return node.lamp == *node.lamp_wanted;
    const bool door = std::any_of(plan_.begin(), plan_.end(), [&](const Plan& plan) {
      return plan.target == target && nodes_[plan.source].door;
    });
    return node.lamp_is_free || node.lamp == door || (door && !lamps_follow_);
  }

  // The bridge and its surroundings

  void boot_bridge() {
    bridge_channel_ = static_cast<uint8_t>(random_.chance(0.3) || bridge_channel_ == 0
                                               ? random_.between(1, 13)
                                               : bridge_channel_);
    const uint32_t epoch = bridge_epoch_ + 1;
    bridge_epoch_ += kEpochBlock;
    bridge_.emplace(bridge_mac_, epoch, g_now);
    bridge_->can_send(static_cast<uint8_t>(random_.below(kAllWays + 1)));
    for (const auto& [mac, saved] : bridge_flash_) bridge_->restore(DeviceRecord{mac, saved}, bridge_settings_[mac]);
    bridge_->restore_links(links_, open_links_);
    bridge_->enable_backup(kBackupKey, !owns_keys_);
    connected_ = false;
    subscriptions_.clear();
    to_bridge_.clear();
    trace("bridge boots with epoch %u on channel %u", epoch, bridge_channel_);
  }

  void reboot_bridge() {
    // Every command that no device has applied is gone, unless it is a setting.
    for (auto& [mac, sent] : commands_) {
      if (sent.saved < sent.last) sent.dropped_up_to = sent.last;
      if (!bridge_settings_[mac].empty()) ++sent.repeats[sent.saved];
    }
    for (Node& node : nodes_) {
      for (const auto& [n, text] : node.signals) {
        if (node.open.count(n) > 0) node.cut.insert(n);
      }
    }
    boot_bridge();
    connect_at_ = g_now + random_.between(1, random_.chance(0.2) ? 20000 : 500);
  }

  // The bridge dies for good. A new board has nothing but the backup key.
  void replace_bridge() {
    trace("another board takes the place of the bridge");
    ++g_totals.replaced;
    ++bridge_mac_[5];
    bridge_flash_.clear();
    bridge_settings_.clear();
    links_.clear();
    open_links_.clear();
    free_lamps();
    for (auto& [mac, sent] : commands_) sent.saved = 0;
    bridge_epoch_ = 0;
    owns_keys_ = false;
    reboot_bridge();
  }

  // The new keys replace nothing until all of them are in flash.
  void restore(const Backup& backup) {
    ++g_totals.restored;
    bridge_epoch_ = *epoch_after_restore(backup.epoch, bridge_epoch_,
                                         static_cast<uint32_t>(random_.next()));
    if (random_.chance(settings_.crash)) return reboot_bridge();
    for (const Backup::Device& device : backup.devices) {
      bridge_flash_[device.mac] = SavedDevice{device.key, {}};
      remember_again(device);
    }
    owns_keys_ = true;
    reboot_bridge();
  }

  void check_backup() {
    const Result<Backup> backup = open_backup(kBackupKey, broker_[kBackupTopic]);
    if (!backup || backup->devices.size() != bridge_flash_.size()) {
      return violated("the backup is not up to date");
    }
    for (const Backup::Device& device : backup->devices) {
      auto known = bridge_flash_.find(device.mac);
      if (known == bridge_flash_.end() || known->second.key.bytes != device.key.bytes) {
        violated("the backup has another key");
      }
    }
  }

  // Does what the bridge says, or crashes at any point of it.
  void carry_out(Effects effects) {
    if (effects.restore) return restore(*effects.restore);
    enum { kSave, kPublish, kSend, kDone };
    const bool anything = effects.epoch || effects.links || effects.open_links || !effects.settings.empty() || !effects.save.empty() ||
                          !effects.erase.empty() || !effects.publish.empty() || !effects.send.empty();
    const int stop = anything && random_.chance(settings_.crash)
                         ? static_cast<int>(random_.below(3))
                         : kDone;
    if (stop > kSave) {
      if (effects.epoch) bridge_epoch_ = *effects.epoch;
      for (const SettingsRecord& record : effects.settings) {
        bridge_settings_[record.mac] = record.settings;
        commands_[record.mac].saved = commands_[record.mac].last;
      }
      for (const DeviceRecord& record : effects.save) bridge_flash_[record.mac] = record.saved;
      if (!effects.save.empty()) owns_keys_ = true;
      if (effects.links) links_ = *effects.links;
      if (effects.open_links) open_links_ = *effects.open_links;
      for (const Mac& mac : effects.erase) {
        bridge_flash_.erase(mac);
        bridge_settings_.erase(mac);
      }
    }
    if (stop > kPublish) {
      for (const std::string& topic : effects.unsubscribe) subscriptions_.erase(topic);
      clear_retained(broker_, subscriptions_, effects.clear);
      for (const std::string& topic : effects.subscribe) {
        subscriptions_.insert(topic);
        each_retained(broker_, topic,
                      [&](const auto& found, const auto& payload) { tell_bridge(found, payload); });
      }
      for (const Publish& p : effects.publish) at_home(p);
    }
    if (stop > kSend) {
      for (Frame& frame : effects.send) send_from_bridge(frame, &frame == &effects.send.back());
    }
    if (stop != kDone) {
      trace("bridge crashes");
      ++g_totals.bridge_crashes;
      reboot_bridge();
    }
  }

  void tell_bridge(const std::string& topic, const std::string& payload) {
    if (!connected_) return;
    const uint64_t at = g_now + random_.between(2, 60);
    to_bridge_.push_back({to_bridge_.empty() ? at : std::max(at, to_bridge_.back().at), topic,
                          payload});
  }

  void step_bridge() {
    if (!connected_ && g_now >= connect_at_) {
      connected_ = true;
      trace("MQTT connects");
      carry_out(bridge_->on_mqtt_connected(g_now));
      return;
    }
    if (!to_bridge_.empty() && g_now >= to_bridge_.front().at) {
      const FromHome message = std::move(to_bridge_.front());
      to_bridge_.pop_front();
      if (!listens_to(subscriptions_, message.topic)) return;
      Effects effects = bridge_->on_mqtt_message(message.topic, message.payload, g_now);
      if (message.command && !effects.refused) {
        commands_[*message.command].last = message.number;
        ++g_totals.commands;
      }
      std::optional<Mac> forgotten;
      if (!effects.erase.empty()) {
        ++g_totals.forgets;
        forgotten = effects.erase[0];
        drop_commands(*forgotten);
        free_lamps();
      }
      g_totals.nudges += effects.send.size();
      carry_out(std::move(effects));
      // After a crash the bridge may still know it, and then nothing has changed for the device.
      if (forgotten && bridge_flash_.count(*forgotten) == 0) pair_again(*forgotten);
      return;
    }
    if (g_now % 10 == 0) carry_out(bridge_->tick(g_now));
  }

  void bridge_hears(const Air& air) {
    const std::string bytes = packet_text(air.bytes);
    const bool used = used_by_bridge_.count(bytes) > 0;
    if (used) ++g_totals.replays_of_used;
    const int rssi = -static_cast<int>(random_.between(30, 59));
    Effects effects = bridge_->receive(air.bytes, RadioInfo{air.from, rssi}, g_now);
    if (g_trace) {
      Result<Header> h = peek_header(air.bytes);
      trace("bridge hears type %d %u/%u peer %u from %02x: %s, publishes %zu%s",
            h ? static_cast<int>(h->type) : -1, h ? h->seq.epoch : 0, h ? h->seq.counter : 0,
            h ? h->peer_epoch : 0, air.from[5],
            effects.refused ? error_name(*effects.refused) : "ok", effects.publish.size(),
            used ? " (seen before)" : "");
    }
    if (effects.refused == Error::OtherEpoch) ++g_totals.resyncs;
    if (effects.refused == Error::AlreadyPaired) {
      ++g_totals.refused_paired;
      forget_first_.insert(peek_header(air.bytes)->origin);
    }
    const auto sent = first_sent_.find(bytes);
    if (sent != first_sent_.end() && g_now - sent->second > kLateMs) {
      if (effects.refused == Error::OtherEpoch) ++g_totals.refused_late;
      if (std::any_of(effects.publish.begin(), effects.publish.end(), makes_something_happen)) {
        violated("a packet acted %llu ms after its device sent it",
                 static_cast<unsigned long long>(g_now - sent->second));
      }
    }
    if (lose_first_answers_ && answered_.insert(bytes).second) effects.send.clear();
    // A refusal only tells the user about it
    const bool told = effects.refused == Error::AlreadyPaired || effects.refused == Error::NeedsCode;
    // The second copy can come the way that the user chose, and Home Assistant shows that one
    const bool shows = std::any_of(effects.publish.begin(), effects.publish.end(), [](const Publish& p) {
      return p.topic.size() < 12 || p.topic.compare(p.topic.size() - 12, 12, "/diagnostics") != 0;
    });
    if (used && !told && (shows || !effects.settings.empty() || !effects.save.empty() || !effects.erase.empty())) {
      violated("a frame that the bridge had used had an effect again");
    }
    if (!effects.refused) used_by_bridge_.insert(bytes);
    for (const DeviceRecord& record : effects.save) {
      auto known = bridge_flash_.find(record.mac);
      if (known == bridge_flash_.end() || known->second.key.bytes != record.saved.key.bytes) {
        ++g_totals.pairings;
        drop_commands(record.mac);
        free_lamps();
      }
    }
    carry_out(std::move(effects));
  }

  static bool makes_something_happen(const Publish& p) {
    for (const char* part : {"/event/", "/call", "/picture/", "/state/door"}) {
      if (p.topic.find(part) != std::string::npos) return true;
    }
    return false;
  }

  // Home Assistant and the broker

  void set_home_state(int i) {
    ++home_states_[i];
    const std::string id = std::to_string(i);
    const std::string topic = i % 2 == 0 ? "statestream/sensor/s" + id + "/state"
                                         : "statestream/light/s" + id + "/level";
    const std::string value = std::to_string(home_states_[i]);
    broker_[topic] = i % 2 == 0 ? value : "\"" + value + "\"";
    if (listens_to(subscriptions_, topic)) tell_bridge(topic, broker_[topic]);
  }

  static std::string path(int i) {
    return i % 2 == 0 ? "sensor.s" + std::to_string(i) : "light.s" + std::to_string(i) + "#level";
  }

  void publish_from_home(const std::string& topic, const Bytes& payload) {
    broker_[topic] = text(payload);
    if (listens_to(subscriptions_, topic)) tell_bridge(topic, broker_[topic]);
  }

  // The blocks of the older firmware go, as tools/ota.py does it.
  void release_firmware() {
    ++g_totals.releases;
    for (auto it = broker_.begin(); it != broker_.end();) {
      const auto topic = parse_firmware_topic(it->first);
      it = topic && topic->build ? broker_.erase(it) : std::next(it);
    }
    const Release& release = release_of(++newest_build_);
    for (uint32_t i = 0; i * kFirmwareBlock < release.image.size(); ++i) {
      const ByteView block = ByteView(release.image).skip(i * kFirmwareBlock).first(kFirmwareBlock);
      Bytes bytes(block.begin(), block.end());
      if (random_.chance(0.02)) bytes[random_.below(static_cast<uint32_t>(bytes.size()))] ^= 1;
      if (random_.chance(0.02)) continue;
      publish_from_home(block_topic("sim", newest_build_, i), bytes);
    }
    publish_from_home(manifest_topic("sim"),
                      random_.chance(0.1) ? release.forged : release.manifest);
  }

  void at_home(const Publish& p) {
    if (!connected_) return;
    trace("  MQTT %s %s", p.topic.c_str(), p.payload.substr(0, 90).c_str());
    if (p.payload.find("sim-pairing-code") != std::string::npos) {
      violated("the pairing code was published");
    }
    if (p.retain && !p.payload.empty()) broker_[p.topic] = p.payload;
    if (listens_to(subscriptions_, p.topic)) tell_bridge(p.topic, p.payload);
    if (p.payload.empty()) {
      broker_.erase(p.topic);
      return;
    }
    if (p.topic == kStateTopic) {
      permit_join_ = p.payload.find(R"("permit_join":"ON")") != std::string::npos;
    }
    for (Node& node : nodes_) {
      const std::string base = "espnow2mqtt/" + mac_text(node.config.mac) + "/";
      if (p.topic.rfind(base, 0) != 0) continue;
      const bool call = p.topic == base + "call";
      if (!call && p.topic != base + "owner" && p.topic != base + "reachable" &&
          broker_.count(discovery_topic(node.config.mac)) == 0) {
        violated("%s came before the discovery message", p.topic.c_str());
      }
      if (call) {
        event_arrived(node, number_after(p.payload, "n\\\":"));
      } else if (p.topic == base + "event/button") {
        event_arrived(node, number_after(p.payload, ":\"e"));
      } else if (p.topic == base + "event/remote") {
        signal_arrived(node, p.payload);
      } else if (p.topic == base + "picture/camera") {
        piece_arrived(node, p.payload);
      } else if (p.topic == base + "state/count") {
        count_arrived(node, std::atoi(p.payload.c_str()));
      } else if (p.topic == base + "state/door") {
        node.door_seen = p.payload;
      } else if (p.topic == base + "state/level") {
        node.level_seen = p.payload;
      }
    }
  }

  static int number_after(const std::string& payload, const std::string& mark) {
    const size_t at = payload.find(mark);
    return at == std::string::npos ? -1 : std::atoi(payload.c_str() + at + mark.size());
  }

  void event_arrived(Node& node, int n) {
    if (n < 0 || n >= node.events) violated("an event that no device sent: %d", n);
    if (++node.published[n] > 1) violated("event %d was published twice", n);
    if (n <= node.last_event_seen) violated("event %d came after %d", n, node.last_event_seen);
    node.last_event_seen = n;
  }

  void signal_arrived(Node& node, const std::string& payload) {
    const int n = number_after(payload, "\"modulation\":") - 1;
    const auto sent = node.signals.find(n);
    if (sent == node.signals.end() || payload != sent->second) {
      return violated("a signal is not what the device sent: %s", payload.substr(0, 60).c_str());
    }
    ++g_totals.signals;
    event_arrived(node, n);
  }

  // As the integration does it. A lost connection can cost some pieces, and with them the picture.
  void piece_arrived(Node& node, const std::string& payload) {
    const Bytes bytes(payload.begin(), payload.end());
    Reader r{ByteView(bytes)};
    const uint32_t crc = r.u32();
    const uint32_t size = r.u32();
    const uint32_t offset = r.u32();
    if (offset == 0) node.picture_seen.clear();
    if (offset != node.picture_seen.size()) return;
    node.picture_seen += payload.substr(12);
    if (node.picture_seen.size() < size) return;
    const int number = std::atoi(node.picture_seen.c_str());
    if (number > node.pictures || node.picture_seen != content_of(number, kMaxSimPicture) ||
        crc != crc32(ByteView(bytes_of(node.picture_seen)))) {
      return;  // pieces of two pictures, which only the last check of the crc can tell
    }
    ++g_totals.pictures;
  }

  static Bytes bytes_of(const std::string& text) { return Bytes(text.begin(), text.end()); }

  void count_arrived(Node& node, int count) {
    if (count < node.count_seen) {
      violated("a value went back from %d to %d", node.count_seen, count);
    }
    node.count_seen = count;
  }

  struct CommandLog {
    int next = 1;
    int last = 0;           // the newest that the bridge accepted
    int dropped_up_to = 0;  // may never arrive, up to and including this one
    int applied = 0;
    int saved = 0;       // the newest that the bridge's flash knows about
    std::map<int, int> repeats;  // how often a setting may come again
    int presses = 0;
    int notes = 0;
  };

  // The user presses Forget. The device pairs anew once it hears of it.
  void pair_again(const Mac& mac) {
    for (Node& node : nodes_) {
      if (node.config.mac != mac) continue;
      node.will_hear_of_it = !node.wants_pairing;
      node.wants_pairing = true;
    }
  }

  // After an older backup the bridge knows it again, and it goes on as if nothing had happened.
  void remember_again(const Backup::Device& device) {
    for (Node& node : nodes_) {
      if (node.config.mac != device.mac || !node.will_hear_of_it) continue;
      if (node.flash.key.bytes != device.key.bytes) continue;
      node.will_hear_of_it = node.wants_pairing = false;
    }
  }

  // The level of these devices is a setting.
  static bool has_setting(const Node& node) { return node.config.mac[5] % 3 != 0; }

  void drop_commands(const Mac& mac) { commands_[mac].dropped_up_to = commands_[mac].last; }

  // Home Assistant sets the level to a number that it never used before, or
  // presses the button.
  void send_command(Node& node) {
    CommandLog& log = commands_[node.config.mac];
    if (random_.chance(0.2)) {
      const std::string note_topic = command_topic(node.config.mac, "note");
      if (connected_ && listens_to(subscriptions_, note_topic)) {
        tell_bridge(note_topic, content_of(++log.notes, kMaxNote));
      }
      return;
    }
    const bool press = random_.chance(0.3);
    const std::string topic = command_topic(node.config.mac, press ? "press" : "level");
    if (!connected_ || !listens_to(subscriptions_, topic)) return;
    if (press) {
      ++log.presses;
      tell_bridge(topic, "PRESS");
      return;
    }
    tell_bridge(topic, std::to_string(log.next));
    to_bridge_.back().command = node.config.mac;
    to_bridge_.back().number = log.next++;
  }

  // Devices

  void describe(Node& node) {
    Description d;
    d.name = "Node " + std::to_string(node.version);
    d.model = std::string(63, 'm');
    d.sw_version = std::to_string(node.version);
    auto add = [&](uint8_t id, EntityKind kind, const char* key) -> Entity& {
      Entity e;
      e.id = id;
      e.kind = kind;
      e.key = key;
      e.name = key;
      d.entities.push_back(e);
      return d.entities.back();
    };
    add(kCount, EntityKind::Sensor, "count");
    add(kDoor, EntityKind::BinarySensor, "door");
    Entity& button = add(kButton, EntityKind::Event, "button");
    for (int i = 0; i < 250; ++i) button.options.push_back("e" + std::to_string(i));
    Entity& level = add(kLevel, EntityKind::Number, "level");
    level.range = Range{0, 1e6f, 1};
    if (has_setting(node)) level.entity_category = "config";
    add(kPress, EntityKind::Button, "press");
    add(kNote, EntityKind::Notify, "note");
    add(kRemote, EntityKind::InfraredReceiver, "remote");
    add(kCamera, EntityKind::Picture, "camera");
    if (node.config.listening) add(kLamp, EntityKind::Switch, "lamp");
    if (node.version % 2 == 1) add(9, EntityKind::TextSensor, "extra");
    if (node.config.update_key) {
      d.product = "sim";
      d.build = node.build;
    }
    node.config.description = std::move(d);
  }

  void start_session(Node& node) {
    node.watched.clear();
    node.inbox.clear();
    node.busy_until = 0;
    Result<DeviceSession> session = DeviceSession::wake(node.config, node.rtc);
    if (!session) {
      session = DeviceSession::boot(node.config, node.flash);
      node.report_all = true;
      node.lamp = false;
    }
    if (!session) {
      violated("the session did not start: %s", error_name(session.error()));
      return;
    }
    node.session.emplace(std::move(*session));
    node.channel = 0;
    node.low_power = false;
    node.next_input = g_now;
    if (node.wants_pairing) {
      node.will_hear_of_it = false;  // it pairs, whether or not the bridge knows it again
      (void)node.session->start_pairing();
    }
    trace("device %02x starts, epoch %u", node.config.mac[5], node.flash.epoch);
  }

  void cold_boot(Node& node, uint32_t downtime_ms) {
    ++g_totals.device_cold;
    node.unsure.insert(node.open.begin(), node.open.end());
    node.open.clear();
    node.session.reset();
    // RTC memory is empty, damaged, or still holds what was there.
    if (random_.chance(0.3)) node.rtc = DeviceRtc{};
    if (random_.chance(0.3)) damage(node.rtc);
    node.wake_at = g_now + downtime_ms;
    if (node.next_build != 0) {
      ++g_totals.updates;
      node.build = std::exchange(node.next_build, 0);
      describe(node);
      drop_commands(node.config.mac);
    }
    if (!calm_ && random_.chance(0.2)) {
      ++node.version;
      describe(node);
      drop_commands(node.config.mac);
    }
  }

  void damage(DeviceRtc& rtc) {
    uint8_t bytes[sizeof rtc];
    std::memcpy(bytes, &rtc, sizeof rtc);
    bytes[random_.below(sizeof bytes)] ^= static_cast<uint8_t>(1 << random_.below(8));
    std::memcpy(&rtc, bytes, sizeof rtc);
  }

  // What the application does while it is awake.
  void use_session(Node& node) {
    DeviceSession& session = *node.session;
    if (!calm_ && random_.chance(0.5)) {
      ++node.count;
      (void)session.set_value(kCount, node.count);
    }
    if (!calm_ && random_.chance(0.2)) {
      node.door = !node.door;
      (void)session.set_value(kDoor, node.door);
    }
    if (node.report_all) {
      node.report_all = false;
      (void)session.set_value(kCount, node.count);
      (void)session.set_value(kDoor, node.door);
      (void)session.set_value(kLevel, node.level);
      if (node.config.listening) (void)session.set_value(kLamp, node.lamp);
    }
    if (!calm_ && random_.chance(0.6) && node.events < 250) add_event(node);
    if (!calm_ && random_.chance(0.1)) take_picture(node);
    if (!calm_ && random_.chance(0.3)) {
      std::vector<std::string> paths;
      for (int i = 0; i < 6; ++i) {
        if (random_.chance(0.5)) paths.push_back(path(i));
      }
      if (random_.chance(0.2)) paths.push_back("sensor.missing");
      if (session.watch(paths)) node.watched = {paths.begin(), paths.end()};
    }
    if (!node.config.listening) session.poll();
  }

  void take_picture(Node& node) {
    const std::string picture = content_of(node.pictures + 1, kMaxSimPicture);
    const std::shared_ptr<uint8_t> data(new uint8_t[picture.size()],
                                        std::default_delete<uint8_t[]>());
    std::copy(picture.begin(), picture.end(), data.get());
    if (node.session->send_picture(kCamera, data, picture.size())) ++node.pictures;
  }

  // The modulation is the number of the event, because the timings can be the same.
  Result<void> add_signal(Node& node, int n) {
    Signal signal{static_cast<uint32_t>(n + 1), {}};
    std::string timings;
    for (uint32_t left = random_.between(1, 500); left > 0; --left) {
      const int time = static_cast<int>(random_.between(1, 9000));
      signal.timings.push_back(signal.timings.size() % 2 == 0 ? time : -time);
      timings += (timings.empty() ? "" : ",") + std::to_string(signal.timings.back());
    }
    const Result<Bytes> content = encode(signal);
    Result<void> queued = node.session->add_content(kRemote, *content);
    if (queued) {
      node.signals[n] =
          "{\"modulation\":" + std::to_string(n + 1) + ",\"timings\":[" + timings + "]}";
    }
    return queued;
  }

  void add_event(Node& node) {
    const int n = node.events;
    Result<void> queued =
        random_.chance(0.2) ? add_signal(node, n)
        : random_.chance(0.5)
            ? node.session->add_event(kButton, static_cast<uint8_t>(n))
            : node.session->add_call(Call{"light.toggle", "", "{\"n\":" + std::to_string(n) + "}"});
    if (!queued) return;
    trace("device %02x queues event %d", node.config.mac[5], n);
    ++node.events;
    ++g_totals.events;
    node.open.insert(n);
  }

  void step_device(Node& node) {
    if (!node.session) {
      // An always-on device may just have restarted with a new firmware.
      if (g_now >= node.wake_at && (!quiet_ || node.config.listening)) start_session(node);
      return;
    }
    if (g_now < node.busy_until) return;
    const std::vector<Air> waited = std::exchange(node.inbox, {});
    for (const Air& air : waited) device_hears(node, air);
    if (!node.session) return;
    if (g_now >= node.next_input && !quiet_) {
      use_session(node);
      node.next_input = g_now + random_.between(100, 3000);
    }
    if (g_now % 3 == 0) carry_out(node, node.session->tick(g_now));
    if (!node.session || !node.session->idle()) return;
    g_totals.events_acked += node.open.size();
    if (place_of(node) > 1) g_totals.far_answered += node.open.size();
    for (int n : node.open) {
      if (node.published[n] == 1) continue;
      if (node.cut.count(n) == 0) violated("event %d was answered but not published", n);
      node.unsure.insert(n);
    }
    node.open.clear();
    if (node.config.listening) return;
    node.rtc = node.session->sleep(300);
    node.session.reset();
    node.wake_at = g_now + random_.between(50, 4000);
    ++g_totals.device_sleeps;
    trace("device %02x sleeps", node.config.mac[5]);
  }

  void carry_out(Node& node, DeviceEffects effects) {
    enum { kSave, kCommands, kSend, kDone };
    const bool anything =
        effects.save || effects.send || effects.pass_on || !effects.commands.empty();
    const int stop = anything && random_.chance(settings_.crash)
                         ? static_cast<int>(random_.below(3))
                         : kDone;
    if (stop > kSave && effects.save) node.flash = *effects.save;
    if (stop > kCommands) {
      for (const ReportItem& command : effects.commands) apply(node, command);
      for (const StateValue& state : effects.states) state_arrived(node, state);
    } else if (!effects.commands.empty()) {
      drop_commands(node.config.mac);  // the batch counts as applied
    }
    if (stop > kSend) {
      if (effects.pass_on) {
        ++g_totals.passed_on;
        transmit(node, *effects.pass_on);
      }
      if (effects.channel) node.channel = *effects.channel;
      if (effects.low_power) node.low_power = *effects.low_power;
      if (effects.send) transmit(node, *effects.send);
      if (effects.new_bridge) node.report_all = true;
      if (effects.notice) notice(node, *effects.notice);
      if (effects.firmware) store(node, *effects.firmware);
      if (effects.restart) return cold_boot(node, 100);
    }
    if (stop != kDone) {
      trace("device %02x crashes", node.config.mac[5]);
      ++g_totals.device_crashes;
      cold_boot(node, random_.below(300));
    }
  }

  void store(Node& node, const FirmwarePart& part) {
    if (part.offset == 0) {
      ++g_totals.update_starts;
      node.other.clear();
    }
    if (part.offset != node.other.size()) violated("a part of a firmware is missing");
    node.other.insert(node.other.end(), part.data.begin(), part.data.end());
    if (random_.chance(0.1 * settings_.crash)) {
      return node.session->update_failed(UpdateProblem::FlashFailed);
    }
    if (!part.last) return node.session->part_stored();
    for (uint32_t build = 2; build <= newest_build_; ++build) {
      if (release_of(build).image == node.other) node.next_build = build;
    }
    if (node.next_build <= node.build) violated("a device got a wrong or old firmware");
    node.session->part_stored();
  }

  void apply(Node& node, const ReportItem& command) {
    CommandLog& log = commands_[node.config.mac];
    ++g_totals.applied;
    if (command.entity_id == kPress) {
      if (++node.presses > log.presses) violated("a press was applied twice");
      return;
    }
    if (command.entity_id == kNote) {
      const Part* note = std::get_if<Part>(&command.value);
      const std::string words = note ? text(note->data) : "";
      const int number = std::atoi(words.c_str());
      if (number > log.notes || words != content_of(number, kMaxNote)) {
        violated("a message is not what Home Assistant sent: %s", words.substr(0, 40).c_str());
      }
      if (number <= node.note_seen) violated("message %d came after %d", number, node.note_seen);
      node.note_seen = number;
      ++g_totals.notes;
      return;
    }
    if (command.entity_id == kLamp) {
      node.lamp = std::get<bool>(command.value);
      g_totals.lamps_on += node.lamp;
      trace("device %02x turns its lamp %s", node.config.mac[5], node.lamp ? "on" : "off");
      (void)node.session->set_value(kLamp, node.lamp);
      return;
    }
    const float* level = std::get_if<float>(&command.value);
    const int number = level ? static_cast<int>(*level) : -1;
    trace("device %02x applies %d", node.config.mac[5], number);
    // The new boot can't know that the device has it, if the confirm got lost
    const bool again = number == log.applied && log.repeats[number]-- > 0;
    if (number <= log.applied && !again) {
      violated("command %d was applied after %d", number, log.applied);
    }
    if (number >= log.next) violated("command %d was never sent", number);
    log.applied = number;
    node.level = static_cast<float>(number);
    (void)node.session->set_value(kLevel, node.level);
  }

  void state_arrived(Node& node, const StateValue& state) {
    ++g_totals.states;
    if (!state.value) return;
    const int value = std::atoi(state.value->c_str());
    int& last = node.states[state.path];
    if (value < last) violated("%s went back from %d to %d", state.path.c_str(), last, value);
    last = value;
  }

  void notice(Node& node, Notice notice) {
    trace("device %02x notices %d", node.config.mac[5], static_cast<int>(notice));
    switch (notice) {
      case Notice::GaveUp:
        ++g_totals.gave_up;
        node.unsure.insert(node.open.begin(), node.open.end());
        node.open.clear();
        node.report_all = true;
        // The user pairs a device again when it stays silent for long.
        if (++node.give_ups_in_a_row < 12) return;
        node.wants_pairing = true;
        node.will_hear_of_it = false;
        (void)node.session->start_pairing();
        return;
      case Notice::Paired:
        node.give_ups_in_a_row = 0;
        node.wants_pairing = node.will_hear_of_it = false;
        node.report_all = true;
        node.next_input = g_now;
        return;
      case Notice::Forgotten:
        node.unsure.insert(node.open.begin(), node.open.end());
        node.open.clear();
        node.report_all = true;
        node.give_ups_in_a_row = 0;
        node.wants_pairing = true;
        node.will_hear_of_it = false;
        (void)node.session->start_pairing();
        return;
      case Notice::PairingFailed:
      case Notice::WrongPairingCode:
        // After an older backup, its old pairing works again
        if (node.wants_pairing) (void)node.session->start_pairing();
        return;
    }
  }

  void device_hears(Node& node, const Air& air) {
    if (!node.session) return;
    if (g_now < node.busy_until) return node.inbox.push_back(air);
    const std::string bytes = packet_text(air.bytes);
    const bool used = node.used.count(bytes) > 0;
    if (used) ++g_totals.replays_of_used;
    const bool waiting = !node.session->idle();
    const Mac from = node.knows_route ? air.from : bridge_mac_;
    DeviceEffects effects = node.session->receive(air.bytes, from, g_now, int8_t{-70});
    const bool effect = !effects.commands.empty() || !effects.states.empty() ||
                        effects.notice == Notice::Paired || effects.firmware;
    if (used && effect) violated("a frame that a device had used had an effect again");
    if (effect) node.used.insert(bytes);
    if (waiting && (effects.send || node.session->idle())) node.give_ups_in_a_row = 0;
    carry_out(node, std::move(effects));
  }

  // Radio

  void transmit(const Node& node, const Frame& frame) {
    if (node.low_power) ++g_totals.low_power;
    if (!node.low_power && random_.chance(node.lost_at_full_power)) {
      ++g_totals.distorted;
      return;
    }
    transmit(node.config.mac, node.channel, frame);
  }

  // Returns true if it doesn't get lost on the way
  bool transmit(const Mac& from, uint8_t channel, const Frame& frame) {
    ++g_totals.frames;
    if (frame.long_range) ++g_totals.long_range;
    if (frame.long_range && frame.rate != Rate::Mbit1) violated("a rate that Long Range mode doesn't have");
    if (peek_header(frame.bytes)->long_range != frame.long_range) violated("a frame says the wrong mode");
    const bool is_long = frame.bytes.size() > kMaxFrame;
    if (is_long) {
      ++g_totals.long_frames;
      const auto to = std::find_if(nodes_.begin(), nodes_.end(),
                                   [&](const Node& node) { return node.config.mac == frame.to; });
      if (to == nodes_.end() || !to->config.takes_long_frames) violated("a long frame for one that can't take it");
    }
    if (frame.rate != Rate::Mbit1) ++g_totals.fast_frames;
    if (recorded_.size() < 4000) recorded_.push_back(frame);
    if (from != bridge_mac_) {
      const std::string packet = packet_text(frame.bytes);
      first_sent_.emplace(packet, g_now);
      if (held_.count(packet) > 0 || g_now < silenced_until_[from]) return false;
      // The attacker drowns out every copy of the packet, and sends the last one itself
      if (random_.chance(settings_.hold)) {
        ++g_totals.held;
        held_.insert(packet);
        const uint64_t at = g_now + random_.between(100, 20000);
        air_.push_back(Air{at, channel, kAttacker, frame.to, frame.bytes, frame.long_range});
        // Nothing newer must arrive before it
        if (random_.chance(0.5)) silenced_until_[from] = at + 1;
        return false;
      }
    }
    bool arrives = false;
    for (int copies = random_.chance(settings_.twice) ? 2 : 1; copies > 0; --copies) {
      if (random_.chance(settings_.loss) || (frame.rate != Rate::Mbit1 && random_.chance(fast_loss_)) ||
          (is_long && random_.chance(long_loss_))) {
        ++g_totals.lost;
        continue;
      }
      uint32_t delay = random_.between(1, settings_.delay_ms);
      if (random_.chance(settings_.slow)) delay += random_.below(4000);
      air_.push_back(Air{g_now + delay, channel, from, frame.to, frame.bytes, frame.long_range});
      arrives = true;
    }
    return arrives;
  }

  // Like the component, sends the last frame of an answer again if the radio doesn't confirm it
  void send_from_bridge(Frame& frame, bool is_last) {
    for (;;) {
      const bool arrived = transmit(bridge_mac_, bridge_channel_, frame) && hears_bridge(frame);
      frame.rate = bridge_->sent(frame, 0, arrived);
      if (arrived || !is_last || frame.repeats == 0) return;
      --frame.repeats;
    }
  }

  bool hears_bridge(const Frame& frame) const {
    return std::any_of(nodes_.begin(), nodes_.end(), [&](const Node& node) {
      return node.config.mac == frame.to && node.channel == bridge_channel_ &&
             (node.config.long_range || !frame.long_range) &&
             in_range(bridge_mac_, place_of(node), frame.long_range);
    });
  }

  void deliver() {
    for (size_t i = 0; i < air_.size();) {
      if (air_[i].at > g_now) {
        ++i;
        continue;
      }
      const Air air = std::move(air_[i]);
      air_[i] = std::move(air_.back());
      air_.pop_back();
      const bool all = air.to == kBroadcast;
      if (air.from != bridge_mac_ && (all || air.to == bridge_mac_) && air.channel == bridge_channel_ &&
          (bridge_hears_far_ || !air.long_range) && in_range(air.from, 0, air.long_range)) {
        bridge_hears(air);
      }
      for (Node& node : nodes_) {
        if (air.from != node.config.mac && (all || air.to == node.config.mac) &&
            air.channel == node.channel && (node.config.long_range || !air.long_range) &&
            in_range(air.from, place_of(node), air.long_range)) {
          device_hears(node, air);
        }
      }
    }
  }

  // The attacker hears everything and sends any of it again, as it was or
  // with a bit changed, to everyone on every channel.
  void attack() {
    if (recorded_.empty()) return;
    const size_t recent = std::min<size_t>(recorded_.size(), 30);
    const size_t index = random_.chance(0.5)
                             ? recorded_.size() - 1 - random_.below(static_cast<uint32_t>(recent))
                             : random_.below(static_cast<uint32_t>(recorded_.size()));
    Frame frame = recorded_[index];
    if (random_.chance(0.1)) {
      frame.bytes[random_.below(static_cast<uint32_t>(frame.bytes.size()))] ^=
          static_cast<uint8_t>(1 << random_.below(8));
    }
    ++g_totals.replays;
    air_.push_back(Air{g_now, bridge_channel_, kAttacker, frame.to, frame.bytes, frame.long_range});
    for (const Node& node : nodes_) {
      if (node.session && node.channel != bridge_channel_ && frame.to == node.config.mac) {
        air_.push_back(Air{g_now, node.channel, kAttacker, frame.to, frame.bytes, frame.long_range});
      }
    }
  }

  // Time

  void step(uint32_t ms = 1) {
    g_now += ms;
    deliver();
    step_bridge();
    for (Node& node : nodes_) step_device(node);
    if (g_now % 500 == 0 && connected_ && !plan_.empty()) make_links();
    // The user reads why the bridge refused a device
    if (g_now % 500 == 0 && connected_) {
      for (const Node& node : nodes_) {
        const std::string forget = command_topic(node.config.mac, kForgetKey);
        if (node.wants_pairing && listens_to(subscriptions_, forget) &&
            forget_first_.erase(node.config.mac) > 0) {
          tell_bridge(forget, "PRESS");
        }
      }
    }
    if (g_now % 500 == 0 && !permit_join_ && connected_ &&
        std::any_of(nodes_.begin(), nodes_.end(), [](const Node& n) { return n.wants_pairing; })) {
      if (!code_.empty()) tell_bridge(kPairingCodeTopic, code_);
      tell_bridge(kPermitJoinTopic, "ON");
    }
  }

  void disturb() {
    if (random_.chance(settings_.attack)) attack();
    if (random_.chance(0.002)) set_home_state(static_cast<int>(random_.below(6)));
    Node& node = nodes_[random_.below(static_cast<uint32_t>(nodes_.size()))];
    if (random_.chance(0.002)) send_command(node);
    if (random_.chance(0.00004)) release_firmware();
    if (random_.chance(0.0002)) {
      const std::string topic = command_topic(node.config.mac, kUpdateKey);
      if (listens_to(subscriptions_, topic)) tell_bridge(topic, "INSTALL");
    }
    if (random_.chance(settings_.reboot)) {
      ++g_totals.bridge_reboots;
      reboot_bridge();
    }
    if (random_.chance(0.00001)) replace_bridge();
    if (random_.chance(0.00008)) {
      ++g_totals.mqtt_drops;
      trace("MQTT disconnects");
      bridge_->on_mqtt_disconnected();
      connected_ = false;
      subscriptions_.clear();
      to_bridge_.clear();
      connect_at_ = g_now + random_.between(50, random_.chance(0.3) ? 25000 : 3000);
    }
    if (random_.chance(0.0001)) cold_boot(node, random_.below(2000));
    if (random_.chance(chooses_)) choose_connections();
    if (random_.chance(settings_.busy)) node.busy_until = g_now + random_.between(100, 5000);
    if (random_.chance(0.00001)) {
      tell_bridge(command_topic(node.config.mac, kForgetKey), "PRESS");
    }
  }

  void calm() {
    trace("the losses stop");
    calm_ = true;
    settings_ = Settings{0, 0, 0, 0, 0, 0, 0, 0, 3};
    for (Node& node : nodes_) {
      node.busy_until = 0;
      if (node.lost_at_full_power > 0) node.lost_at_full_power = 1;  // no more chance
    }
    silenced_until_.clear();
  }

  void settle() {
    const uint64_t limit = g_now + 400000;
    uint64_t good_since = 0;
    while (g_now < limit && g_failures == 0) {
      step();
      if (g_now % 10 != 0) continue;
      if (!settled()) {
        good_since = 0;
      } else if (good_since == 0) {
        good_since = g_now;
      } else if (g_now - good_since > 1500) {
        return;
      }
    }
    if (g_failures == 0) explain_unsettled();
  }

  // The radio loses the first answer to every packet. That must not cost
  // anything but time: each event arrives, and each device knows it.
  void check_lost_answers() {
    const uint64_t gave_up = g_totals.gave_up;
    lose_first_answers_ = true;
    for (Node& node : nodes_) {
      while (!node.session && g_failures == 0) step();
      for (int i = 0; i < 3 && node.events < 250; ++i) add_event(node);
    }
    settle();
    lose_first_answers_ = false;
    if (g_totals.gave_up != gave_up) violated("a lost answer made a device give up");
  }

  // The lamps are out of reach while the doors close.
  void check_lamps() {
    if (plan_.empty()) return;
    set_doors(false);
    settle();
    set_doors(true);
    lamps_follow_ = true;
    settle();
    const bool only_off = random_.chance(0.5);
    for (Node& node : nodes_) {
      if (node.config.listening && random_.chance(0.3)) set_lamp(node, only_off);
    }
    // To turn it off is what the link wants in the end, so that waits for the device, too
    if (!only_off) settle();
    for (Node& node : nodes_) {
      if (node.config.listening) node.busy_until = g_now + 100 * 1000;
    }
    set_doors(false);
    if (random_.chance(0.5)) {
      while (g_now < nodes_[1].busy_until - 10000 && g_failures == 0) step();
      reboot_bridge();
    }
    settle();
  }

  // Home Assistant does, some time after the doors have opened.
  void set_lamp(Node& node, bool only_off) {
    const std::string topic = command_topic(node.config.mac, "lamp");
    if (!connected_ || !listens_to(subscriptions_, topic)) return;
    for (uint32_t i = only_off ? 1 : random_.below(3) + 1; i > 0; --i) {
      node.lamp_wanted = !only_off && random_.chance(0.5);
      trace("the user turns the lamp of %02x %s", node.config.mac[5],
            *node.lamp_wanted ? "on" : "off");
      tell_bridge(topic, *node.lamp_wanted ? "ON" : "OFF");
      for (uint32_t wait = random_.below(3000); wait > 0 && g_failures == 0; --wait) step();
    }
  }

  void set_doors(bool open) {
    for (Node& node : nodes_) {
      while (!node.session && g_failures == 0) step();
      node.door = open;
      if (node.session) (void)node.session->set_value(kDoor, open);
    }
  }

  bool in_step(const Node& node) {
    const CommandLog& log = commands_[node.config.mac];
    const auto known = bridge_flash_.find(node.config.mac);
    return !node.wants_pairing && node.give_ups_in_a_row == 0 && known != bridge_flash_.end() &&
           known->second.key.bytes == node.flash.key.bytes && node.count_seen == node.count &&
           node.door_seen == (node.door ? "ON" : "OFF") &&
           node.level_seen == level_text(node) &&
           node.open.empty() && (!node.session || node.session->idle()) &&
           (log.applied >= log.last || log.dropped_up_to >= log.last);
  }

  static std::string level_text(const Node& node) {
    return std::to_string(static_cast<int>(node.level));
  }

  bool settled() {
    return connected_ && to_bridge_.empty() && air_.empty() &&
           std::all_of(nodes_.begin(), nodes_.end(),
                       [this](const Node& n) { return in_step(n); }) &&
           listeners_know_the_states() && lamps_are_right();
  }

  bool lamps_are_right() const {
    for (size_t i = 0; i < nodes_.size(); ++i) {
      if (!lamp_is_right(i)) return false;
    }
    return true;
  }

  // A listening device knows the newest value of every path that it was last
  // told about by the bridge.
  bool listeners_know_the_states() {
    for (const Node& node : nodes_) {
      if (!node.config.listening) continue;
      for (int i = 0; i < 6; ++i) {
        auto known = node.states.find(path(i));
        if (known != node.states.end() && watches(node, path(i)) &&
            known->second != home_states_[i]) {
          return false;
        }
      }
    }
    return true;
  }

  bool watches(const Node& node, const std::string& wanted) const {
    return node.session && node.watched.count(wanted) > 0;
  }

  void explain_unsettled() {
    for (const Node& node : nodes_) {
      const CommandLog& log = commands_[node.config.mac];
      std::printf("  device %02x: idle %d, count %d/%d, door %s/%d, level %s/%s, open %zu, "
                  "commands %d of %d (dropped %d), pairing %d, lamp %d\n",
                  node.config.mac[5], !node.session || node.session->idle(), node.count_seen,
                  node.count, node.door_seen.c_str(), node.door, node.level_seen.c_str(),
                  level_text(node).c_str(), node.open.size(), log.applied, log.last,
                  log.dropped_up_to, node.wants_pairing, node.lamp);
    }
    violated("the two sides did not settle");
  }

  void final_checks() {
    check_backup();
    for (const Plan& plan : plan_) g_totals.lamps_checked += !nodes_[plan.target].lamp_is_free;
    for (Node& node : nodes_) {
      const std::string base = "espnow2mqtt/" + mac_text(node.config.mac) + "/state/";
      if (broker_[base + "count"] != std::to_string(node.count) ||
          broker_[base + "level"] != level_text(node)) {
        violated("Home Assistant would restart with old values of device %02x", node.config.mac[5]);
      }
      const std::string& reachable = broker_[reachable_topic(node.config.mac)];
      if (reachable != "online" && reachable != "awake") {
        violated("Home Assistant shows device %02x as %s", node.config.mac[5], reachable.c_str());
      }
      for (int n = 0; n < node.events; ++n) {
        const int times = node.published[n];
        if (node.unsure.count(n) > 0) {
          ++g_totals.events_unsure;
          g_totals.events_unsure_seen += times;
        } else if (times != 1) {
          violated("event %d of device %02x was published %d times", n, node.config.mac[5], times);
        }
      }
    }
  }

  // With no new input, only the heartbeats of the listening devices are left.
  void check_silence() {
    // The bridge keeps trying a way that doesn't work, which costs a few frames now and then
    if (!broker_[kConnectionsTopic].empty()) set_connections("");
    quiet_ = true;
    // The first heartbeat may still find out that the bridge rebooted.
    run_quietly(60000);
    // A few more prove which power a device needs.
    const auto unsure = [](const Node& n) {
      return n.config.listening && n.lost_at_full_power > 0 && !n.session->prefers_low_power();
    };
    for (int i = 0; i < 3 && std::any_of(nodes_.begin(), nodes_.end(), unsure); ++i) {
      run_quietly(kHeartbeatMs);
    }
    // A device that got an answer through a relay sends broadcasts until the bridge itself has
    // answered so often in a row. Until then, the relay sends its heartbeats on.
    const auto is_relay = [](const Node& n) { return n.config.relay; };
    if (std::any_of(nodes_.begin(), nodes_.end(), is_relay)) {
      for (int i = 0; i < kDirectAnswers; ++i) run_quietly(kHeartbeatMs);
    }
    // The count starts between two heartbeats, not in the middle of one.
    uint64_t frames = g_totals.frames;
    for (int seconds = 0; seconds < 60; ++seconds) {
      run_quietly(1000);
      if (g_totals.frames == frames) break;
      frames = g_totals.frames;
    }
    run_quietly(kHeartbeatMs);
    uint64_t expected = 0;  // there and back over every hop
    uint64_t fewest = 0;
    uint64_t looks = 0;
    for (const Node& node : nodes_) {
      if (!node.config.listening) continue;
      const int hops = std::max(1, node.place);
      expected += 2 * hops;
      // One hop can be enough in Long Range mode. In the other one, a try looks now and then if that
      // works. If it doesn't, the next one is a broadcast, which takes each way through a relay too.
      fewest += 2 * (node.config.long_range ? 1 : hops);
      if (node.config.long_range) looks += 6 * hops;
    }
    const uint64_t sent = g_totals.frames - frames;
    if (sent < fewest || sent > expected + looks) {
      violated("%llu frames in a quiet heartbeat instead of %llu",
               static_cast<unsigned long long>(sent), static_cast<unsigned long long>(expected));
    }
    for (const Node& node : nodes_) {
      if (node.config.listening && broker_[reachable_topic(node.config.mac)] != "awake") {
        violated("the bridge doesn't know that device %02x is always on", node.config.mac[5]);
      }
    }
  }

  void run_quietly(uint32_t ms) {
    // All periods in step() divide a multiple of it, and an answer that comes through a
    // relay takes four steps, which must be less than the time until a device sends again.
    const uint32_t stride = nodes_[0].place > 0 ? 10 : 30;
    g_now += 30 - g_now % 30;
    for (uint32_t i = 0; i < ms / stride; ++i) step(stride);
  }

  struct Plan {
    size_t source;
    size_t target;
    uint32_t seconds;  // after the door is closed
  };

  struct FromHome {
    uint64_t at;
    std::string topic;
    std::string payload;
    std::optional<Mac> command = std::nullopt;
    int number = 0;
  };

  const Mac kAttacker = {0x02, 0xEE, 0, 0, 0, 0};

  Random random_;
  // Of the faster ways to send a firmware, also at the end: a device can be too far away for them
  bool bridge_hears_far_ = false;
  double fast_loss_ = 0;
  double long_loss_ = 0;
  Settings settings_{};
  bool lose_first_answers_ = false;
  std::unordered_set<std::string> answered_;
  bool calm_ = false;   // no losses, attacks or crashes any more
  bool quiet_ = false;  // and no inputs
  bool lamps_follow_ = false;  // no device starts any more, so they are as the doors
  std::string code_;
  double chooses_ = 0;  // how often the user chooses connections

  std::optional<Bridge> bridge_;
  Mac bridge_mac_ = {0x02, 0xBB, 0, 0, 0, 0};
  bool owns_keys_ = false;  // they count more than any backup
  uint32_t bridge_epoch_ = 0;  // the highest that is reserved
  uint32_t newest_build_ = 1;
  uint8_t bridge_channel_ = 0;
  std::map<Mac, SavedDevice> bridge_flash_;
  std::map<Mac, Bytes> bridge_settings_;
  std::vector<Plan> plan_;
  std::string links_;  // in the bridge's flash, like the two maps
  std::string open_links_;
  std::unordered_set<std::string> used_by_bridge_;

  bool connected_ = false;
  uint64_t connect_at_ = 0;
  bool permit_join_ = false;
  std::set<std::string> subscriptions_;
  std::map<std::string, std::string> broker_;
  std::deque<FromHome> to_bridge_;
  std::map<int, int> home_states_;
  std::map<Mac, CommandLog> commands_;

  std::vector<Node> nodes_;
  std::vector<Air> air_;
  std::vector<Frame> recorded_;
  std::unordered_map<std::string, uint64_t> first_sent_;
  std::unordered_set<std::string> held_;
  std::map<Mac, uint64_t> silenced_until_;
  std::set<Mac> forget_first_;
};

}  // namespace

Result<Bytes> watched_seal(const Key& key, const Nonce& nonce, ByteView aad, ByteView plaintext) {
  ++g_totals.seals;
  Bytes content(aad.begin(), aad.end());
  content.insert(content.end(), plaintext.begin(), plaintext.end());
  auto [known, added] = g_sealed.emplace(std::make_pair(key.bytes, nonce), content);
  if (!added && known->second != content) violated("a nonce was used for two contents");
  return real_seal(key, nonce, aad, plaintext);
}

int main(int argc, char** argv) {
  const uint64_t shard = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 0;
  const uint64_t shards = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 1;
  auto setting = [](const char* name, uint64_t normal) {
    const char* text = std::getenv(name);
    return text ? static_cast<uint64_t>(std::strtoull(text, nullptr, 10)) : normal;
  };
  const uint64_t first = setting("E2M_SIM_FIRST", 0);
  const uint64_t end = first + setting("E2M_SIM_SEEDS", 48);
  auto run = [](uint64_t seed) {
    g_seed = seed;
    g_now = 0;
    g_sealed.clear();
    World(seed, 2 + static_cast<int>(seed % 3)).run();
  };
  if (argc > 3) {
    g_trace = true;
    run(std::strtoull(argv[3], nullptr, 10));
    return g_failures == 0 ? 0 : 1;
  }
  uint64_t ran = 0;
  for (uint64_t seed = first + shard; seed < end && g_failures == 0; seed += shards, ++ran) run(seed);
  const Totals& t = g_totals;
  std::printf("sim %llu/%llu: %llu seeds, %llu frames, %llu lost, %llu replayed (%llu after use), "
              "%llu resyncs\n"
              "  bridge: %llu reboots, %llu crashes, %llu replaced, %llu restored, %llu MQTT drops. devices: %llu sleeps, "
              "%llu cold boots, %llu crashes, %llu pairings, %llu forgotten, %llu gave up\n"
              "  events: %llu, %llu answered, %llu unsure of which %llu arrived. commands: %llu, "
              "%llu applied. %llu states, %llu nudges, %llu seals\n"
              "  relays: %llu frames passed on, %llu events of far devices answered, %llu times other connections chosen\n"
              "  power: %llu frames at low power, %llu distorted at full power, %llu in Long Range mode\n"
              "  firmware: %llu releases, %llu downloads started, %llu installed, %llu long and %llu fast frames\n"
              "  held back: %llu packets, %llu refused because they were late. refused to pair: "
              "%llu\n"
              "  long content: %llu messages, %llu signals and %llu pictures arrived\n"
              "  links: %llu lamps turned on, %llu links checked at the end\n",
              (unsigned long long)shard, (unsigned long long)shards, (unsigned long long)ran,
              (unsigned long long)t.frames, (unsigned long long)t.lost,
              (unsigned long long)t.replays, (unsigned long long)t.replays_of_used,
              (unsigned long long)t.resyncs, (unsigned long long)t.bridge_reboots,
              (unsigned long long)t.bridge_crashes, (unsigned long long)t.replaced,
              (unsigned long long)t.restored, (unsigned long long)t.mqtt_drops,
              (unsigned long long)t.device_sleeps, (unsigned long long)t.device_cold,
              (unsigned long long)t.device_crashes, (unsigned long long)t.pairings,
              (unsigned long long)t.forgets, (unsigned long long)t.gave_up,
              (unsigned long long)t.events, (unsigned long long)t.events_acked,
              (unsigned long long)t.events_unsure, (unsigned long long)t.events_unsure_seen,
              (unsigned long long)t.commands, (unsigned long long)t.applied,
              (unsigned long long)t.states, (unsigned long long)t.nudges,
              (unsigned long long)t.seals, (unsigned long long)t.passed_on,
              (unsigned long long)t.far_answered, (unsigned long long)t.choices, (unsigned long long)t.low_power,
              (unsigned long long)t.distorted, (unsigned long long)t.long_range, (unsigned long long)t.releases,
              (unsigned long long)t.update_starts, (unsigned long long)t.updates,
              (unsigned long long)t.long_frames, (unsigned long long)t.fast_frames,
              (unsigned long long)t.held, (unsigned long long)t.refused_late,
              (unsigned long long)t.refused_paired,
              (unsigned long long)t.notes, (unsigned long long)t.signals,
              (unsigned long long)t.pictures, (unsigned long long)t.lamps_on, (unsigned long long)t.lamps_checked);
  if (g_failures == 0 && t.seals == 0) {
    std::printf("sim: no seal was checked, the linker did not wrap it\n");
    return 1;
  }
  return g_failures == 0 ? 0 : 1;
}
