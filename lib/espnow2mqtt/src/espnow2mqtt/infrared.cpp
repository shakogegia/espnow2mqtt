#include "espnow2mqtt/infrared.h"

#include <cstdlib>
#include <utility>

namespace e2m {
namespace {

// 7 bits a byte, the lowest first. All but the last have the highest bit set.
void write_number(Writer& w, uint32_t number) {
  for (; number > 0x7F; number >>= 7) w.u8(static_cast<uint8_t>(number | 0x80));
  w.u8(static_cast<uint8_t>(number));
}

// More than max if it is too large.
uint32_t read_number(Reader& r, uint32_t max) {
  uint32_t number = 0;
  for (int shift = 0; shift < 28; shift += 7) {
    const uint8_t byte = r.u8();
    number |= static_cast<uint32_t>(byte & 0x7F) << shift;
    if (!(byte & 0x80)) return number;
  }
  return max + 1;
}

}  // namespace

Result<Bytes> encode(const Signal& signal) {
  if (signal.frequency > kMaxSignalFrequency) return Error::BadValue;
  Writer w(kMaxContent);
  write_number(w, signal.frequency);
  int32_t time = 0;  // several in a row can be on, or off
  for (const int32_t timing : signal.timings) {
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
  return std::move(w).finish();
}

Result<Signal> decode_signal(ByteView content) {
  Reader r(content);
  Signal signal;
  signal.frequency = read_number(r, kMaxSignalFrequency);
  if (signal.frequency > kMaxSignalFrequency) return Error::BadValue;
  while (!r.failed() && !r.at_end()) {
    const auto time = static_cast<int32_t>(read_number(r, kMaxSignalTime));
    if (time == 0 || time > kMaxSignalTime) return Error::BadValue;
    signal.timings.push_back(signal.timings.size() % 2 == 0 ? time : -time);
  }
  if (Result<void> status = r.finish(); !status) return status.error();
  if (signal.timings.empty()) return Error::BadValue;
  return signal;
}

std::optional<Signal> signal_of(const Value& value) {
  const Part* part = std::get_if<Part>(&value);
  if (!part || part->count != 1) return std::nullopt;
  Result<Signal> signal = decode_signal(part->data);
  return signal ? std::optional<Signal>(std::move(*signal)) : std::nullopt;
}

}  // namespace e2m
