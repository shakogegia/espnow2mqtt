#include "espnow2mqtt/timings.h"

#include <cstdlib>

namespace e2m {

void write_number(Writer& w, uint32_t number) {
  for (; number > 0x7F; number >>= 7) w.u8(static_cast<uint8_t>(number | 0x80));
  w.u8(static_cast<uint8_t>(number));
}

std::optional<uint32_t> read_number(Reader& r, uint32_t max) {
  uint64_t number = 0;
  for (int shift = 0; shift < 35; shift += 7) {
    const uint8_t byte = r.u8();
    number |= static_cast<uint64_t>(byte & 0x7F) << shift;
    if (byte & 0x80) continue;
    return number <= max ? std::optional<uint32_t>(static_cast<uint32_t>(number)) : std::nullopt;
  }
  return std::nullopt;
}

Result<void> write_timings(Writer& w, const std::vector<int32_t>& timings) {
  int32_t time = 0;  // several in a row can be on, or off
  for (const int32_t timing : timings) {
    if (timing > kMaxSignalTime || timing < -kMaxSignalTime) return Error::BadValue;
    if (time == 0 && timing <= 0) continue;
    if (time != 0 && (time > 0) != (timing > 0) && timing != 0) {
      write_number(w, static_cast<uint32_t>(std::abs(time)));
      time = 0;
    }
    time += timing;
    if (time > kMaxSignalTime || time < -kMaxSignalTime) return Error::BadValue;
  }
  if (time == 0) return Error::BadValue;
  write_number(w, static_cast<uint32_t>(std::abs(time)));
  return {};
}

Result<std::vector<int32_t>> read_timings(Reader& r) {
  std::vector<int32_t> timings;
  while (!r.failed() && !r.at_end()) {
    const std::optional<uint32_t> number = read_number(r, kMaxSignalTime);
    if (!number || *number == 0) return Error::BadValue;
    const auto time = static_cast<int32_t>(*number);
    timings.push_back(timings.size() % 2 == 0 ? time : -time);
  }
  if (Result<void> status = r.finish(); !status) return status.error();
  if (timings.empty()) return Error::BadValue;
  return timings;
}

}  // namespace e2m
