#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "espnow2mqtt/bytes.h"
#include "espnow2mqtt/report.h"
#include "espnow2mqtt/timings.h"

namespace e2m {

// How the radio wave carries the signal.
enum class Modulation : uint8_t {
  OnOff = 0,  // it is there or not, as with most remotes on 433 MHz. Home Assistant calls it OOK
};

// What a radio remote sends when you press a button, such as one for a socket or a blind on 433 MHz.
struct RadioSignal {
  uint32_t frequency = 0;  // of the radio wave in Hz, or 0 if a receiver doesn't know it
  Modulation modulation = Modulation::OnOff;
  uint8_t times = 1;  // how often to send it, one right after the other
  // In microseconds. The radio sends for a positive time and is silent for a negative one.
  std::vector<int32_t> timings{};
};

// The content of its Parts. A signal starts with a positive time: what comes before that is left out.
Result<Bytes> encode(const RadioSignal& signal);
Result<RadioSignal> decode_radio_signal(ByteView content);

// The signal in the value of a command, if it is one.
std::optional<RadioSignal> radio_signal_of(const Value& value);

constexpr size_t kMinRadioTimings = 16;     // no remote has a shorter code
constexpr uint64_t kRadioSilenceMs = 250;   // between two presses of the same button
constexpr uint32_t kRadioBurstParts = 12;   // so that events still find room in the queue
constexpr uint64_t kRadioPartEveryMs = 500;

// Decides what a receiver passes on. It hears noise all the time, and what the neighbors have.
// A remote also sends its code many times for one press. All of it would fill the air of ESP-NOW,
// and a doorbell on the same device would have to wait.
class RadioFilter {
 public:
  // False for noise, for a repeat of the signal before, and for more than there is room for.
  bool passes(const RadioSignal& signal, size_t parts, uint64_t now_ms);

 private:
  std::vector<int32_t> last_;
  uint64_t last_heard_ = 0;
  uint32_t room_ = kRadioBurstParts;
  uint64_t room_since_ = 0;
};

}  // namespace e2m
