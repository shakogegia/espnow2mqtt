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
                       " times. Bring it closer to the bridge and try again",
                   out);
        return {};
      }
      auto product = products_.find(device.stored ? device.stored->decode().product : "");
      if (product == products_.end() || !product->second) return {};
      end_download(out);
      const Manifest& manifest = *product->second;
      download_ = Download{mac, manifest.product, manifest.build, manifest.size, now};
      download_->to_go_up = kFramesToGoUp;
      want_blocks(0, out);
      break;
    }
    case FetchStep::Data: {
      if (!download_ || fetch->build != download_->build || fetch->value >= download_->size) {
        return {};
      }
      download_->used_at = now;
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

Bridge::Data Bridge::blocks_for(const Packet& packet, uint8_t ways) {
  const Result<Fetch> fetch = decode_fetch(packet.payload);
  if (!fetch || !download_ || download_->device != packet.header.origin) return {};
  if (fetch->step == FetchStep::Manifest) {
    auto product = products_.find(download_->product);
    if (product == products_.end() || !product->second) return {};
    Result<Bytes> manifest = encode(*product->second);
    if (!manifest) return {};
    return {{Block{{}, offer(kMaxChunksPerFetch, ways), std::move(*manifest)}}};
  }
  if (fetch->step != FetchStep::Data || fetch->build != download_->build) return {};
  const uint32_t start = fetch->value;
  auto found = download_->blocks.find(start / kFirmwareBlock);
  if (found == download_->blocks.end() || found->second.empty()) return {{Block{{}, start, {}}}};
  const ByteView rest = ByteView(found->second).skip(start % kFirmwareBlock);
  ways &= fetch->ways;
  const bool is_long = ways & kLongChunks;
  const uint32_t chunk = is_long ? kLongFirmwareChunk : kFirmwareChunk;
  const uint8_t most = is_long ? kMaxLongChunksPerFetch : kMaxChunksPerFetch;
  Data out{{}, ways & kFastRate ? download_->rate : Rate::Mbit1};
  for (uint32_t i = 0; i < std::min(fetch->chunks, most); ++i) {
    const ByteView data = rest.skip(i * chunk).first(chunk);
    if (data.size() == 0) break;
    out.blocks.push_back({{}, start + i * chunk, Bytes(data.begin(), data.end())});
  }
  ++download_->delivery.answers[ways];
  return out;
}

void Bridge::sent(const Mac& to, Rate rate, uint32_t took_us, bool confirmed) {
  if (!download_ || download_->device != to) return;
  Download& download = *download_;
  download.delivery.radio_us += took_us;
  ++(confirmed ? download.delivery.packets[static_cast<size_t>(rate)]
               : download.delivery.unconfirmed);
  if (rate != download.rate) return;  // it was on its way before the rate changed
  if (confirmed) {
    if (download.trouble > 0) --download.trouble;
    if (rate == Rate::Mbit11 || ++download.confirmed < download.to_go_up) return;
    download.rate = static_cast<Rate>(static_cast<uint8_t>(rate) + 1);
    download.went_up = true;
  } else {
    download.confirmed = 0;
    download.trouble += kUnconfirmedTrouble;
    if (rate == Rate::Mbit1 || download.trouble <= kUnconfirmedTrouble) return;
    download.rate = static_cast<Rate>(static_cast<uint8_t>(rate) - 1);
    if (download.went_up) download.to_go_up *= 2;
    download.went_up = false;
  }
  download.trouble = 0;
  download.confirmed = 0;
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
