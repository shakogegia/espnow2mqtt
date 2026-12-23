#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "espnow2mqtt/bytes.h"
#include "espnow2mqtt/protocol.h"
#include "espnow2mqtt/report.h"

namespace e2m {

// The start of every sealed packet from the bridge. An Ack packet is just this.
struct Ack {
  uint32_t in_reply_to = 0;
  bool commands_waiting = false;
  bool describe_again = false;
  bool resync = false;  // the bridge did not use the packet: seal it again with the new epoch
  bool nudge = false;   // answers nothing, asks a listening device for a Hello
  bool forgotten = false;  // the bridge deleted the device, which should drop its key
};

inline bool operator==(const Ack& a, const Ack& b) {
  return a.in_reply_to == b.in_reply_to && a.commands_waiting == b.commands_waiting &&
         a.describe_again == b.describe_again && a.resync == b.resync && a.nudge == b.nudge &&
         a.forgotten == b.forgotten;
}

Bytes encode(const Ack& ack);
Result<Ack> decode_ack(ByteView payload);

// One value of at most kMaxString bytes per path of the Hello, in the same
// order. nullopt means that the bridge doesn't know the state yet.
struct State {
  Ack ack;
  std::vector<std::optional<std::string>> values;
};

// Writes as many leading values as fit. The device asks again for the rest.
Bytes encode(const State& state);
Result<State> decode_state(ByteView payload);

struct Set {
  Ack ack;
  Seq batch;  // stays the same until the device confirms it
  std::vector<ReportItem> items;
};

constexpr size_t kMaxSetItems = kMaxSealedPayload - 14;  // bytes, for the items alone

Result<Bytes> encode(const Set& set);
Result<Set> decode_set(ByteView payload);

struct Hello {
  bool listening = false;
  std::optional<Seq> confirm;       // the batch that the device has applied
  std::vector<std::string> paths;  // the Home Assistant states that it wants
};

Result<Bytes> encode(const Hello& hello);
Result<Hello> decode_hello(ByteView payload);

struct Call {
  std::string action{};
  std::string entity_id{};  // may be empty
  std::string data{};       // the JSON text of an object, may be empty
};

Result<Bytes> encode(const Call& call);
Result<Call> decode_call(ByteView payload);

// domain.name, such as light.turn_on or light.desk. No character in it means
// anything in an MQTT topic or in JSON.
bool valid_id(std::string_view id);

// An entity id, or an entity id, '#' and an attribute name. The attribute can't
// be "state", because its topic is the one of the entity's state.
bool valid_path(std::string_view path);

}  // namespace e2m
