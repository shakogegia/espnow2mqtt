#include "espnow2mqtt/radio.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace e2m {
namespace {

// Remotes and receivers are not exact.
bool alike(const std::vector<int32_t>& a, const std::vector<int32_t>& b) {
  if (a.size() != b.size()) return false;
  // The last one can be the pause behind the signal, and its end depends on the receiver
  for (size_t i = 0; i + 1 < a.size(); ++i) {
    if ((a[i] > 0) != (b[i] > 0)) return false;
    if (std::abs(a[i] - b[i]) > std::max<int32_t>(150, std::abs(a[i]) / 4)) return false;
  }
  return true;
}

}  // namespace

Result<Bytes> encode(const RadioSignal& signal) {
  if (signal.modulation != Modulation::OnOff || signal.times == 0) return Error::BadValue;
  Writer w(kMaxContent);
  w.u8(static_cast<uint8_t>(signal.modulation));
  w.u8(signal.times);
  write_number(w, signal.frequency);
  if (Result<void> written = write_timings(w, signal.timings); !written) return written.error();
  return std::move(w).finish();
}

Result<RadioSignal> decode_radio_signal(ByteView content) {
  Reader r(content);
  RadioSignal signal;
  signal.modulation = static_cast<Modulation>(r.u8());
  signal.times = r.u8();
  const std::optional<uint32_t> frequency = read_number(r, UINT32_MAX);
  if (r.failed()) return Error::Truncated;
  if (signal.modulation != Modulation::OnOff || signal.times == 0 || !frequency) {
    return Error::BadValue;
  }
  signal.frequency = *frequency;
  Result<std::vector<int32_t>> timings = read_timings(r);
  if (!timings) return timings.error();
  signal.timings = std::move(*timings);
  return signal;
}

std::optional<RadioSignal> radio_signal_of(const Value& value) {
  const Part* part = std::get_if<Part>(&value);
  if (!part || part->count != 1) return std::nullopt;
  Result<RadioSignal> signal = decode_radio_signal(part->data);
  return signal ? std::optional<RadioSignal>(std::move(*signal)) : std::nullopt;
}

bool RadioFilter::passes(const RadioSignal& signal, size_t parts, uint64_t now_ms) {
  if (signal.timings.size() < kMinRadioTimings) return false;
  const uint64_t gained = (now_ms - room_since_) / kRadioPartEveryMs;
  if (room_ + gained >= kRadioBurstParts) {
    room_ = kRadioBurstParts;
    room_since_ = now_ms;
  } else {
    room_ += static_cast<uint32_t>(gained);
    room_since_ += gained * kRadioPartEveryMs;
  }
  if (!last_.empty() && now_ms - last_heard_ < kRadioSilenceMs && alike(last_, signal.timings)) {
    last_heard_ = now_ms;
    return false;
  }
  if (parts > room_) return false;
  room_ -= static_cast<uint32_t>(parts);
  last_ = signal.timings;
  last_heard_ = now_ms;
  return true;
}

}  // namespace e2m
