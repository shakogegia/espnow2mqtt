#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "espnow2mqtt/bytes.h"
#include "espnow2mqtt/crypto.h"

namespace e2m {

// A signed firmware of the bridge is the image, then the size of a Manifest as one byte, then
// the Manifest, which tools/sign_firmware.py makes. The chip ignores what follows an image. So
// a bridge from before the signatures can install the file too, over Wi-Fi and over a cable.

// The product in the Manifest starts with this. A firmware for a device never does.
constexpr std::string_view kBridgeProduct = "bridge";

// A firmware in the flash
class StoredFirmware {
 public:
  virtual bool read(uint32_t offset, uint8_t* data, size_t size) = 0;

 protected:
  ~StoredFirmware() = default;
};

enum class BridgeFirmwareProblem : uint8_t {
  Unreadable,
  NotSigned,
  WrongKey,
  WrongContent,
  TooOld,
};

const char* bridge_firmware_problem_text(BridgeFirmwareProblem problem);

// Why the bridge must not start this firmware, or nullopt if one of the keys signed it.
// image_size is what the chip runs, without what follows it.
std::optional<BridgeFirmwareProblem> check_bridge_firmware(StoredFirmware& firmware,
                                                           uint32_t image_size,
                                                           const std::vector<SigningKey>& keys,
                                                           uint32_t oldest_build);

// The build number of a version such as 0.44.0, or 0 for anything else.
uint32_t build_of_version(std::string_view version);

}  // namespace e2m
