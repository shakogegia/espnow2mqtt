#pragma once

#include "esphome/components/time/real_time_clock.h"

namespace esphome::espnow2mqtt_device {

/// A clock that the bridge sets, about once a minute. In between, and without the bridge, it goes on by itself
class BridgeTime final : public time::RealTimeClock {
 public:
  void update() override {}  // the device asks with everything else that it wants to know
  void set_epoch_time(uint32_t epoch) { this->synchronize_epoch_(epoch); }
};

}  // namespace esphome::espnow2mqtt_device
