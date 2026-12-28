#include "signed_updates.h"

#ifdef USE_ESP32

#include <esp_ota_ops.h>

#ifdef USE_ESPNOW2MQTT_SIGNED_UPDATES

#include <esp_attr.h>
#include <esp_image_format.h>
#include <esp_system.h>

#include <optional>
#include <vector>

#include "esphome/core/application.h"
#include "esphome/core/log.h"

#include "espnow2mqtt/bridge_firmware.h"
#include "espnow2mqtt/protocol.h"

// ESPHome writes and checks a new firmware, and then calls this one function to start it with the next restart. The
// linker puts our function in its place, see __init__.py. So nothing can start before its signature is checked, also if
// the power fails at any moment.
extern "C" esp_err_t __real_esp_ota_set_boot_partition(const esp_partition_t *partition);
extern "C" esp_err_t __wrap_esp_ota_set_boot_partition(const esp_partition_t *partition);

namespace esphome::espnow2mqtt {

static const char *const TAG = "espnow2mqtt.updates";

static std::vector<e2m::SigningKey> &trusted_keys() {
  static std::vector<e2m::SigningKey> keys;
  return keys;
}

static const char *problem_text{nullptr};

// Whether the firmware that runs now has a right signature
static bool runs_signed{false};

// If the check crashes or hangs on some chip, the bridge would restart in it again and again. This memory outlives such a
// restart, but not a power cut. Then the next start goes on without the check.
static constexpr uint32_t CHECK_RUNS = 0x51C4EC25;
static __NOINIT_ATTR volatile uint32_t running_check;
static bool check_works{false};

namespace {

class AppPartition final : public e2m::StoredFirmware {
 public:
  explicit AppPartition(const esp_partition_t *partition) : partition_(partition) {}

  bool read(uint32_t offset, uint8_t *data, size_t size) override {
    App.feed_wdt();
    return esp_partition_read(this->partition_, offset, data, size) == ESP_OK;
  }

 private:
  const esp_partition_t *partition_;
};

}  // namespace

static std::optional<e2m::BridgeFirmwareProblem> check(const esp_partition_t *partition, uint32_t oldest_build) {
  const esp_partition_pos_t position = {.offset = partition->address, .size = partition->size};
  esp_image_metadata_t image = {};
  if (esp_image_get_metadata(&position, &image) != ESP_OK)
    return e2m::BridgeFirmwareProblem::Unreadable;
  AppPartition firmware(partition);
  return e2m::check_bridge_firmware(firmware, image.image_len, trusted_keys(), oldest_build);
}

void trust_update_key(const e2m::SigningKey &key) { trusted_keys().push_back(key); }

// Anything else can be a crash, on one chip or another
static bool restarted_from_outside() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:
    case ESP_RST_EXT:
    case ESP_RST_BROWNOUT:
    case ESP_RST_USB:
    case ESP_RST_JTAG:
      return true;
    default:
      return false;
  }
}

void check_running_firmware() {
  check_works = running_check != CHECK_RUNS || restarted_from_outside();
  runs_signed = false;
  if (check_works) {
    running_check = CHECK_RUNS;
    runs_signed = !check(esp_ota_get_running_partition(), 0);
  }
  running_check = 0;
}

const char *signature_problem() { return problem_text; }

void clear_signature_problem() { problem_text = nullptr; }

esp_err_t start_again(const esp_partition_t *partition) { return __real_esp_ota_set_boot_partition(partition); }

static bool may_start(const esp_partition_t *partition) {
  problem_text = nullptr;
  if (!check_works) {
    ESP_LOGW(TAG, "The bridge restarted while it checked its own firmware, so it installs this one without a check");
    return true;
  }
  const auto problem = check(partition, e2m::build_of_version(e2m::kLibraryVersion));
  if (!problem) {
    ESP_LOGI(TAG, "The signature of the new firmware is right");
    return true;
  }
  const char *const text = e2m::bridge_firmware_problem_text(*problem);
  // Every firmware with these keys has a signature that fits them. If the running one has none, somebody built it
  // without the project's key, or the check itself doesn't work. Then it must not keep the bridge from its next update.
  if (!runs_signed) {
    ESP_LOGW(TAG, "%s. The firmware that runs now has no right signature either, so the bridge installs it anyway", text);
    return true;
  }
  problem_text = text;
  ESP_LOGE(TAG, "%s", text);
  // So that nothing else can start it either
  if (esp_partition_erase_range(partition, 0, partition->erase_size) != ESP_OK)
    ESP_LOGW(TAG, "Can't erase it");
  return false;
}

}  // namespace esphome::espnow2mqtt

esp_err_t __wrap_esp_ota_set_boot_partition(const esp_partition_t *partition) {
  using namespace esphome::espnow2mqtt;
  if (partition != nullptr && partition != esp_ota_get_running_partition() && !may_start(partition))
    return ESP_ERR_OTA_VALIDATE_FAILED;
  return __real_esp_ota_set_boot_partition(partition);
}

#else

namespace esphome::espnow2mqtt {

const char *signature_problem() { return nullptr; }

void clear_signature_problem() {}

esp_err_t start_again(const esp_partition_t *partition) { return esp_ota_set_boot_partition(partition); }

}  // namespace esphome::espnow2mqtt

#endif

#endif  // USE_ESP32
