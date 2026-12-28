#include "espnow2mqtt/infrared.h"

#include <utility>

namespace e2m {

Result<Bytes> encode(const Signal& signal) {
  if (signal.frequency > kMaxSignalFrequency) return Error::BadValue;
  Writer w(kMaxContent);
  write_number(w, signal.frequency);
  if (Result<void> written = write_timings(w, signal.timings); !written) return written.error();
  return std::move(w).finish();
}

Result<Signal> decode_signal(ByteView content) {
  Reader r(content);
  const std::optional<uint32_t> frequency = read_number(r, kMaxSignalFrequency);
  if (!frequency) return Error::BadValue;
  Result<std::vector<int32_t>> timings = read_timings(r);
  if (!timings) return timings.error();
  return Signal{*frequency, std::move(*timings)};
}

std::optional<Signal> signal_of(const Value& value) {
  const Part* part = std::get_if<Part>(&value);
  if (!part || part->count != 1) return std::nullopt;
  Result<Signal> signal = decode_signal(part->data);
  return signal ? std::optional<Signal>(std::move(*signal)) : std::nullopt;
}

}  // namespace e2m
