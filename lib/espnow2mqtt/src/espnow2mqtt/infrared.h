#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "espnow2mqtt/bytes.h"
#include "espnow2mqtt/report.h"

namespace e2m {

// What an infrared remote sends when you press a button.
struct Signal {
  uint32_t frequency = 0;  // of the light while it is on, in Hz, or 0 if nobody knows
  // In microseconds. The light is on for a positive time and off for a negative one.
  std::vector<int32_t> timings{};
};

constexpr uint32_t kMaxSignalFrequency = 1000 * 1000;
constexpr int32_t kMaxSignalTime = 1000 * 1000;  // of one timing

// The content of its Parts. A signal starts with light: what comes before that is left out.
Result<Bytes> encode(const Signal& signal);
Result<Signal> decode_signal(ByteView content);

// The signal in the value of a command, if it is one.
std::optional<Signal> signal_of(const Value& value);

}  // namespace e2m
