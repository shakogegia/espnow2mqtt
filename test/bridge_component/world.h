// The ESPHome component as it is in the firmware, with the real library on both sides of the radio. Only ESPHome,
// ESP-IDF, the broker and the air are simulated.
#pragma once

#include <memory>

#include "../host/check.h"
#include "../host/topics.h"
#include "computer.h"
#include "espnow2mqtt.h"
#include "espnow2mqtt/base64.h"
#include "espnow2mqtt/device.h"
#include "espnow2mqtt/sealed.h"
#include "mqtt_connection.h"
#include "ota/usb_update.h"
#include "own_channel.h"
#include "power_choice.h"
#include "signed_updates.h"
#include "usb_connection.h"

using namespace e2m;

inline constexpr uint8_t RELAY = 1, BUTTON = 2, LEVEL = 3, INTERVAL = 4;
inline constexpr const char *CODE = "sim-pairing-code";
inline constexpr const char *MANIFEST = "https://example.com/manifest-usb.json";
inline constexpr const char *USER = "sim-user", *PASSWORD = "sim-password";
inline const std::string EPOCH = "espnow2mqtt/epoch";
inline const std::string BACKUP_KEY = "AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8=";
inline const std::string OTHER_BACKUP_KEY = "/wECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8=";
inline constexpr Mac NEW_BOARD = {0x34, 0x85, 0x18, 0x99, 0x99, 0x99};
inline const std::string PREFIX = "espnow2mqtt/bridge/";
inline const std::string STATE = PREFIX + kStatePart, PERMIT_JOIN = PREFIX + kPermitJoinPart,
                  PAIRING_CODE = PREFIX + kPairingCodePart, BACKUP = PREFIX + kBackupPart,
                  OLD_BACKUP = PREFIX + kOldBackupPart, AVAILABILITY = PREFIX + kAvailabilityPart,
                  CLAIM = PREFIX + kClaimPart, LED = PREFIX + kLedPart, LINKS = PREFIX + kLinksPart;

inline Description describe(const std::string &name) {
  Description d;
  d.name = name;
  Entity relay;
  relay.id = RELAY;
  relay.kind = EntityKind::Switch;
  relay.key = "relay";
  relay.name = "Relay";
  Entity button;
  button.id = BUTTON;
  button.kind = EntityKind::Event;
  button.key = "button";
  button.name = "Button";
  button.options = {"press"};
  Entity level;
  level.id = LEVEL;
  level.kind = EntityKind::Sensor;
  level.key = "level";
  level.name = "Level";
  Entity interval;
  interval.id = INTERVAL;
  interval.kind = EntityKind::Number;
  interval.key = "interval";
  interval.name = "Interval";
  interval.entity_category = "config";
  interval.range = Range{0, 1000, 1};
  d.entities = {relay, button, level, interval};
  return d;
}

struct Led : esphome::GPIOPin {
  void setup() override { this->is_output = true; }
  void digital_write(bool value) override { this->on = value; }
  bool is_output = false;
  std::optional<bool> on;
};

struct Program {
  Led led;
  esphome::espnow::ESPNowComponent radio;
  esphome::mqtt::MQTTClientComponent mqtt;
  esphome::espnow2mqtt::MqttConnection mqtt_connection;
  esphome::espnow2mqtt::OwnChannel channel;
  esphome::espnow2mqtt::UsbConnection usb;
  esphome::espnow2mqtt::UsbUpdate usb_update;
  esphome::espnow2mqtt::Antenna antenna;
  esphome::espnow2mqtt::BridgeName name;
  esphome::espnow2mqtt::LongRange long_range;
  esphome::espnow2mqtt::Espnow2MqttComponent component;
};

struct Node {
  DeviceConfig config;
  DeviceFlash flash;
  std::optional<DeviceSession> session;
  uint8_t channel = 0;
  int rssi = -40;
  std::vector<ReportItem> commands;
  std::map<std::string, std::vector<std::optional<std::string>>> states;
  std::vector<Notice> notices;
  Bytes firmware;         // the new one that it wrote
  bool updated = false;

  std::string id() const { return mac_text(this->config.mac); }
  std::string record() const { return "e2m_devices/" + this->id(); }
  std::string waiting() const { return "e2m_waiting/" + this->id(); }
  std::string topic(const std::string &rest) const { return "espnow2mqtt/" + this->id() + "/" + rest; }
  std::string discovery() const { return discovery_topic(this->config.mac); }
};

