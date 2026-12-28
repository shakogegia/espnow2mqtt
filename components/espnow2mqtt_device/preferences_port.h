#pragma once

#include "esphome/core/defines.h"

// ESPHome includes every header of a component for every chip.
#ifdef USE_ESP8266

#include <optional>

#include "esphome/components/esp8266/preferences.h"
#include "esphome/core/log.h"
#include "esphome/core/preferences.h"
#include "espnow2mqtt/esp8266_device.h"

namespace esphome::espnow2mqtt_device {

ESPHOME_LOG_TAG(PREFERENCES_TAG, "espnow2mqtt_device");

/// ESPHome uses the flash sector and the RTC memory that the library would take. So the library keeps
/// the pairing in the free flash only, and the RTC data is in ESPHome's preferences.
///
/// Older versions kept the pairing in the preferences too. ESPHome erases their sector for every
/// change, so a power loss at any start or command could lose it. A device that comes from such a
/// version has it there.
class PreferencesPort final : public e2m::Esp8266Port {
 public:
  // Before every other component's, because a preference is found by the order in which they are
  // made. So another change in the YAML doesn't lose the pairing.
  PreferencesPort()
      : e2m::Esp8266Port(false),
        old_flash_(global_preferences->make_preference<e2m::DeviceFlash>(PREFERENCES_KEY, true)),
        rtc_(global_preferences->make_preference<e2m::DeviceRtc>(PREFERENCES_KEY, false)) {}

  std::optional<e2m::DeviceFlash> load() override {
    e2m::DeviceFlash old;
    const bool has_old = this->old_flash_.load(&old);
    if (!this->has_flash())
      return has_old ? old : e2m::DeviceFlash{};
    std::optional<e2m::DeviceFlash> flash = e2m::Esp8266Port::load();
    if (!flash || !has_old)
      return flash;
    if (e2m::old_flash_counts(old, this->found_saved() ? &*flash : nullptr)) {
      if (!e2m::Esp8266Port::save(old))
        return std::nullopt;
      flash = old;
    }
    // An older firmware would go on with what stays there: with an epoch that this one has used
    // since, or with a pairing that is gone
    const e2m::DeviceFlash none{};
    if (old.paired && !(this->old_flash_.save(&none) && global_preferences->sync()))
      ESP_LOGW(PREFERENCES_TAG, "Can't remove the pairing from the preferences");
    return flash;
  }
  bool save(const e2m::DeviceFlash &flash) override {
    if (this->has_flash())
      return e2m::Esp8266Port::save(flash);
    return this->old_flash_.save(&flash) && global_preferences->sync();
  }

  e2m::DeviceRtc take_rtc() override {
    e2m::DeviceRtc rtc;
    const e2m::DeviceRtc none{};
    if (!this->rtc_.load(&rtc) || !this->rtc_.save(&none))
      return none;
    return rtc;
  }
  void keep_rtc(const e2m::DeviceRtc &rtc) override { this->rtc_.save(&rtc); }

  std::optional<e2m::UpdateProblem> store_firmware(const e2m::FirmwarePart &part) override {
    const auto problem = e2m::Esp8266Port::store_firmware(part);
    // Until the restart, the order to install it is in RTC memory that ESPHome uses too
    if (!problem && part.last)
      esp8266::preferences_prevent_write(true);
    return problem;
  }

 protected:
  static constexpr uint32_t PREFERENCES_KEY = 0xE2D10001;
  ESPPreferenceObject old_flash_;
  ESPPreferenceObject rtc_;
};

}  // namespace esphome::espnow2mqtt_device

#endif  // USE_ESP8266
