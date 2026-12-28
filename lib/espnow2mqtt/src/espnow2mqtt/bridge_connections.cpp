// The way that somebody chose for a device: directly, or through one relay. A device takes the
// way that its answers come on, so the bridge steers it with what it answers. It still uses
// each packet at once, whichever copy comes first.

#include <algorithm>

#include "espnow2mqtt/bridge.h"

namespace e2m {
namespace {

// The first try can go to the bridge's address, which no relay hears. The second one is then a
// broadcast.
constexpr uint8_t kTriesForChoice = 2;
constexpr uint32_t kFailed = 2;       // trouble, and each packet that came the chosen way takes 1 away
constexpr uint32_t kTooMuchTrouble = 4;
constexpr uint32_t kFirstPauseMs = 10 * 60 * 1000;
constexpr uint32_t kLongestPauseMs = 60 * 60 * 1000;
constexpr size_t kMaxChoices = 2 * kMaxDevices;

}  // namespace

void Bridge::on_connections(std::string_view text) {
  std::map<Mac, Choice> choices;
  for (const auto& [device, radio] : parse_connections(text)) {
    if (choices.size() == kMaxChoices) break;
    const auto old = choices_.find(device);
    choices[device] =
        old != choices_.end() && old->second.radio == radio ? old->second : Choice{radio};
  }
  choices_ = std::move(choices);
  heard_choices_ = true;
}

// An update finds its best way itself, because a slow one can make it take many minutes.
bool Bridge::should_answer(Device& device, const Header& header, const RadioInfo& radio,
                           uint64_t now) {
  if (device.update.target != 0) return true;
  // While somebody tries a way, there is no pause. They want to know if it works at each place.
  if (device.place && device.place->way.is_chosen) {
    const std::optional<Mac>& way = device.place->way.radio;
    return !way || radio.source == *way || header.tries >= kTriesForChoice;
  }
  const auto found = choices_.find(header.origin);
  if (found == choices_.end()) return true;
  Choice& choice = found->second;
  const bool is_direct = choice.radio == header.origin;
  if (now < choice.paused_until || (!is_direct && devices_.count(choice.radio) == 0)) return true;
  const bool counts = !(choice.judged == header.seq);
  if (radio.source == choice.radio && header.tries < kTriesForChoice) {
    if (counts) {
      choice.judged = header.seq;
      choice.judged_good = true;
      if (choice.trouble > 0 && --choice.trouble == 0) choice.pause_ms = 0;
    }
    return true;
  }
  if (header.tries < kTriesForChoice) return false;
  // It came the chosen way, but the answer didn't arrive, or it never came that way
  if (counts || choice.judged_good) {
    choice.judged = header.seq;
    choice.judged_good = false;
    choice.trouble += kFailed;
    if (choice.trouble >= kTooMuchTrouble) {
      choice.pause_ms = std::clamp(choice.pause_ms * 2, kFirstPauseMs, kLongestPauseMs);
      choice.paused_until = now + choice.pause_ms;
      choice.trouble = kFailed;  // after the pause, one more is enough
    }
  }
  return true;
}

// The direct copy is mostly the first one, but the device goes on with the relay. So that is
// what Home Assistant shows, and where a nudge goes.
void Bridge::note_chosen_way(Device& device, const Header& header, const RadioInfo& radio,
                             uint64_t now, Effects& out) {
  if (chosen_radio(header.origin, device, now) != radio.source || !device.contact ||
      device.contact->source == radio.source) {
    return;
  }
  device.contact->source = radio.source;
  device.contact->rssi = radio.rssi;
  if (!connected() || !device.stored) return;
  if (device.diagnostics_at == device.contact->at) publish_diagnostics(header, device, now, out);
  hear_in_place(header, device, now, out);
}

std::optional<Mac> Bridge::chosen_radio(const Mac& mac, const Device& device,
                                        uint64_t now) const {
  if (device.place && device.place->way.is_chosen) return device.place->way.radio;
  const auto found = choices_.find(mac);
  if (found == choices_.end() || now < found->second.paused_until) return std::nullopt;
  const Mac& radio = found->second.radio;
  return radio == mac || devices_.count(radio) > 0 ? std::optional(radio) : std::nullopt;
}

bool Bridge::choice_failed(const Mac& mac, uint64_t now) const {
  const auto found = choices_.find(mac);
  return found != choices_.end() && now < found->second.paused_until;
}

}  // namespace e2m
