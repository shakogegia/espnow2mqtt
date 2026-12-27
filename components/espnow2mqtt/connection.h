#pragma once

#ifdef USE_ESP32

#include <cstdint>
#include <string>

#include "esphome/core/string_ref.h"

#include "espnow2mqtt/discovery.h"

namespace esphome::espnow2mqtt {

class OwnChannel;

/// What a connection reports. All calls come from the main loop.
class ConnectionListener {
 public:
  /// The subscriptions from before a lost connection are back already
  virtual void on_mqtt_connect() = 0;
  virtual void on_mqtt_disconnect() = 0;
  virtual void on_mqtt_message(StringRef topic, StringRef payload) = 0;
};

/// The bridge's way to the MQTT server. Everything goes with QoS 0.
class Connection {
 public:
  /// The topic says "online" while the bridge is connected, and "offline" after that. Comes before start().
  virtual void set_availability_topic(const std::string &topic) = 0;
  virtual void start(ConnectionListener *listener) = 0;

  virtual bool is_connected() const = 0;
  /// If a computer at the other end of a cable has the MQTT connection
  virtual bool is_cable() const { return false; }
  /// For a radio without a Wi-Fi network. On Wi-Fi, the router chooses the channel, and this is empty.
  virtual OwnChannel *own_channel() const { return nullptr; }
  /// If only the MQTT server is missing
  virtual bool has_network() const = 0;
  /// If nobody can read a secret that comes from Home Assistant
  virtual bool is_private() const = 0;
  /// Fills in what it knows
  virtual void describe(e2m::BridgeHealth &health) const = 0;

  /// Returns false if the message has to wait
  virtual bool publish(const std::string &topic, const std::string &payload, bool retain) = 0;
  /// It keeps the topic over a lost connection
  virtual void subscribe(const std::string &topic) = 0;
  virtual void unsubscribe(const std::string &topic) = 0;
  /// If one subscription is enough for all commands of a device. It can change with a new connection.
  virtual bool takes_filters() const { return true; }

  /// If the bridge also has work without the MQTT server, so a restart can't just try the connection again
  virtual void set_has_other_work(bool has_other_work) {}

  /// For a bridge that can't work: says "offline" and stays away
  virtual void give_up() = 0;
  /// The availability topic belongs to another bridge now, so the next restart says nothing on it
  virtual void leave_quietly() = 0;
};

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32
