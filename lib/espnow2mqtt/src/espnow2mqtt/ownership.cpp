#include "espnow2mqtt/ownership.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <iterator>

#include "espnow2mqtt/discovery.h"

namespace e2m {
namespace {

constexpr std::string_view kPrefix = "espnow2mqtt/";
constexpr std::string_view kOwner = "/owner";
constexpr std::string_view kReachable = "/reachable";
constexpr std::string_view kMayRead = "/may_read";
constexpr const char* kReachableTexts[] = {"online", "awake", "offline"};
constexpr size_t kMacDigits = 12;
constexpr size_t kMaxReadable = 32;  // as many as a device can watch

// All digits of the text, or nothing.
template <class Number>
bool read(std::string_view text, int base, Number& out) {
  const char* end = text.data() + text.size();
  const std::from_chars_result parsed = std::from_chars(text.data(), end, out, base);
  return parsed.ec == std::errc() && parsed.ptr == end;
}

bool read(std::string_view text, Mac& mac) {
  if (text.size() != kMacDigits) return false;
  for (size_t i = 0; i < mac.size(); ++i) {
    if (!read(text.substr(2 * i, 2), 16, mac[i])) return false;
  }
  return true;
}

std::string device_topic(const Mac& device, std::string_view part) {
  return std::string(kPrefix) + mac_text(device) + std::string(part);
}

std::optional<Mac> parse_device_topic(std::string_view topic, std::string_view part) {
  Mac mac;
  if (topic.size() != kPrefix.size() + kMacDigits + part.size() ||
      topic.substr(0, kPrefix.size()) != kPrefix ||
      topic.substr(kPrefix.size() + kMacDigits) != part ||
      !read(topic.substr(kPrefix.size(), kMacDigits), mac)) {
    return std::nullopt;
  }
  return mac;
}

}  // namespace

std::string_view next_word(std::string_view& text) {
  const size_t end = std::min(text.find(' '), text.size());
  const std::string_view word = text.substr(0, end);
  text.remove_prefix(std::min(end + 1, text.size()));
  return word;
}

std::string mark_text(uint64_t key_mark) {
  char text[17];
  std::snprintf(text, sizeof text, "%08lx%08lx", static_cast<unsigned long>(key_mark >> 32),
                static_cast<unsigned long>(key_mark & 0xFFFFFFFF));
  return text;
}

std::optional<uint64_t> parse_mark(std::string_view text) {
  uint64_t mark = 0;
  return read(text, 16, mark) ? std::optional<uint64_t>(mark) : std::nullopt;
}

std::optional<Mac> parse_mac(std::string_view text) {
  Mac mac;
  return read(text, mac) ? std::optional<Mac>(mac) : std::nullopt;
}

bool valid_bridge_name(std::string_view name) {
  if (name.empty() || name.size() > kMaxBridgeName || name == "firmware") return false;
  const bool allowed = std::all_of(name.begin(), name.end(), [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
  });
  Mac mac;
  return allowed && !read(name, mac);
}

std::string bridge_name_from(const Mac& bridge) {
  return std::string(kDefaultBridgeName) + "_" + mac_text(bridge).substr(6);
}

std::string BridgeId::topic(std::string_view part) const {
  return std::string(kPrefix) + name + "/" + std::string(part);
}

std::string_view BridgeId::part_of(std::string_view topic) const {
  const size_t start = kPrefix.size() + name.size() + 1;
  if (topic.size() <= start || topic.substr(0, kPrefix.size()) != kPrefix ||
      topic.substr(kPrefix.size(), name.size()) != name || topic[start - 1] != '/') {
    return {};
  }
  return topic.substr(start);
}

std::string claim_text(const Claim& claim) {
  return mac_text(claim.bridge) + (claim.answer ? " answer" : " ask");
}

std::optional<Claim> parse_claim(std::string_view text) {
  Claim claim;
  if (!read(next_word(text), claim.bridge)) return std::nullopt;
  if (text != "answer" && text != "ask") return std::nullopt;
  claim.answer = text == "answer";
  return claim;
}

std::vector<std::pair<Mac, Mac>> parse_connections(std::string_view text) {
  std::vector<std::pair<Mac, Mac>> connections;
  while (!text.empty()) {
    std::string_view word = next_word(text);
    const size_t equals = std::min(word.find('='), word.size());
    const std::string_view way = word.substr(std::min(equals + 1, word.size()));
    Mac device;
    Mac radio;
    if (!read(word.substr(0, equals), device)) continue;
    if (way == "direct") {
      radio = device;
    } else if (!read(way, radio)) {
      continue;
    }
    connections.emplace_back(device, radio);
  }
  return connections;
}

std::string owner_topic(const Mac& device) { return device_topic(device, kOwner); }

std::optional<Mac> parse_owner_topic(std::string_view topic) {
  return parse_device_topic(topic, kOwner);
}

std::string owner_text(const Owner& owner) {
  return mac_text(owner.bridge) + " " + std::to_string(owner.epoch) + " " +
         mark_text(owner.key_mark);
}

std::optional<Owner> parse_owner(std::string_view text) {
  Owner owner;
  if (!read(next_word(text), owner.bridge) || !read(next_word(text), 10, owner.epoch) ||
      !read(text, 16, owner.key_mark)) {
    return std::nullopt;
  }
  return owner;
}

std::string reachable_topic(const Mac& device) { return device_topic(device, kReachable); }

std::optional<Mac> parse_reachable_topic(std::string_view topic) {
  return parse_device_topic(topic, kReachable);
}

const char* reachable_text(Reachable reachable) {
  return kReachableTexts[static_cast<size_t>(reachable)];
}

std::optional<Reachable> parse_reachable(std::string_view text) {
  const auto found = std::find(std::begin(kReachableTexts), std::end(kReachableTexts), text);
  if (found == std::end(kReachableTexts)) return std::nullopt;
  return static_cast<Reachable>(found - std::begin(kReachableTexts));
}

std::string may_read_topic(const Mac& device) { return device_topic(device, kMayRead); }

std::optional<Mac> parse_may_read_topic(std::string_view topic) {
  return parse_device_topic(topic, kMayRead);
}

std::vector<std::string> parse_may_read(std::string_view text, uint64_t key_mark) {
  std::vector<std::string> paths;
  if (parse_mark(next_word(text)) != key_mark) return paths;
  while (!text.empty() && paths.size() < kMaxReadable) paths.emplace_back(next_word(text));
  return paths;
}

uint64_t key_mark(const Key& key) {
  constexpr char kLabel[] = "espnow2mqtt owner v1";
  const Result<Digest> digest = hmac_sha256(
      key.bytes, ByteView(reinterpret_cast<const uint8_t*>(kLabel), sizeof kLabel - 1));
  if (!digest) return 0;  // a chip that can't do this can't do pairing either
  uint64_t mark = 0;
  for (size_t i = 0; i < sizeof mark; ++i) mark = mark << 8 | (*digest)[i];
  return mark;
}

}  // namespace e2m