class World {
 public:
  inline static bool over_usb = false, over_ethernet = false;

  explicit World(size_t devices = 1, bool listening = true, bool installer = false, std::string backup_key = "")
      : backup_key(std::move(backup_key)), installer_(installer) {
    chip = Chip{};
    chip.usb = over_usb;
    chip.ethernet = over_ethernet;
    chip.transmit = [this](const Frame &frame) { this->bridge_sends_(frame); };
    for (size_t i = 0; i < devices; i++)
      this->add(describe("Node " + std::to_string(i + 1)), listening);
    this->start();
    this->run(4000);  // the bridge ignores every frame for 3 s, and then it knows that it can keep its name
  }

  ~World() {
    std::vector<std::string> secrets = {CODE, USER, PASSWORD, BACKUP_KEY, OTHER_BACKUP_KEY};
    for (const auto &[key, value] : chip.flash) {
      if (key.starts_with("e2m_devices/") && value.size() >= 4)
        secrets.push_back(check::show(Bytes(value.begin(), value.begin() + 4)));
    }
    for (const std::string &line : chip.log) {
      for (const std::string &secret : secrets)
        CHECK(line.find(secret) == std::string::npos);
    }
    for (const Chip::Message &message : chip.published) {
      for (const std::string &secret : secrets)
        CHECK(message.payload.find(secret) == std::string::npos);
      for (const auto &[key, value] : chip.flash) {
        if (key.starts_with("e2m_devices/") && value.size() >= 16)
          CHECK(message.payload.find(to_base64(ByteView(value).first(15))) == std::string::npos);
      }
    }
    CHECK(chip.most_peers <= 1);
    CHECK_EQ(chip.double_subscriptions, 0u);
  }

  Node &add(Description description, bool listening = true) {
    Node &node = this->nodes_.emplace_back();
    node.config.mac = {0x02, 0, 0, 0, 0, static_cast<uint8_t>(this->nodes_.size())};
    node.config.description = std::move(description);
    node.config.listening = listening;
    node.session.emplace(std::move(*DeviceSession::boot(node.config, node.flash)));
    return node;
  }

  Node &node(size_t i = 0) { return this->nodes_[i]; }
  Program &program() { return *this->program_; }

  void start() {
    this->program_.reset();
    esphome::App.scheduler.clear();
    this->program_ = std::make_unique<Program>();
    esphome::mqtt::global_mqtt_client = &this->program_->mqtt;
    this->program_->component.set_parent(&this->program_->radio);
    this->program_->component.set_name(&this->program_->name);
    this->program_->mqtt_connection.set_reboot_timeout(15 * 60 * 1000);
    esphome::espnow2mqtt::Connection *connection = &this->program_->mqtt_connection;
    if (chip.usb || chip.ethernet) {
      this->program_->channel.set_parent(&this->program_->radio);
      this->program_->channel.set_bridge(&this->program_->component);
      if (this->chooses_channel)
        this->program_->channel.set_choose();
    }
    if (chip.ethernet)
      this->program_->mqtt_connection.set_channel(&this->program_->channel);
    if (chip.usb) {
      connection = &this->program_->usb;
      this->program_->usb.set_channel(&this->program_->channel);
      this->program_->usb.set_bridge(&this->program_->component, &this->program_->name);
      this->program_->usb_update.set_manifest(MANIFEST);
      this->program_->usb.set_update(&this->program_->usb_update);
      esphome::App.usb_connection = &this->program_->usb;
      chip.millisecond = this->other_end;
    }
    this->program_->component.set_connection(connection);
    this->program_->component.set_antenna(&this->program_->antenna);
    this->program_->component.set_long_range(&this->program_->long_range);
    this->program_->name.set_connection(connection);
    if (!this->fixed_name.empty())
      this->program_->name.set_fixed(this->fixed_name.c_str());
    if (!this->backup_key.empty())
      this->program_->component.set_config_backup_key(this->backup_key.c_str());
    if (this->has_led)
      this->program_->component.set_led_pin(&this->program_->led);
    if (this->color_led_pin)
      this->program_->component.set_color_led_pin(*this->color_led_pin);
    if (this->installer_) {
      this->program_->mqtt.set_enable_on_boot(false);
      this->program_->component.set_mqtt_login_from_home_assistant();
    }
    if (!chip.new_firmware.empty())
      chip.version = chip.new_firmware.substr(9, chip.new_firmware.find(' ', 9) - 9);
    chip.app = chip.next_app;
    chip.written = chip.flash;
    chip.peers.clear();
    chip.client_topics.clear();
    chip.to_client.clear();
    chip.usb_to_bridge.clear();
    chip.channel = 1;
    chip.channels = 11;
    chip.away = false;
    chip.scan_ends = 0;
    chip.max_tx_power = 80;
    chip.modes = WIFI_PROTOCOL_11B;
    chip.radio_on = !chip.usb && !chip.ethernet;  // or only the component that needs it starts it
    chip.on_air.clear();
    chip.pins.clear();
    chip.claimed = 0x3f000;
    this->guard_([this] {
      esphome::espnow2mqtt::check_running_firmware();
      this->program_->antenna.setup();
      this->program_->name.setup();
      this->program_->long_range.setup();
      chip.radio_on = true;
      this->program_->component.setup();
    });
  }

