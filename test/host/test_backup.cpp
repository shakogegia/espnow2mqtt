#include "bridge_rig.h"
#include "espnow2mqtt/backup.h"
#include "espnow2mqtt/base64.h"

using namespace e2m;
using namespace rig;

namespace {

const BackupKey kKey = {1, 2, 3, 4};
const Mac kOldBridge = {0x34, 0x85, 0x18, 0x01, 0x02, 0x03};
const std::string kTopic = "espnow2mqtt/bridge/backup";

Backup example() {
  const Device hall = hall_device();
  const Device other = other_device();
  return {kOldBridge, 7, {{hall.mac, hall.key}, {other.mac, other.key}}};
}

std::string sealed(const Backup& backup = example()) {
  Result<std::string> text = seal_backup(kKey, backup);
  return text ? *text : "";
}

Bridge empty_bridge() {
  Bridge bridge(kBridge, kBridgeEpoch, 0);
  bridge.enable_backup(kKey, true);
  return bridge;
}

bool has(const std::vector<std::string>& topics, const std::string& topic) {
  return std::find(topics.begin(), topics.end(), topic) != topics.end();
}

}  // namespace

TEST(base64_matches_rfc_4648) {
  const std::pair<const char*, const char*> kExamples[] = {
      {"", ""},         {"f", "Zg=="},         {"fo", "Zm8="},        {"foo", "Zm9v"},
      {"foob", "Zm9vYg=="}, {"fooba", "Zm9vYmE="}, {"foobar", "Zm9vYmFy"},
  };
  for (const auto& [plain, encoded] : kExamples) {
    CHECK_EQ(to_base64(check::text(plain)), std::string(encoded));
    Result<Bytes> decoded = from_base64(encoded);
    REQUIRE_OK(decoded);
    CHECK_EQ(*decoded, check::text(plain));
  }
  Bytes all;
  for (int i = 0; i < 256; ++i) all.push_back(static_cast<uint8_t>(i));
  Result<Bytes> decoded = from_base64(to_base64(all));
  REQUIRE_OK(decoded);
  CHECK_EQ(*decoded, all);
  for (const char* bad : {"Z", "Zg", "Zg=", "Zh==", "Zg==Zg==", "Z=g=", "Zm9v\n", "Zm-v", "===="}) {
    CHECK_ERROR(from_base64(bad), Error::BadValue);
  }
}

TEST(a_backup_key_is_exactly_32_bytes) {
  CHECK(parse_backup_key(to_base64(Bytes(32, 7))).ok());
  CHECK_ERROR(parse_backup_key(to_base64(Bytes(31, 7))), Error::BadValue);
  CHECK_ERROR(parse_backup_key(to_base64(Bytes(33, 7))), Error::BadValue);
  CHECK_ERROR(parse_backup_key("a password"), Error::BadValue);
}

TEST(a_backup_opens_only_with_its_key_and_unchanged) {
  const std::string text = sealed();
  Result<Backup> opened = open_backup(kKey, text);
  REQUIRE_OK(opened);
  CHECK(opened->bridge == kOldBridge);
  CHECK_EQ(opened->epoch, 7u);
  REQUIRE(opened->devices.size() == 2);
  CHECK(opened->devices[1].mac == other_device().mac);
  CHECK(opened->devices[1].key.bytes == other_device().key.bytes);

  BackupKey other = kKey;
  other[31] ^= 1;
  CHECK_ERROR(open_backup(other, text), Error::AuthFailed);
  for (size_t i = 0; i < text.size(); ++i) {
    std::string changed = text;
    changed[i] = changed[i] == 'A' ? 'B' : 'A';
    CHECK(!open_backup(kKey, changed).ok());
    CHECK(!open_backup(kKey, text.substr(0, i)).ok());
  }
  CHECK_ERROR(open_backup(kKey, "hello"), Error::BadMagic);
}

