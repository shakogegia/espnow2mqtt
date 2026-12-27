#pragma once

#include <string_view>

namespace e2m {

// Whether Home Assistant takes a sensor with this unit and this device class. It refuses the whole
// sensor if they don't fit, such as a temperature in "C" in place of "°C".
bool unit_fits(std::string_view device_class, std::string_view unit);

}  // namespace e2m