  void run(uint32_t ms) {
    this->run_until([] { return false; }, ms);
  }

  template<typename F> bool run_until(F &&done, uint32_t ms) {
    for (const uint64_t end = chip.now + ms; chip.now < end;) {
      if (done())
        return true;
      chip.now++;
      if (chip.usb)
        this->other_end();
      run_wifi_scan();
      if (chip.now % 16 == 0 || esphome::App.wake_requested || this->program_->radio.wakes_loop() ||
          (chip.usb && this->computer.is_open()))
        this->loop_bridge_();
      for (Node &node : this->nodes_)
        this->carry_out_(node, node.session->tick(chip.now));
    }
    return done();
  }

  void from_home(const std::string &topic, const std::string &payload, bool retain = false) {
    if (retain && payload.empty()) {
      chip.retained.erase(topic);
    } else if (retain) {
      chip.retained[topic] = payload;
    }
    if (listens_to(chip.client_topics, topic))
      chip.to_client.push_back({topic, payload, 0, false});
  }

  // What Home Assistant does with a bridge from the installer
  void open_api(const std::string &address, const std::string &client = "Home Assistant 2026.12.3") {
    this->program_->component.on_api_client(ref(client), ref(address));
  }
  std::string connect_mqtt(const std::string &host, const std::string &user, const std::string &password,
                           int32_t port = 0) {
    this->program_->component.connect_mqtt(host, port, user, password);
    CHECK(this->run_until([this] { return this->program_->component.mqtt_login_done(); }, 20000));
    return this->program_->component.mqtt_login_error();
  }

  // What Home Assistant does where others can read the arguments of an action
  std::string sealed(std::string_view purpose, ByteView secret) {
    Result<Bytes> key = from_base64(this->program_->component.seal_key());
    PublicKey receiver{};
    if (!key || key->size() != receiver.size())
      return {};
    std::copy(key->begin(), key->end(), receiver.begin());
    Result<std::string> out = seal_secret(receiver, purpose, secret);
    return out ? *out : std::string();
  }
  std::string connect_mqtt_sealed(const std::string &sealed) {
    this->program_->component.connect_mqtt_sealed(sealed);
    CHECK(this->run_until([this] { return this->program_->component.mqtt_login_done(); }, 20000));
    return this->program_->component.mqtt_login_error();
  }
  std::string sealed_login(const std::string &host, const std::string &user, const std::string &password) {
    return this->sealed(kSealedMqttLogin, write_mqtt_login({host, 1883, user, password}));
  }

  void press_pair(Node &node, bool with_code = false) {
    if (with_code)
      this->from_home(PAIRING_CODE, CODE);
    this->from_home(PERMIT_JOIN, "ON");
    this->run(100);
    CHECK(node.session->start_pairing().ok());
  }

  bool pair(Node &node) {
    this->press_pair(node);
    return this->run_until([&] { return this->works(node); }, 20000);
  }

  void forget(Node &node) {
    this->from_home(node.topic("set/e2m_forget"), "PRESS");
    this->run(100);
  }

