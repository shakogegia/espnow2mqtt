#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "espnow2mqtt/bytes.h"
#include "espnow2mqtt/crypto.h"
#include "espnow2mqtt/error.h"

namespace e2m {

// The signed facts about one firmware. tools/ota.py makes it, the broker
// keeps it, and a device believes nothing else about a firmware.
struct Manifest {
  std::string product;
  std::string version;  // for people
  uint32_t build = 0;   // a device only installs a higher one than its own
  uint32_t size = 0;
  Digest sha256{};
  Signature signature{};
};

constexpr size_t kMaxProduct = 32;
constexpr size_t kMaxFirmwareVersion = 31;

Result<Manifest> decode_manifest(ByteView encoded);

// Only tests and tools sign, so the signature may still be empty here.
Result<Bytes> encode(const Manifest& manifest);

// Whether the owner of the key made it. Takes a few 100 ms on a chip.
bool is_authentic(const Manifest& manifest, const SigningKey& key);

// a-z, 0-9 and _, because it is a part of MQTT topics.
bool valid_product(std::string_view product);

// The firmware is on the broker in blocks of this size, and the last one is
// shorter. The bridge has RAM for three.
constexpr uint32_t kFirmwareBlock = 2000;
// What fits into one packet to the device.
constexpr uint32_t kFirmwareChunk = 200;
static_assert(kFirmwareBlock % kFirmwareChunk == 0);
// How many packets of them one Fetch can get, all from the same block. A device can't take
// frames while it erases a part of its flash, so its radio has to hold this many.
constexpr uint8_t kMaxChunksPerFetch = 5;
// The same between two ESP32s that can use longer frames. Two of them have a whole block.
constexpr uint32_t kLongFirmwareChunk = 1000;
constexpr uint8_t kMaxLongChunksPerFetch = 2;
static_assert(kFirmwareBlock % kLongFirmwareChunk == 0 && kLongFirmwareChunk % kFirmwareChunk == 0);

std::string manifest_topic(std::string_view product);
std::string block_topic(std::string_view product, uint32_t build, uint32_t index);

struct FirmwareTopic {
  std::string_view product;
  std::optional<uint32_t> build{};  // of a block, none for a manifest
  uint32_t index = 0;
};

// The reverse of the two. nullopt for any other topic.
std::optional<FirmwareTopic> parse_firmware_topic(std::string_view topic);

// Why a device did not install a firmware.
enum class UpdateProblem : uint8_t {
  BadManifest,
  WrongProduct,
  NotNewer,
  BadSignature,
  Incomplete,
  WrongContent,
  NoRoom,
  FlashFailed,
  NeedsReset,
};

const char* update_problem_text(UpdateProblem problem);

// What a firmware says about itself, for updates through the bridge. Make it a
// constant and give its address to DeviceOptions::updates. tools/ota.py
// finds it in the binary by its marker, so don't change the order or the sizes.
struct Updates {
  char marker[16] = "e2m-firmware-1";
  char product[36];     // the same for all devices that take the same firmware
  char version[32];     // for people
  char public_key[92];  // of tools/ota.py key
  uint32_t build;       // raise it for every firmware that you publish
};
static_assert(sizeof(Updates) == 180);

}  // namespace e2m
