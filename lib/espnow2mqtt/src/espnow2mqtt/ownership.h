#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "espnow2mqtt/crypto.h"
#include "espnow2mqtt/protocol.h"

namespace e2m {

// How several bridges share one MQTT server. Each has a name, which is a part of
// its topics, and each device belongs to the bridge that paired it last.

inline constexpr char kDefaultBridgeName[] = "bridge";
constexpr size_t kMaxBridgeName = 32;

// a-z, 0-9 and _. A name can't look like a device's MAC address or be
// "firmware", because those have topics on the same level.
bool valid_bridge_name(std::string_view name);

// The name that a bridge gives itself if another one has the default name.
std::string bridge_name_from(const Mac& bridge);

// A bridge and where its messages are.
struct BridgeId {
  Mac mac;
  std::string name;

  BridgeId(const Mac& mac, std::string name = kDefaultBridgeName)
      : mac(mac), name(std::move(name)) {}

  // espnow2mqtt/<name>/<part>
  std::string topic(std::string_view part) const;
  // The part of such a topic. Empty for a topic that isn't the bridge's own.
  std::string_view part_of(std::string_view topic) const;
};

inline constexpr char kAvailabilityPart[] = "availability";
inline constexpr char kStatePart[] = "state";
inline constexpr char kHealthPart[] = "health";
inline constexpr char kPermitJoinPart[] = "set/permit_join";
inline constexpr char kPairingCodePart[] = "set/pairing_code";
inline constexpr char kLedPart[] = "set/led";
inline constexpr char kLongRangePart[] = "set/long_range";
inline constexpr char kBackupPart[] = "backup";  // encrypted
inline constexpr char kOldBackupPart[] = "backup_old";
inline constexpr char kLinksPart[] = "links";
inline constexpr char kConnectionsPart[] = "connections";
inline constexpr char kTryLinkPart[] = "set/try_link";  // a line of the links
inline constexpr char kLinkResultPart[] = "link_result";
inline constexpr char kTimePart[] = "set/time";  // in seconds since 1970
inline constexpr char kClaimPart[] = "claim";
inline constexpr char kMovePart[] = "move";  // from another bridge, about a device that moves
inline constexpr char kMoveResultPart[] = "move_result";

// A bridge says this on its claim topic after a connect, so that two with one name
// notice each other. Not retained, so whoever says it is there now.
struct Claim {
  Mac bridge{};
  bool answer = false;  // from the bridge that has the name, to one that asks for it
};

std::string claim_text(const Claim& claim);
std::optional<Claim> parse_claim(std::string_view text);

// The retained message on a device's owner topic.
struct Owner {
  Mac bridge{};
  uint32_t epoch = 0;     // of the bridge
  uint64_t key_mark = 0;  // tells keys apart, but says nothing about them
};

// How somebody wants devices to reach the bridge: the device, and then the radio that its
// packets should come from. That is a relay, or the device itself for the direct way.
// As text, "246f28a1b2c3=direct 246f28a1b2c4=246f28a1b2c5". Skips what it can't read.
std::vector<std::pair<Mac, Mac>> parse_connections(std::string_view text);

std::string owner_topic(const Mac& device);
std::optional<Mac> parse_owner_topic(std::string_view topic);
std::string owner_text(const Owner& owner);
std::optional<Owner> parse_owner(std::string_view text);
uint64_t key_mark(const Key& key);

// The retained message on a device's reachable topic, which also tells the bridge after a
// restart what it knew. Home Assistant shows the device as unavailable if it is Gone.
enum class Reachable : uint8_t {
  Unknown,  // it sleeps, or nobody has heard it yet
  Awake,    // it is always on, so its silence means something
  Gone,
};

std::string reachable_topic(const Mac& device);
std::optional<Mac> parse_reachable_topic(std::string_view topic);
const char* reachable_text(Reachable reachable);
std::optional<Reachable> parse_reachable(std::string_view text);

// The retained message with which Home Assistant says which states a device may read: the mark
// of the key that this is for, and then the paths. For another key, there are none.
std::string may_read_topic(const Mac& device);
std::optional<Mac> parse_may_read_topic(std::string_view topic);
std::vector<std::string> parse_may_read(std::string_view text, uint64_t key_mark);

// Marks and MAC addresses in messages, as hex digits.
std::string mark_text(uint64_t key_mark);
std::optional<uint64_t> parse_mark(std::string_view text);
std::optional<Mac> parse_mac(std::string_view text);

// Takes the next word off a text with single spaces.
std::string_view next_word(std::string_view& text);

// On the owner topic, not retained: a bridge that lost the device may have
// overwritten its messages, so the owner sends them again.
inline constexpr char kAnnounceAgain[] = "announce";

}  // namespace e2m
