#include "../../firmware/sensor_parts.h"

#include "check.h"

namespace {

constexpr int AHT20 = 3, BMP280 = 7, DHT22 = 9, DHT11 = 10;

struct Reading {
  float temperature, humidity;
};

/// What ESPHome makes of the four bytes if it takes the part for a DHT11
Reading as_dht11(uint16_t humidity, uint16_t temperature) {
  const uint8_t bytes[] = {uint8_t(humidity >> 8), uint8_t(humidity), uint8_t(temperature >> 8), uint8_t(temperature)};
  float degrees = (bytes[2] * 10 + (bytes[3] & 0x7F)) / 10.0f;
  if (bytes[3] & 0x80) degrees = -degrees;
  return {degrees, (bytes[0] * 10 + bytes[1]) / 10.0f};
}

}  // namespace

TEST(temperature_and_humidity_come_from_the_same_part) {
  Source parts;
  CHECK(parts.takes_temperature(AHT20));
  CHECK(parts.takes_humidity(AHT20));
  CHECK(!parts.takes_temperature(BMP280));
  CHECK(!parts.takes_temperature(DHT22));
  CHECK(!parts.takes_humidity(DHT22));
  CHECK(parts.takes_temperature(AHT20));
}

TEST(a_bmp280_does_not_hide_the_humidity_of_another_part) {
  Source parts;
  CHECK(parts.takes_temperature(BMP280));
  CHECK(!parts.takes_temperature(DHT22));
  CHECK(parts.takes_humidity(DHT22));
  CHECK(parts.takes_temperature(DHT22));
  CHECK(!parts.takes_temperature(BMP280));

  Source with_dht11;
  CHECK(with_dht11.takes_temperature(BMP280));
  CHECK(!with_dht11.takes_temperature(DHT11));
  CHECK(with_dht11.takes_humidity(DHT11));
  CHECK(with_dht11.takes_temperature(BMP280));
}

TEST(a_dht11_that_answers_only_its_own_start_signal_is_found) {
  Dht dht;
  CHECK(!dht.takes_as_dht22(NAN, NAN));
  CHECK(!dht.is_dht11());
  CHECK(dht.takes_as_dht11(22.4f, 45, false));
  CHECK(dht.is_dht11());
}

TEST(a_dht11_that_answers_both_start_signals_is_found) {
  Dht dht;
  CHECK(!dht.takes_as_dht22(563.2f, NAN));  // 22 degrees and 45%, read as a DHT22
  CHECK(dht.is_dht11());
  CHECK(dht.takes_as_dht11(9, 21, false));
}

TEST(a_cold_and_dry_dht11_is_only_known_from_before) {
  Dht dht;
  CHECK(!dht.takes_as_dht11(9, 21, false));
  CHECK(dht.takes_as_dht11(9, 21, true));
  CHECK(!dht.takes_as_dht11(NAN, NAN, true));
}

TEST(no_reading_of_a_dht22_is_taken_for_a_dht11) {
  for (int humidity = 0; humidity <= 1000; ++humidity) {
    for (int temperature = -400; temperature <= 800; ++temperature) {
      // Below zero, some have a sign bit and others count down from 0xFFFF
      const uint16_t with_sign = temperature < 0 ? 0x8000 | -temperature : temperature;
      for (const uint16_t sent : {with_sign, static_cast<uint16_t>(temperature)}) {
        const Reading wrong = as_dht11(static_cast<uint16_t>(humidity), sent);
        Dht dht;
        if (dht.takes_as_dht11(wrong.temperature, wrong.humidity, false)) {
          CHECK_EQ(humidity, -1);
          CHECK_EQ(temperature, -1000);
          return;
        }
      }
    }
  }
  Dht dht;
  CHECK(dht.takes_as_dht22(21.5f, 48));
  CHECK(!dht.takes_as_dht22(NAN, NAN));  // once in a while
  CHECK(!dht.takes_as_dht22(21.5f, NAN));
  CHECK(dht.is_dht22());
}
