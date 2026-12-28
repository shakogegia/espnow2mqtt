// The library's real bridge on one side, and on the other the part of a chip that a device needs. Both are in one test
// program, and the time is only a number.
#pragma once

#include <deque>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../host/check.h"
#include "espnow2mqtt/bridge.h"
#include "espnow2mqtt/device_driver.h"

namespace {

constexpr e2m::Mac DEVICE_MAC = {0x24, 0x6f, 0x28, 0xa1, 0xb2, 0xc3};
constexpr e2m::Mac BRIDGE_MAC = {0x34, 0x85, 0x18, 0x0d, 0x0e, 0x0f};
constexpr uint8_t CHANNEL = 1;
const std::string PREFIX = "espnow2mqtt/246f28a1b2c3/";

using Strings = std::vector<std::string>;

/// The bridge, and what a chip keeps while it is off
struct World {
  uint64_t now = 100000;
  uint64_t started_at = 0;
  std::optional<e2m::Bridge> bridge;
  std::vector<e2m::Publish> published;
  std::deque<e2m::Bytes> to_device;
  bool in_range = true;

  e2m::DeviceFlash flash;
  e2m::DeviceRtc rtc;
  e2m::WakeReason reason = e2m::WakeReason::Reset;
  bool radio = false;
  uint32_t radio_start_ms = 0;
  bool long_range = false;  // the radio has it on
  bool sent_long_range = false;  // the last frame
  uint8_t channel = 0;

  World() {
    this->bridge.emplace(BRIDGE_MAC, 1, this->now);
    this->keep(this->bridge->on_mqtt_connected(this->now));
    this->mqtt(this->bridge->id().topic(e2m::kClaimPart), e2m::claim_text({BRIDGE_MAC}));
    this->now += e2m::kRequestLifetimeMs;
    this->keep(this->bridge->tick(this->now));
  }

  void keep(e2m::Effects effects) {
    for (e2m::Publish &p : effects.publish)
      this->published.push_back(std::move(p));
    for (e2m::Frame &frame : effects.send)
      this->to_device.push_back(std::move(frame.bytes));
  }
  void mqtt(const std::string &topic, const std::string &payload) {
    this->keep(this->bridge->on_mqtt_message(topic, payload, this->now));
  }
  Strings on(const std::string &topic) const {
    Strings payloads;
    for (const e2m::Publish &p : this->published) {
      if (p.topic == topic)
        payloads.push_back(p.payload);
    }
    return payloads;
  }
  Strings states(const std::string &key) const { return this->on(PREFIX + "state/" + key); }
  std::string state(const std::string &key) const {
    const Strings all = this->states(key);
    return all.empty() ? "(none)" : all.back();
  }
};

World *world;

struct Port final : e2m::DevicePort {
  e2m::Mac mac() override { return DEVICE_MAC; }
  uint64_t now_ms() override { return world->now; }
  e2m::WakeReason wake_reason() override { return world->reason; }
  e2m::DeviceRtc take_rtc() override { return std::exchange(world->rtc, e2m::DeviceRtc{}); }
  void keep_rtc(const e2m::DeviceRtc &rtc) override { world->rtc = rtc; }
  std::optional<e2m::DeviceFlash> load() override { return world->flash; }
  bool save(const e2m::DeviceFlash &flash) override {
    world->flash = flash;
    return true;
  }
  bool start_radio(bool) override {
    world->now += world->radio_start_ms;
    return world->radio = true;
  }
  void stop_radio() override { world->radio = world->long_range = false; }
  void set_channel(uint8_t channel) override { world->channel = channel; }
  bool has_long_range() override { return true; }
  void use_long_range() override { world->long_range = true; }
  void send(const e2m::Frame &frame) override {
    CHECK(world->radio);
    CHECK(world->long_range || !frame.long_range);
    world->sent_long_range = frame.long_range;
    if (world->in_range && world->channel == CHANNEL)
      world->keep(world->bridge->receive(frame.bytes, e2m::RadioInfo{DEVICE_MAC, -40}, world->now));
  }
  std::optional<e2m::HeardFrame> receive() override {
    if (world->to_device.empty())
      return std::nullopt;
    e2m::HeardFrame frame{BRIDGE_MAC, std::move(world->to_device.front())};
    world->to_device.pop_front();
    return frame;
  }
  void deep_sleep(const e2m::Sleep &) override { CHECK(false); }  // ESPHome's component does it
  void restart() override { CHECK(false); }
  void log(const char *) override {}
};

}  // namespace

e2m::DevicePort &e2m::esp32_port() {
  static Port port;
  return port;
}
