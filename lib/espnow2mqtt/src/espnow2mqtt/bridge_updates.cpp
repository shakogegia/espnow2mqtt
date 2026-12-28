// The bridge's part in firmware updates. It moves the firmware from the broker
// to the device in small pieces and checks nothing: only the device knows whom
// it trusts.

#include <algorithm>
#include <set>
#include <utility>

#include "espnow2mqtt/bridge.h"

namespace e2m {
namespace {

// A device on a battery must not try all day.
constexpr uint8_t kMaxTries = 3;
// A device needs about 50 ms for one, and the broker can take longer for the next.
constexpr uint32_t kBlocksAhead = 6;

// Two frames that the device's radio doesn't confirm lower the rate, unless this many got
// through between them. After some at the lower rate, the bridge tries the higher one again.
constexpr uint32_t kUnconfirmedTrouble = 8;
constexpr uint32_t kFramesToGoUp = 32;

// A relay passes a Fetch on within this time, and a device waits longer before it asks again
constexpr uint32_t kCopyMs = 40;
constexpr uint32_t kDirectLapsesMs = 2 * 60 * 1000;  // most devices send every 50 seconds
// An update takes another path after more trouble than this. A lost answer adds 3, and one that
// arrives takes 1 back.
constexpr uint32_t kMaxTrouble = 8;
constexpr uint32_t kLostAnswerTrouble = 3;
constexpr uint32_t kMaxSuccesses = 64;
constexpr uint32_t kSuccessesToRetry = 16;  // for each failure of a faster relay
constexpr uint32_t kFastRelayChances = 3;
// The bridge sends nothing on a path that it has not heard the device on for so long
constexpr uint32_t kPathLapsesMs = 3000;
constexpr size_t kMaxPaths = 8;  // anyone can send copies from any address

std::string version_text(const std::string& version, uint32_t build) {
  // Two builds of one version must differ, or Home Assistant shows no update.
  const std::string number = "build " + std::to_string(build);
  return version.empty() ? number : version + " (" + number + ")";
}

// The chip isn't in the protocol, but ESPHome and the examples name it as the model.
bool has_no_way_back(const Description& description) {
  return description.model.find("ESP8266") != std::string::npos;
}

}  // namespace

// The user

Result<void> Bridge::install(const Mac& mac, Device& device, uint64_t now, Effects& out) {
  const Description description = device.stored->decode();
  auto product = products_.find(description.product);
  if (product == products_.end() || !product->second) return Error::BadValue;
  if (product->second->build <= description.build) return Error::BadValue;
  if (device.update.target == product->second->build) return {};
  device.update = {};
  device.update.target = product->second->build;
  publish_update(mac, device, out);
  device.nudge.reset();
  send_nudge(device, now, out);
  return {};
}

void Bridge::publish_update(const Mac& mac, const Device& device, Effects& out) {
  if (!device.stored || device.to_announce) return;  // announce() makes up for it
  const Description description = device.stored->decode();
  if (description.product.empty()) return;
  UpdateStatus status;
  status.product = description.product;
  status.installed = version_text(without_library_version(description.sw_version), description.build);
  status.latest = status.installed;
  auto product = products_.find(description.product);
  if (product != products_.end() && product->second && product->second->build > description.build) {
    status.latest = version_text(product->second->version, product->second->build);
  }
  status.in_progress = device.update.target != 0 || device.update.restarted.has_value();
  status.percent = device.update.percent;
  status.note = device.update.note;
  status.risky = has_no_way_back(description) && status.latest != status.installed;
  Message message = update_message(mac, status);
  out.publish.push_back(Publish{std::move(message.topic), std::move(message.payload), true, true});
}

void Bridge::end_update(const Mac& mac, Device& device, std::string note, Effects& out) {
  if (download_ && download_->device == mac) end_download(out);
  device.update = {};
  device.update.note = std::move(note);
  if (!device.update.note.empty()) {
    out.news.push_back("Update of " + mac_text(mac) + ": " + device.update.note);
  }
  publish_update(mac, device, out);
}

// The first packet after the restart shows which firmware the device runs. A
// new one has another description, and describe() takes that.
void Bridge::judge_update(const Mac& mac, Device& device, const Header& header, Effects& out) {
  if (!device.update.restarted || header.seq.epoch == *device.update.restarted) return;
  device.update.restarted.reset();
  if (header.desc_hash != device.stored->hash) return;
  end_update(mac, device, "The new firmware did not work, so the device went back to the old one",
             out);
}

// The device

bool Bridge::may_fetch(const Mac& mac, const Device& device) const {
  return device.update.target != 0 && (!download_ || download_->device == mac);
}

Result<void> Bridge::use_fetch(Device& device, const Packet& packet, uint64_t now, Effects& out) {
  Result<Fetch> fetch = decode_fetch(packet.payload);
  if (!fetch) return fetch.error();
  const Mac& mac = packet.header.origin;
  if (!may_fetch(mac, device)) return {};

  switch (fetch->step) {
    case FetchStep::Manifest: {
      if (device.update.tries++ >= kMaxTries) {
        end_update(mac, device,
                   "The device lost the connection " + std::to_string(kMaxTries) +
                       " times in a row. Bring it closer to the bridge or to a relay and try again",
                   out);
        return {};
      }
      auto product = products_.find(device.stored ? device.stored->decode().product : "");
      if (product == products_.end() || !product->second) return {};
      end_download(out);
      const Manifest& manifest = *product->second;
      download_ = Download{mac, manifest.product, manifest.build, manifest.size, now};
      want_blocks(0, out);
      break;
    }
    case FetchStep::Data: {
      if (!download_ || fetch->build != download_->build || fetch->value >= download_->size) {
        return {};
      }
      download_->used_at = now;
      if (fetch->value > device.update.reached) {
        device.update.reached = fetch->value;
        device.update.tries = 1;
      }
      want_blocks(fetch->value / kFirmwareBlock, out);
      const auto percent = static_cast<unsigned>(uint64_t{fetch->value} * 100 / download_->size);
      if (device.update.percent != percent) {
        device.update.percent = percent;
        publish_update(mac, device, out);
      }
      break;
    }
    case FetchStep::Done:
      if (fetch->value != 0) {
        Delivery delivery = download_ ? download_->delivery : Delivery{};
        if (download_) delivery.size = download_->size;
        Message message = download_message(mac, unpack_report(fetch->value), delivery);
        out.publish.push_back({std::move(message.topic), std::move(message.payload), false, false});
      }
      end_download(out);
      device.update = {};
      device.update.percent = 100;
      device.update.restarted = packet.header.seq.epoch;
      publish_update(mac, device, out);
      break;
    case FetchStep::Failed:
      end_update(mac, device,
                 std::string("The device refused it: ") +
                     update_problem_text(static_cast<UpdateProblem>(fetch->value)),
                 out);
      break;
  }
  return {};
}

Bridge::Data Bridge::blocks_for(const Packet& packet, const Mac& to) {
  const Result<Fetch> fetch = decode_fetch(packet.payload);
  if (!fetch || !download_ || download_->device != packet.header.origin) return {};
  if (fetch->step == FetchStep::Manifest) {
    auto product = products_.find(download_->product);
    if (product == products_.end() || !product->second) return {};
    Result<Bytes> manifest = encode(*product->second);
    if (!manifest) return {};
    const uint8_t ways = ways_ == 0 ? 0 : ways_ | kThroughRelay;
    return {{Block{{}, offer(kMaxChunksPerFetch, ways), std::move(*manifest)}}};
  }
  if (fetch->step != FetchStep::Data || fetch->build != download_->build) return {};
  const uint32_t start = fetch->value;
  auto found = download_->blocks.find(start / kFirmwareBlock);
  if (found == download_->blocks.end() || found->second.empty()) return {{Block{{}, start, {}}}};
  const ByteView rest = ByteView(found->second).skip(start % kFirmwareBlock);
  const Mac& mac = packet.header.origin;
  uint8_t ways = ways_ & fetch->ways;
  const bool wants_long = ways & kLongChunks;
  uint32_t chunk = wants_long ? kLongFirmwareChunk : kFirmwareChunk;
  const bool relayed = to != mac;
  if (download_->to != to) start_rate(to);
  // Long Range mode has only one rate, which is low
  const bool far = uses_long_range(to);
  // The way to a relay can always be fast, because its radio confirms each packet
  const bool fast = !far && (relayed ? ways_ : ways) & kFastRate;
  const Rate rate = fast ? download_->rate : Rate::Mbit1;
  const uint8_t most = wants_long ? kMaxLongChunksPerFetch : kMaxChunksPerFetch;
  uint32_t count = std::min(fetch->chunks, most);
  // In the air for so long, most of them get lost if some do
  const bool too_slow = far || (count > 1 && (ways_ & kFastRate) && rate == Rate::Mbit1);
  if (wants_long && (too_slow || !takes_long_frames(devices_.at(mac), mac, to))) {
    // The device takes the same data in short ones too. But up to version 0.29.0 not if it asked
    // for a single one. Then it asks again after an empty block, and not for a long one, as that
    // came from a relay.
    if (count < 2) return {{Block{{}, start, {}}}};
    ways &= ~kLongChunks;
    count *= kLongFirmwareChunk / kFirmwareChunk;
    chunk = kFirmwareChunk;
  }
  Data out{};
  out.rate = rate;
  if (ways & kFastRate) out.relay_rate = Rate::Mbit11;
  for (uint32_t i = 0; i < count; ++i) {
    const ByteView data = rest.skip(i * chunk).first(chunk);
    if (data.size() == 0) break;
    out.blocks.push_back({{}, start + i * chunk, Bytes(data.begin(), data.end())});
  }
  ++download_->delivery.answers[ways];
  download_->delivery.relayed += relayed;
  if (start < download_->sent_to) ++download_->delivery.again;
  if (!out.blocks.empty()) {
    const Block& last = out.blocks.back();
    download_->sent_to = std::max<uint32_t>(download_->sent_to, last.offset + last.data.size());
  }
  return out;
}

void Bridge::start_rate(const Mac& to) {
  Download& download = *download_;
  download.to = to;
  download.rate = Rate::Mbit11;
  download.trouble = 0;
  download.confirmed = 0;
  download.to_go_up = kFramesToGoUp;
  download.went_up = false;
}

Rate Bridge::sent(const Frame& frame, uint32_t took_us, bool confirmed) {
  const Mac& to = frame.to;
  const Rate rate = frame.rate;
  if (!download_ || download_->to != to) return rate;
  Download& download = *download_;
  download.delivery.radio_us += took_us;
  ++(confirmed ? download.delivery.packets[static_cast<size_t>(rate)]
               : download.delivery.unconfirmed);
  if (frame.long_range) return rate;
  // It was on its way before the rate changed
  if (rate != download.rate) return std::min(rate, download.rate);
  if (confirmed) {
    if (download.trouble > 0) --download.trouble;
    if (rate == Rate::Mbit11 || ++download.confirmed < download.to_go_up) return rate;
    download.rate = static_cast<Rate>(static_cast<uint8_t>(rate) + 1);
    download.went_up = true;
  } else {
    download.confirmed = 0;
    download.trouble += kUnconfirmedTrouble;
    if (rate == Rate::Mbit1 || download.trouble <= kUnconfirmedTrouble) return rate;
    download.rate = static_cast<Rate>(static_cast<uint8_t>(rate) - 1);
    if (download.went_up) download.to_go_up *= 2;
    download.went_up = false;
    const auto device = devices_.find(download.device);
    if (download.rate == Rate::Mbit1 && device != devices_.end() &&
        device->second.update.path == to) {
      path_to(device->second, to).is_slow = true;
      leave_slow_path(device->second, download.used_at);
    }
  }
  download.trouble = 0;
  download.confirmed = 0;
  return download.rate;
}

// During an update, all answers to the device take one path, and only trouble changes it. Else
// each packet that came directly by luck would end the good way through a relay, and each
// relay that passes a packet on would get an answer of several frames. The direct way comes
// first, because only it is fast.
Mac Bridge::path_of(Device& device, const Packet& packet, const RadioInfo& radio, uint64_t now) {
  Update& update = device.update;
  if (update.target == 0) return radio.source;
  const Mac& mac = packet.header.origin;
  if (!update.path) {
    const bool direct = device.heard_at && now - *device.heard_at < kDirectLapsesMs;
    update.path = direct ? mac : radio.source;
  }
  note_path(device, packet.header, radio, now);
  leave_slow_path(device, now);
  update.answered_at = now;
  update.repeated = false;
  if (packet.header.type != PacketType::Fetch) return *update.path;
  const Result<Fetch> fetch = decode_fetch(packet.payload);
  if (!fetch || fetch->step != FetchStep::Data || !download_) return *update.path;
  if (fetch->value > update.asked_for) {
    if (update.trouble > 0) --update.trouble;
    Path& path = path_to(device, *update.path);
    path.successes = std::min(path.successes + 1, kMaxSuccesses);
  } else if (fetch->value < download_->sent_to) {
    on_trouble(device, fetch->ways != 0 ? 1 : kLostAnswerTrouble, now);  // it can still slow down
  }
  update.asked_for = fetch->value;
  return *update.path;
}

// For a copy of the last packet, or nullopt if it needs no answer. Relays send some at once.
// The device sends one later if the answer got lost, and that gets an answer on each path that
// it comes on, because an update ends if a packet gets lost too often. The first one still gets
// it on the path of the update, and later ones also if they come that way.
std::optional<Mac> Bridge::path_of_copy(Device& device, const Header& header,
                                        const RadioInfo& radio, uint64_t now) {
  Update& update = device.update;
  if (update.target == 0 || !update.path) return radio.source;
  note_path(device, header, radio, now);
  leave_slow_path(device, now);
  if (now - update.answered_at < kCopyMs) {
    const bool is_extra = update.repeated && radio.source != update.answered_on;
    return is_extra ? std::optional(radio.source) : std::nullopt;
  }
  update.answered_at = now;
  const bool path_failed = std::exchange(update.repeated, true);
  on_trouble(device, kLostAnswerTrouble, now);
  update.answered_on = path_failed ? radio.source : *update.path;
  return update.answered_on;
}

Bridge::Path& Bridge::path_to(Device& device, const Mac& radio) {
  std::vector<Path>& paths = device.update.paths;
  for (Path& path : paths) {
    if (path.radio == radio) return path;
  }
  if (paths.size() < kMaxPaths) return paths.emplace_back(Path{radio});
  // The path that the update uses always stays
  Path* worst = nullptr;
  for (Path& path : paths) {
    if (path.radio != *device.update.path && (!worst || is_better(*worst, path))) worst = &path;
  }
  return *worst = Path{radio};
}

void Bridge::note_path(Device& device, const Header& header, const RadioInfo& radio,
                       uint64_t now) {
  const bool direct = radio.source == header.origin;
  const auto relay = devices_.find(radio.source);
  // Of two relays, only the second one could say what it passes on
  const bool one_relay = header.ttl + 1 == kTtl;
  Path& path = path_to(device, radio.source);
  path.rssi = radio.rssi;
  path.heard_at = now;
  path.takes_long_frames =
      direct || (one_relay && relay != devices_.end() && relay->second.passes_long_frames);
  // Such a relay is faster in every way than one that can't, so it gets a chance, and another
  // one later if that was only a bad moment
  Update& update = device.update;
  if (direct || !path.takes_long_frames) return;
  if (takes_long_frames(device, header.origin, *update.path)) return;
  if (const uint32_t failures = path.failures; failures > 0) {
    Path& slow = path_to(device, *update.path);
    if (failures >= kFastRelayChances || slow.successes < kSuccessesToRetry * failures) return;
    slow.successes = 0;
  }
  update.path = radio.source;
  update.trouble = 0;
}

// Gives each other path that can be fast one try, because this one needs the lowest rate.
void Bridge::leave_slow_path(Device& device, uint64_t now) {
  Update& update = device.update;
  Path& slow = path_to(device, *update.path);
  if (!slow.is_slow) return;
  const Path* best = nullptr;
  for (const Path& path : update.paths) {
    if (!path.takes_long_frames || path.is_slow || path.failures > 0) continue;
    if (now - path.heard_at >= kPathLapsesMs) continue;
    if (!best || is_better(path, *best)) best = &path;
  }
  if (!best) return;
  ++slow.failures;
  update.path = best->radio;
  update.trouble = 0;
}

bool Bridge::takes_long_frames(const Device& device, const Mac& mac, const Mac& to) {
  const std::vector<Path>& paths = device.update.paths;
  return to == mac || std::any_of(paths.begin(), paths.end(), [&](const Path& path) {
           return path.radio == to && path.takes_long_frames;
         });
}

// With the least trouble for its successes
bool Bridge::is_better(const Path& a, const Path& b) {
  const uint32_t left = (a.failures + 1) * (b.successes + 1);
  const uint32_t right = (b.failures + 1) * (a.successes + 1);
  if (left != right) return left < right;
  if (a.takes_long_frames != b.takes_long_frames) return a.takes_long_frames;
  return a.rssi > b.rssi;
}

// Takes the best path that still works, which can be the same one again. It soon forgets the
// successes of one that fails.
void Bridge::on_trouble(Device& device, uint32_t trouble, uint64_t now) {
  Update& update = device.update;
  if ((update.trouble += trouble) <= kMaxTrouble) return;
  update.trouble = 0;
  Path& failed = path_to(device, *update.path);
  ++failed.failures;
  failed.successes /= 4;
  const Path* best = nullptr;
  for (const Path& path : update.paths) {
    if (now - path.heard_at >= kPathLapsesMs) continue;
    if (!best || is_better(path, *best)) best = &path;
  }
  if (best) update.path = best->radio;
}

// The broker

// The device reads from start to end, so the next blocks are on their way before they
// are needed.
void Bridge::want_blocks(uint32_t first, Effects& out) {
  std::map<uint32_t, Bytes>& blocks = download_->blocks;
  auto topic = [&](uint32_t index) {
    return block_topic(download_->product, download_->build, index);
  };
  for (auto it = blocks.begin(); it != blocks.end();) {
    if (it->first >= first && it->first < first + kBlocksAhead) {
      ++it;
      continue;
    }
    if (it->second.empty()) out.unsubscribe.push_back(topic(it->first));
    it = blocks.erase(it);
  }
  for (uint32_t index = first; index < first + kBlocksAhead; ++index) {
    if (index > (download_->size - 1) / kFirmwareBlock || blocks.count(index)) continue;
    blocks[index] = {};
    out.subscribe.push_back(topic(index));
  }
}

void Bridge::end_download(Effects& out) {
  if (!download_) return;
  for (const auto& [index, data] : download_->blocks) {
    if (!data.empty()) continue;
    out.unsubscribe.push_back(block_topic(download_->product, download_->build, index));
  }
  download_.reset();
}

void Bridge::on_firmware(const FirmwareTopic& topic, std::string_view payload, Effects& out) {
  const ByteView bytes(reinterpret_cast<const uint8_t*>(payload.data()), payload.size());
  const std::string product(topic.product);
  if (!topic.build) {
    auto found = products_.find(product);
    if (found == products_.end()) return;
    found->second.reset();
    if (Result<Manifest> manifest = decode_manifest(bytes); manifest && manifest->product == product) {
      found->second = std::move(*manifest);
    } else if (!payload.empty()) {
      out.news.push_back("Can't read the firmware for " + product + " on the MQTT server");
    }
    on_new_manifest(product, out);
    return;
  }

  if (!download_ || download_->product != product || download_->build != *topic.build) return;
  auto block = download_->blocks.find(topic.index);
  if (block == download_->blocks.end() || !block->second.empty()) return;
  const uint32_t size = std::min(kFirmwareBlock, download_->size - topic.index * kFirmwareBlock);
  if (bytes.size() != size) return;  // the device gives up after a while
  block->second.assign(bytes.begin(), bytes.end());
  out.unsubscribe.push_back(block_topic(product, *topic.build, topic.index));
}

void Bridge::on_new_manifest(const std::string& product, Effects& out) {
  const std::optional<Manifest>& manifest = products_[product];
  if (download_ && download_->product == product &&
      (!manifest || manifest->build != download_->build || manifest->size != download_->size)) {
    end_download(out);
  }
  for (auto& [mac, device] : devices_) {
    if (!device.stored || device.elsewhere) continue;
    const Description description = device.stored->decode();
    if (description.product != product) continue;
    if (device.update.target != 0) {
      // The user wants the newest one.
      device.update.target =
          manifest && manifest->build > description.build ? manifest->build : 0;
    }
    publish_update(mac, device, out);
  }
}

// Subscribes to the firmware of each product that a device has.
void Bridge::follow_products(Effects& out) {
  std::set<std::string> used;
  for (const auto& [mac, device] : devices_) {
    if (device.stored && !device.elsewhere) used.insert(device.stored->decode().product);
  }
  used.erase("");
  for (const std::string& product : used) {
    if (products_.emplace(product, std::nullopt).second) {
      out.subscribe.push_back(manifest_topic(product));
    }
  }
  for (auto it = products_.begin(); it != products_.end();) {
    if (used.count(it->first)) {
      ++it;
      continue;
    }
    out.unsubscribe.push_back(manifest_topic(it->first));
    it = products_.erase(it);
  }
}

std::vector<std::string> Bridge::firmware_topics() const {
  std::vector<std::string> topics;
  for (const auto& [product, manifest] : products_) topics.push_back(manifest_topic(product));
  if (download_) {
    for (const auto& [index, data] : download_->blocks) {
      if (data.empty()) {
        topics.push_back(block_topic(download_->product, download_->build, index));
      }
    }
  }
  return topics;
}

}  // namespace e2m
