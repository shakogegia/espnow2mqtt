// Compiled once for each version of the library, with the chip's software of sdk/.

#include "firmware.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "esphome/core/preferences.h"
#include "espnow2mqtt/esp8266_device.h"

#ifdef E2M_RELEASED
namespace released {

using namespace esphome;

// From components/espnow2mqtt_device/espnow2mqtt_device.cpp of 0.28.1, which has it between
// the rest of the component.
class PreferencesPort final : public e2m::Esp8266Port {
 public:
  PreferencesPort()
      : flash_(global_preferences->make_preference<e2m::DeviceFlash>(PREFERENCES_KEY, true)),
        rtc_(global_preferences->make_preference<e2m::DeviceRtc>(PREFERENCES_KEY, false)) {}

  std::optional<e2m::DeviceFlash> load() override {
    e2m::DeviceFlash flash;
    if (!this->flash_.load(&flash))
      return e2m::DeviceFlash{};
    return flash;
  }
  bool save(const e2m::DeviceFlash &flash) override { return this->flash_.save(&flash) && global_preferences->sync(); }

  std::optional<e2m::UpdateProblem> store_firmware(const e2m::FirmwarePart &part) override {
    const auto problem = e2m::Esp8266Port::store_firmware(part);
    if (!problem && part.last)
      esp8266::preferences_prevent_write(true);
    return problem;
  }

 protected:
  static constexpr uint32_t PREFERENCES_KEY = 0xE2D10001;
  ESPPreferenceObject flash_;
  ESPPreferenceObject rtc_;
};

}  // namespace released
#define START start_released
using released::PreferencesPort;
#else
#include "preferences_port.h"
#define START start_this
using esphome::espnow2mqtt_device::PreferencesPort;
#endif

namespace chip {
namespace {

constexpr size_t kPart = 200;  // the bytes of a firmware in one packet, about

e2m::DeviceFlash to_flash(const Saved& saved) {
  e2m::DeviceFlash flash;
  flash.epoch = saved.epoch;
  flash.applied.epoch = saved.epoch;
  flash.applied.counter = saved.epoch * 3;
  flash.key.bytes.fill(saved.bridge);
  flash.bridge.fill(saved.bridge);
  flash.paired = saved.bridge != 0;
  flash.channel = saved.bridge != 0 ? 6 : 0;
  return flash;
}

// Only what to_flash() made can come back from the flash.
Saved to_saved(const e2m::DeviceFlash& flash) {
  const Saved saved{flash.key.bytes[0], flash.epoch};
  const e2m::DeviceFlash same = to_flash(saved);
  const bool is_same = flash.applied.epoch == same.applied.epoch &&
                       flash.applied.counter == same.applied.counter &&
                       flash.key.bytes == same.key.bytes && flash.bridge == same.bridge &&
                       flash.paired == same.paired && flash.channel == same.channel;
  if (!is_same) {
    std::fprintf(stderr, "the flash gave back what nobody saved\n");
    std::abort();
  }
  return saved;
}

class Running final : public Firmware {
 public:
  explicit Running(Framework framework) {
    if (framework == Framework::Arduino) {
      port_ = &e2m::esp8266_port();
      return;
    }
    // As ESPHome starts: its preferences, then our component in front of all others
    esphome::esp8266::setup_preferences();
    static PreferencesPort port;
    port_ = &port;
    other_ = esphome::global_preferences->make_preference<uint32_t>(0x5ca1ab1e, true);
  }

  std::optional<Saved> load() override {
    const std::optional<e2m::DeviceFlash> flash = port_->load();
    if (!flash) return std::nullopt;
    return to_saved(*flash);
  }
  bool save(const Saved& saved) override { return port_->save(to_flash(saved)); }

  bool update(const std::vector<uint8_t>& image) override {
    for (size_t at = 0; at < image.size(); at += kPart) {
      e2m::FirmwarePart part;
      part.offset = static_cast<uint32_t>(at);
      part.size = static_cast<uint32_t>(image.size());
      const size_t size = std::min(kPart, image.size() - at);
      part.data.assign(image.begin() + at, image.begin() + at + size);
      part.last = at + size == image.size();
      if (port_->store_firmware(part)) return false;
    }
    return true;
  }

  bool save_other(uint32_t value) override {
    return other_.save(&value) && esphome::global_preferences->sync();
  }

 private:
  e2m::DevicePort* port_;
  esphome::ESPPreferenceObject other_;
};

}  // namespace

std::unique_ptr<Firmware> START(Framework framework) { return std::make_unique<Running>(framework); }

}  // namespace chip