  // Both sides are done, and Home Assistant shows the device
  bool works(const Node &node) const {
    return node.session->paired() && node.session->idle() && chip.retained.count(node.discovery()) > 0 &&
           listens_to(chip.client_topics, node.topic("set/relay"));
  }

  size_t frames_sent() const { return this->seqs_.size(); }

  // The bridge dies, and another board with the same firmware takes its place
  void replace_board() {
    chip.flash.clear();
    chip.mac = NEW_BOARD;
    this->start();
  }

  std::string backup_key;
  std::string fixed_name;
  bool chooses_channel = false;  // from the next start on
  bool has_led = false;
  std::optional<uint8_t> color_led_pin;

  Computer computer;
  // What is at the other end of the USB cable, for one millisecond
  std::function<void()> other_end = [this] { this->computer.run(); };
  int restarts = 0;
  std::function<void(const Frame &)> hears_bridge = [](const Frame &) {};
  std::function<bool(const Node &)> loses_answer = [](const Node &) { return false; };

 private:
  static esphome::StringRef ref(const std::string &text) { return {text.data(), text.size()}; }

  template<typename F> void guard_(F &&f) {
    try {
      f();
    } catch (const Restart &) {
      this->restarts++;
      this->start();
    }
  }

  void loop_bridge_() {
    this->guard_([this] {
      Program &program = *this->program_;
      if (!chip.usb) {
        run_mqtt_clients();
        program.mqtt.loop();
      }
      esphome::App.wake_requested = false;
      program.antenna.loop();
      program.long_range.loop();
      if (!program.component.is_failed())
        program.component.loop();
      if (chip.usb || chip.ethernet)
        program.channel.loop();
      if (chip.usb)
        program.usb.loop();
      // espnow turns its loop off when it has nothing to do, and ESPHome puts one that starts again last
      program.radio.loop();
      program.component.run_timeouts();
      program.usb_update.run_timeouts();
      esphome::App.scheduler.run();
    });
  }

  void bridge_sends_(const Frame &frame) {
    // Only a restart with an old epoch gives two frames the same nonce
    const Header header = *peek_header(frame.bytes);
    const Seq seq = header.seq;
    CHECK_EQ(chip.sends_long_range(frame), header.long_range);
    CHECK(this->seqs_.emplace(seq.epoch, seq.counter).second);
    uint32_t epoch = 0;
    memcpy(&epoch, chip.flash.at(EPOCH).data(), sizeof epoch);
    CHECK(seq.epoch <= epoch && epoch - seq.epoch < kEpochBlock);
    this->hears_bridge(frame);
    for (Node &node : this->nodes_) {
      if (node.config.mac == frame.to && node.channel == CHANNEL && !chip.away && !this->loses_answer(node))
        this->carry_out_(node, node.session->receive(frame.bytes, chip.mac, chip.now));
    }
  }

  void carry_out_(Node &node, DeviceEffects effects) {
    if (effects.save)
      node.flash = *effects.save;
    std::move(effects.commands.begin(), effects.commands.end(), std::back_inserter(node.commands));
    for (StateValue &state : effects.states)
      node.states[state.path].push_back(std::move(state.value));
    if (effects.channel)
      node.channel = *effects.channel;
    if (effects.send && node.channel == CHANNEL && !chip.away &&
        (chip.has_long_range() || !effects.send->long_range))
      chip.on_air.push_back({node.config.mac, effects.send->to, effects.send->bytes, node.rssi});
    if (effects.firmware) {
      const Bytes &data = effects.firmware->data;
      node.firmware.insert(node.firmware.end(), data.begin(), data.end());
      node.session->part_stored(2);  // or there is nothing to report
    }
    node.updated |= effects.restart;
    if (!effects.notice)
      return;
    node.notices.push_back(*effects.notice);
    if (*effects.notice == Notice::Paired) {
      // The bridge may only confirm a key that a restart can't lose
      auto record = chip.flash.find(node.record());
      REQUIRE(record != chip.flash.end());
      CHECK(std::equal(node.flash.key.bytes.begin(), node.flash.key.bytes.end(), record->second.begin()));
    }
  }

  static constexpr uint8_t CHANNEL = 6;

  const bool installer_;
  std::deque<Node> nodes_;
  std::unique_ptr<Program> program_;
  std::set<std::pair<uint32_t, uint32_t>> seqs_;
};