TEST(a_backup_shows_nothing_of_what_it_holds) {
  const std::string text = sealed();
  Result<Bytes> raw = from_base64(text.substr(text.find(':') + 1));
  REQUIRE_OK(raw);
  for (const Backup::Device& device : example().devices) {
    const auto& key = device.key.bytes;
    CHECK(std::search(raw->begin(), raw->end(), key.begin(), key.begin() + 4) == raw->end());
    CHECK(std::search(raw->begin(), raw->end(), device.mac.begin(), device.mac.end()) == raw->end());
  }
  // Nothing at the start stays the same when only the epoch changes, so no
  // keystream is used twice.
  Backup next = example();
  next.epoch++;
  const std::string later = sealed(next);
  const size_t start = text.find(':') + 1;
  CHECK(text.substr(start, 8) != later.substr(start, 8));
  CHECK(text.substr(start + 24, 8) != later.substr(start + 24, 8));
}

// Over Wi-Fi it can come in parts, but over USB it has to fit the buffer with the topic
TEST(the_largest_backup_fits_a_message_over_usb) {
  Backup backup = example();
  backup.devices.resize(kMaxDevices);
  CHECK(sealed(backup).size() < 2048);
}

TEST(a_restored_epoch_is_far_above_both_and_never_wraps) {
  CHECK(*epoch_after_restore(7, 3, 0) == 7u + 0x1000000);
  CHECK(*epoch_after_restore(3, 7, 0) == 7u + 0x1000000);
  CHECK(*epoch_after_restore(7, 3, 1) != *epoch_after_restore(7, 3, 2));
  CHECK(*epoch_after_restore(7, 3, UINT32_MAX) < 0x3000000);
  CHECK_ERROR(epoch_after_restore(UINT32_MAX - 0x1000001, 0, 0), Error::OutOfCounters);
  CHECK_ERROR(epoch_after_restore(UINT32_MAX, 0, 0), Error::OutOfCounters);
}

TEST(a_bridge_without_a_backup_key_makes_no_backup) {
  Device device = hall_device();
  Bridge bridge(kBridge, kBridgeEpoch, 0);
  bridge.restore({device.mac, {device.key, {}}});
  const Effects out = connect(bridge);
  CHECK(!has(topics(out), kTopic));
  CHECK(!has(out.subscribe, kTopic));
  CHECK(!bridge.on_mqtt_message(kTopic, sealed(), kNow).restore.has_value());
}

TEST(a_bridge_with_devices_backs_them_up_and_ignores_the_broker) {
  Device device = hall_device();
  Bridge bridge(kBridge, kBridgeEpoch, 0);
  bridge.restore({device.mac, {device.key, {}}});
  bridge.enable_backup(kKey, true);
  const Effects out = connect(bridge);
  CHECK(!has(out.subscribe, kTopic));
  Result<Backup> backup = open_backup(kKey, payload_on(out, kTopic));
  REQUIRE_OK(backup);
  CHECK(backup->bridge == kBridge);
  CHECK_EQ(backup->epoch, kBridgeEpoch + kEpochBlock - 1);
  REQUIRE(backup->devices.size() == 1);
  CHECK(backup->devices[0].mac == device.mac);
  CHECK(!bridge.on_mqtt_message(kTopic, sealed(), kNow).restore.has_value());
}

TEST(an_empty_bridge_restores_and_does_not_overwrite) {
  Bridge bridge = empty_bridge();
  Effects out = connect(bridge);
  CHECK(has(out.subscribe, kTopic));
  CHECK(!has(topics(out), kTopic));

  CHECK(!bridge.on_mqtt_message(kTopic, "", kNow).restore.has_value());
  out = bridge.on_mqtt_message(kTopic, "garbage", kNow);
  CHECK(payload_on(out, kBridgeStateTopic).find("Failed, BadMagic") != std::string::npos);
  CHECK(!has(topics(out), kTopic));

  out = bridge.on_mqtt_message(kTopic, sealed(), kNow);
  REQUIRE(out.restore.has_value());
  CHECK_EQ(out.restore->devices.size(), 2u);
  CHECK_EQ(payload_on(out, "homeassistant/device/espnow2mqtt_bridge_348518010203/config"),
           std::string(""));
}

TEST(a_backup_with_too_many_devices_is_refused) {
  Backup backup = example();
  backup.devices.resize(kMaxDevices + 1);
  Bridge bridge = empty_bridge();
  connect(bridge);
  const Effects out = bridge.on_mqtt_message(kTopic, sealed(backup), kNow);
  CHECK(!out.restore.has_value());
  CHECK(payload_on(out, kBridgeStateTopic).find("Failed, TooManyDevices") != std::string::npos);
}
