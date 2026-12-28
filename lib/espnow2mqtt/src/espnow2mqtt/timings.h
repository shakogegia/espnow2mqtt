#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "espnow2mqtt/bytes.h"

namespace e2m {

// What the signals of infrared.h and radio.h have in common on the wire.
constexpr int32_t kMaxSignalTime = 1000 * 1000;  // of one timing, in microseconds

// 7 bits a byte, the lowest first. All but the last have the highest bit set.
void write_number(Writer& w, uint32_t number);
// nullopt if it is larger than max.
std::optional<uint32_t> read_number(Reader& r, uint32_t max);

// A positive time is on and a negative one off. A signal starts with a positive one, so what
// comes before that is left out, and several in a row that are the same become one.
Result<void> write_timings(Writer& w, const std::vector<int32_t>& timings);
// All that is left of the content.
Result<std::vector<int32_t>> read_timings(Reader& r);

}  // namespace e2m
