#pragma once

#include <cmath>

// What sensor.yaml decides when several parts are connected, or parts that look the same.
// test/host/test_sensor_parts.cpp tests it.

/// Temperature and Humidity come from the same part, the first that answers. A BMP280 has no humidity. If another part
/// has one, both come from that. Only a DHT11 leaves the temperature to the BMP280, which is more exact.
class Source {
 public:
  bool takes_temperature(int from) {
    if (this->from_ == 0)
      this->from_ = from;
    return this->from_ == from;
  }
  bool takes_humidity(int from) {
    const bool is_bmp280 = this->from_ == BMP280_LOW || this->from_ == BMP280_HIGH;
    if (is_bmp280 && from != DHT11)
      this->from_ = from;
    return is_bmp280 || this->from_ == from;
  }

 private:
  // As in sensor.yaml
  static constexpr int BMP280_LOW = 7;
  static constexpr int BMP280_HIGH = 8;
  static constexpr int DHT11 = 10;
  int from_{0};
};

/// Finds out if a DHT22 or a DHT11 is connected. ESPHome reads each in its own way, and gets numbers from the wrong one,
/// too. A DHT11 often doesn't answer at all to the shorter start signal of a DHT22.
class Dht {
 public:
  bool is_dht22() const { return this->kind_ == DHT22; }
  bool is_dht11() const { return this->kind_ == DHT11; }

  /// Returns if this reading in the way of a DHT22 is right.
  bool takes_as_dht22(float temperature, float humidity) {
    if (!std::isfinite(temperature))
      return false;
    // From a DHT11, it is always above 100%, and ESPHome makes NaN of that
    if (this->kind_ == UNKNOWN)
      this->kind_ = std::isfinite(humidity) ? DHT22 : DHT11;
    return this->kind_ == DHT22 && std::isfinite(humidity);
  }
  /// The same in the way of a DHT11. `was_dht11` is what a DHT was before the last restart.
  bool takes_as_dht11(float temperature, float humidity, bool was_dht11) {
    if (!std::isfinite(temperature) || !std::isfinite(humidity))
      return false;
    if (this->kind_ == UNKNOWN && (was_dht11 || !can_be_dht22(temperature, humidity)))
      this->kind_ = DHT11;
    return this->kind_ == DHT11;
  }

 private:
  enum Kind { UNKNOWN, DHT22, DHT11 };

  /// A DHT22 sends its numbers in 16 bits. The upper ones are 0 to 3, and a DHT11 has its whole degrees and percent
  /// there. Below zero, a DHT22 also sets the highest bit or all of the upper ones.
  static bool can_be_dht22(float temperature, float humidity) {
    const float degrees = std::fabs(temperature);
    return humidity < 28 && (degrees < 16 || degrees > 100);
  }

  Kind kind_{UNKNOWN};
};

// For the lambdas in sensor.yaml
inline Source source;
inline Dht connected_dht;
