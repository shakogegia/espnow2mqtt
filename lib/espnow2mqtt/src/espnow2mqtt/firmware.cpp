#include "espnow2mqtt/firmware.h"

#include <algorithm>
#include <charconv>
#include <iterator>

namespace e2m {
namespace {

// Also keeps a signature for something else from being taken for one of these.
constexpr char kLabel[] = "e2m-firmware-1";
constexpr size_t kLabelSize = sizeof kLabel - 1;
constexpr size_t kMaxManifest = kFirmwareChunk;

constexpr std::string_view kTopicPrefix = "espnow2mqtt/firmware/";

ByteView label() { return {reinterpret_cast<const uint8_t*>(kLabel), kLabelSize}; }

Result<Bytes> signed_part(const Manifest& m) {
  Writer w(kMaxManifest - std::tuple_size_v<Signature>);
  w.bytes(label());
  w.str(m.product);
  w.str(m.version);
  w.u32(m.build);
  w.u32(m.size);
  w.bytes(m.sha256);
  return std::move(w).finish();
}

Result<void> check(const Manifest& m) {
  if (!valid_product(m.product)) return Error::BadKey;
  if (m.version.size() > kMaxFirmwareVersion) return Error::BadString;
  if (m.size == 0) return Error::BadValue;
  return {};
}

std::optional<uint32_t> number(std::string_view text) {
  uint32_t value = 0;
  const char* end = text.data() + text.size();
  const auto [stop, error] = std::from_chars(text.data(), end, value);
  if (error != std::errc() || stop != end) return std::nullopt;
  return value;
}

}  // namespace

Result<Manifest> decode_manifest(ByteView encoded) {
  Reader r(encoded);
  const auto found = r.array<kLabelSize>();
  if (!std::equal(found.begin(), found.end(), kLabel)) return Error::BadMagic;
  Manifest m;
  m.product = r.str();
  m.version = r.str();
  m.build = r.u32();
  m.size = r.u32();
  m.sha256 = r.array<std::tuple_size_v<Digest>>();
  m.signature = r.array<std::tuple_size_v<Signature>>();
  if (Result<void> status = r.finish(); !status) return status.error();
  if (Result<void> valid = check(m); !valid) return valid.error();
  return m;
}

Result<Bytes> encode(const Manifest& m) {
  if (Result<void> valid = check(m); !valid) return valid.error();
  Result<Bytes> out = signed_part(m);
  if (out) out->insert(out->end(), m.signature.begin(), m.signature.end());
  return out;
}

bool is_authentic(const Manifest& m, const SigningKey& key) {
  const Result<Bytes> message = signed_part(m);
  return message && verify(key, *message, m.signature).ok();
}

bool valid_product(std::string_view product) {
  return !product.empty() && product.size() <= kMaxProduct &&
         std::all_of(product.begin(), product.end(), [](char c) {
           return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
         });
}

std::string manifest_topic(std::string_view product) {
  return std::string(kTopicPrefix) + std::string(product);
}

std::string block_topic(std::string_view product, uint32_t build, uint32_t index) {
  return manifest_topic(product) + "/" + std::to_string(build) + "/" + std::to_string(index);
}

std::optional<FirmwareTopic> parse_firmware_topic(std::string_view topic) {
  if (topic.substr(0, kTopicPrefix.size()) != kTopicPrefix) return std::nullopt;
  topic.remove_prefix(kTopicPrefix.size());
  FirmwareTopic out;
  const size_t slash = topic.find('/');
  out.product = topic.substr(0, slash);
  if (!valid_product(out.product)) return std::nullopt;
  if (slash == std::string_view::npos) return out;
  topic.remove_prefix(slash + 1);
  const size_t second = topic.find('/');
  if (second == std::string_view::npos) return std::nullopt;
  out.build = number(topic.substr(0, second));
  const std::optional<uint32_t> index = number(topic.substr(second + 1));
  if (!out.build || !index) return std::nullopt;
  out.index = *index;
  return out;
}

const char* update_problem_text(UpdateProblem problem) {
  switch (problem) {
    case UpdateProblem::BadManifest:
      return "the description of the firmware is damaged";
    case UpdateProblem::WrongProduct:
      return "the firmware is for another product";
    case UpdateProblem::NotNewer:
      return "its build number is not higher than the one of the device";
    case UpdateProblem::BadSignature:
      return "it is not signed with the key that the device trusts";
    case UpdateProblem::Incomplete:
      return "a part of the firmware is missing on the MQTT server, so publish it again";
    case UpdateProblem::WrongContent:
      return "the firmware on the MQTT server is damaged, so publish it again";
    case UpdateProblem::NoRoom:
      return "the device has no room for it. An ESP32 needs a partition table with two apps, and an "
             "ESP8266 needs as much free flash as the new firmware is big";
    case UpdateProblem::FlashFailed:
      return "the device can't write or start it";
    case UpdateProblem::NeedsReset:
      return "after an install over USB, an ESP8266 needs one reset. Press RST on the board, or "
             "unplug it and plug it in again. Then try again";
  }
  return "the device gave a reason that this bridge doesn't know";
}

}  // namespace e2m
