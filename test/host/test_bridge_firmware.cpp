// The check of the bridge's own updates.

#include <algorithm>
#include <cstring>
#include <random>
#include <string>

#include "check.h"
#include "espnow2mqtt/bridge_firmware.h"
#include "espnow2mqtt/firmware.h"
#include "signer.h"

using namespace e2m;

namespace {

constexpr uint32_t kImageSize = 5000;
constexpr char kVersion[] = "0.44.0";
constexpr uint32_t kBuild = 44000;

const Signer& project() {
  static const Signer signer;
  return signer;
}

const Signer& spare() {
  static const Signer signer;
  return signer;
}

const Signer& stranger() {
  static const Signer signer;
  return signer;
}

struct Flash : StoredFirmware {
  Bytes content;

  bool read(uint32_t offset, uint8_t* data, size_t size) override {
    if (offset + size > content.size()) return false;
    std::memcpy(data, content.data() + offset, size);
    return true;
  }
};

Bytes image() {
  Bytes bytes(kImageSize);
  std::mt19937 random(1);
  for (uint8_t& byte : bytes) byte = static_cast<uint8_t>(random());
  return bytes;
}

// The flash is longer than the firmware, and was erased before
Flash flash_with(Bytes content) {
  Flash flash;
  flash.content = std::move(content);
  flash.content.resize(kImageSize + 4096, 0xff);
  return flash;
}

std::optional<BridgeFirmwareProblem> check_it(Flash flash, uint32_t oldest = kBuild) {
  return check_bridge_firmware(flash, kImageSize, {project().public_key(), spare().public_key()},
                               oldest);
}

}  // namespace

TEST(a_bridge_takes_a_firmware_that_one_of_its_keys_signed) {
  const Bytes firmware = image();
  CHECK(!check_it(flash_with(sealed(firmware, bridge_manifest(firmware, kVersion), project()))));
  CHECK(!check_it(flash_with(sealed(firmware, bridge_manifest(firmware, kVersion), spare()))));
  CHECK(check_it(flash_with(sealed(firmware, bridge_manifest(firmware, kVersion), stranger()))) ==
        BridgeFirmwareProblem::WrongKey);
}

TEST(a_bridge_refuses_a_firmware_without_a_signature) {
  const Bytes firmware = image();
  CHECK(check_it(flash_with(firmware)) == BridgeFirmwareProblem::NotSigned);
  Bytes zeros = firmware;
  zeros.resize(kImageSize + 4096);
  CHECK(check_it(flash_with(zeros)) == BridgeFirmwareProblem::NotSigned);

  // The image fills the partition, or the signature doesn't fit any more
  Flash full;
  full.content = firmware;
  CHECK(check_it(full) == BridgeFirmwareProblem::NotSigned);
  full.content = sealed(firmware, bridge_manifest(firmware, kVersion), project());
  full.content.pop_back();
  CHECK(check_it(full) == BridgeFirmwareProblem::NotSigned);
}

TEST(a_bridge_sees_every_changed_byte_of_a_firmware) {
  const Bytes firmware = image();
  const Bytes good = sealed(firmware, bridge_manifest(firmware, kVersion), project());
  for (size_t at = 0; at < good.size(); at += at < kImageSize - 100 ? 499 : 1) {
    Bytes changed = good;
    changed[at] ^= 1;
    CHECK(check_it(flash_with(changed)).has_value());
  }
}

TEST(a_signature_is_only_for_its_own_image) {
  const Bytes firmware = image();
  Manifest shorter = bridge_manifest(firmware, kVersion);
  shorter.size--;
  CHECK(check_it(flash_with(sealed(firmware, shorter, project()))) == BridgeFirmwareProblem::WrongContent);
  Bytes other = firmware;
  other[17]++;
  CHECK(check_it(flash_with(sealed(other, bridge_manifest(firmware, kVersion), project()))) ==
        BridgeFirmwareProblem::WrongContent);
}

TEST(a_bridge_refuses_a_signed_firmware_that_is_older_or_for_a_device) {
  const Bytes firmware = image();
  const Bytes good = sealed(firmware, bridge_manifest(firmware, kVersion), project());
  CHECK(!check_it(flash_with(good), kBuild - 1));
  CHECK(check_it(flash_with(good), kBuild + 1) == BridgeFirmwareProblem::TooOld);
  Manifest device = bridge_manifest(firmware, kVersion);
  device.product = "sensor";
  CHECK(check_it(flash_with(sealed(firmware, device, project()))) == BridgeFirmwareProblem::NotSigned);
}

TEST(a_bridge_refuses_a_firmware_that_it_can_not_read) {
  const Bytes firmware = image();
  struct Broken final : StoredFirmware {
    Flash flash;
    bool read(uint32_t offset, uint8_t* data, size_t size) override {
      return offset != 2048 && flash.read(offset, data, size);
    }
  } broken;
  broken.flash = flash_with(sealed(firmware, bridge_manifest(firmware, kVersion), project()));
  CHECK(check_bridge_firmware(broken, kImageSize, {project().public_key()}, 0) ==
        BridgeFirmwareProblem::Unreadable);
  CHECK(check_bridge_firmware(broken.flash, kImageSize, {}, 0) == BridgeFirmwareProblem::WrongKey);
}

TEST(a_bridge_reads_what_the_tool_signed) {
  // By tools/sign_firmware.py. test/tools/test_sign_firmware.py has the same facts
  SigningKey key;
  const Bytes point = check::hex(
      "0407069935df72d689406048411520e5604afd266767056f045749bdb8680dfca6"
      "d80ef27cf2d9eef22cc1a37e654e8430ca4083a9f819de3d54c46e830ff57470");
  std::copy(point.begin(), point.end(), key.begin());
  Flash flash;
  flash.content = check::text("an image");
  const Bytes seal = check::hex(
      "88"
      "65326d2d6669726d776172652d310a6272696467655f75736206302e34342e30e0ab000008000000"
      "a5df3fde7b200c3fa2791144c7e05c5c2bced4c6ad863d3a4cf76c972c1712f9"
      "433804d2ac481d90a42a2456af1f9651bb61ee7e4acb8ed427d07f0f753eaa2f"
      "8a9c6de673c7f3a6d36aab3954d6228e6a3a3e07c7632a4ee081fb19881a7a9e");
  flash.content.insert(flash.content.end(), seal.begin(), seal.end());
  CHECK(!check_bridge_firmware(flash, 8, {key}, build_of_version("0.44.0")));
}

TEST(a_newer_version_has_a_higher_build_number) {
  CHECK_EQ(build_of_version("0.44.0"), kBuild);
  CHECK_EQ(build_of_version("1.2.3"), 1002003u);
  CHECK(build_of_version("0.44.0") < build_of_version("0.44.1"));
  CHECK(build_of_version("0.99.99") < build_of_version("1.0.0"));
  CHECK(build_of_version(kLibraryVersion) > 0);
  for (const char* wrong : {"", "dev", "1.2", "1.2.", "1.2.3.4", "1.2.3-beta", "1.1000.0", "-1.2.3"})
    CHECK_EQ(build_of_version(wrong), 0u);
}
