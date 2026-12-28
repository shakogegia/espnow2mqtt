#include "espnow2mqtt/bridge_firmware.h"

#include <algorithm>
#include <array>
#include <charconv>

#include "espnow2mqtt/firmware.h"

namespace e2m {
namespace {

constexpr size_t kReadAtOnce = 1024;

std::optional<Digest> digest_of(StoredFirmware& firmware, uint32_t size) {
  Sha256 hash;
  std::array<uint8_t, kReadAtOnce> buffer;
  for (uint32_t at = 0; at < size;) {
    const size_t part = std::min<size_t>(buffer.size(), size - at);
    if (!firmware.read(at, buffer.data(), part)) return std::nullopt;
    hash.add({buffer.data(), part});
    at += part;
  }
  const Result<Digest> digest = hash.finish();
  if (!digest) return std::nullopt;
  return *digest;
}

}  // namespace

std::optional<BridgeFirmwareProblem> check_bridge_firmware(StoredFirmware& firmware,
                                                           uint32_t image_size,
                                                           const std::vector<SigningKey>& keys,
                                                           uint32_t oldest_build) {
  // Without room for a signature, this fails to read
  uint8_t size = 0;
  if (!firmware.read(image_size, &size, 1) || size == 0) return BridgeFirmwareProblem::NotSigned;
  Bytes encoded(size);
  if (!firmware.read(image_size + 1, encoded.data(), encoded.size())) {
    return BridgeFirmwareProblem::NotSigned;
  }
  const Result<Manifest> manifest = decode_manifest(encoded);
  if (!manifest || manifest->product.compare(0, kBridgeProduct.size(), kBridgeProduct) != 0) {
    return BridgeFirmwareProblem::NotSigned;
  }
  if (std::none_of(keys.begin(), keys.end(),
                   [&](const SigningKey& key) { return is_authentic(*manifest, key); })) {
    return BridgeFirmwareProblem::WrongKey;
  }
  if (manifest->build < oldest_build) return BridgeFirmwareProblem::TooOld;
  if (manifest->size != image_size) return BridgeFirmwareProblem::WrongContent;
  const std::optional<Digest> digest = digest_of(firmware, image_size);
  if (!digest) return BridgeFirmwareProblem::Unreadable;
  if (*digest != manifest->sha256) return BridgeFirmwareProblem::WrongContent;
  return std::nullopt;
}

const char* bridge_firmware_problem_text(BridgeFirmwareProblem problem) {
  switch (problem) {
    case BridgeFirmwareProblem::Unreadable:
      return "The bridge can't read the new firmware from its flash";
    case BridgeFirmwareProblem::NotSigned:
      return "The firmware isn't signed, so the bridge doesn't install it";
    case BridgeFirmwareProblem::WrongKey:
      return "The firmware isn't signed with a key that the bridge trusts";
    case BridgeFirmwareProblem::WrongContent:
      return "Somebody changed the firmware after it was signed, or it arrived damaged";
    case BridgeFirmwareProblem::TooOld:
      return "The firmware is older than the one on the bridge";
  }
  return "The bridge doesn't trust the firmware";
}

uint32_t build_of_version(std::string_view version) {
  constexpr uint32_t kStep = 1000;
  uint32_t build = 0;
  const char* at = version.data();
  const char* const end = at + version.size();
  for (int part = 0; part < 3; part++) {
    if (part > 0 && (at == end || *at++ != '.')) return 0;
    uint32_t number = 0;
    const auto [stop, error] = std::from_chars(at, end, number);
    if (error != std::errc() || number >= kStep) return 0;
    build = build * kStep + number;
    at = stop;
  }
  return at == end ? build : 0;
}

}  // namespace e2m
