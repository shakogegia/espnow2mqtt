#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "espnow2mqtt/backup.h"
#include "espnow2mqtt/command_queue.h"
#include "espnow2mqtt/description.h"
#include "espnow2mqtt/discovery.h"
#include "espnow2mqtt/error.h"
#include "espnow2mqtt/firmware.h"
#include "espnow2mqtt/links.h"
#include "espnow2mqtt/loss_meter.h"
#include "espnow2mqtt/ownership.h"
#include "espnow2mqtt/pairing.h"
#include "espnow2mqtt/payloads.h"
#include "espnow2mqtt/protocol.h"
#include "espnow2mqtt/replay.h"
#include "espnow2mqtt/state_cache.h"

namespace e2m {

constexpr uint32_t kPermitJoinMs = 120 * 1000;
// In dBm. Only near devices can pair. One that sends with low power arrives 11.5 dB weaker, and
// the boards that need it have poor antennas: some reach -71 from a meter away.
constexpr int kMinPairingRssi = -60;
constexpr int kMinPairingRssiLowPower = -75;

// The bridge raises its epoch while it runs. It reserves so many at a time, because
// each reservation is a write to flash.
constexpr uint32_t kEpochBlock = 256;

constexpr size_t kUsualDescription = 700;  // about 10 sensors

// What the bridge keeps about a device across a reboot.
struct SavedDevice {
  Key key;
  Bytes description;  // encoded, empty if the device has not described itself
};

struct DeviceRecord {
  Mac mac;
  SavedDevice saved;
};

// The settings that wait for a device, which must outlive a reboot too. They have
// a record of their own, because they change more often than the device.
struct SettingsRecord {
  Mac mac;
  Bytes settings;  // empty if none wait, and then the record goes
};

// How a frame arrived: the MAC address of the radio that sent it, which is a
// relay's if there is one, and its signal strength in dBm.
struct RadioInfo {
  Mac source;
  int rssi;
};

struct Publish {
  std::string topic;
  std::string payload;
  bool retain;
  // Must reach the broker after every ordered message before it and before
  // everything after it. The bridge repeats most of them after a connect. Of the
  // others, one that is not retained is of no use when it is late.
  bool ordered;
};

// What the caller must do, in the order of the members. A record is saved
// before the answer goes out, so that a crash can't separate the two sides of
// a pairing. The same goes for settings: an old one in flash would undo a newer
// one that the device already has.
struct Effects {
  // The highest epoch that the bridge may use from now on. If it can't be saved, the
  // caller must restart without sending anything: the bridge's nonces could repeat.
  std::optional<uint32_t> epoch;
  // For Bridge::set_given_epoch() after the next start. The same goes for this one.
  std::optional<uint32_t> given_epoch;
  std::vector<SettingsRecord> settings;
  std::vector<DeviceRecord> save;
  std::vector<Mac> erase;  // with their settings
  std::vector<std::string> unsubscribe;  // also single topics that a filter covers
  // Publish an empty retained message on each, unless its command_filter() is still
  // subscribed. A retained command would run again at every connect.
  std::vector<std::string> clear;
  std::vector<std::string> subscribe;
  // With QoS 0: an MQTT client sends a message with another QoS again if it hears
  // no confirmation, which repeats events and brings old values back.
  std::vector<Publish> publish;
  std::vector<Frame> send;
  // Replace all saved devices with these, raise the epoch as epoch_after_restore()
  // says, publish the messages above and restart. Nothing else is in the Effects.
  std::optional<Backup> restore;
  // Another bridge has the name. Save this one, and restart without a word on the
  // availability topic, which belongs to the other bridge.
  std::optional<std::string> rename;
  std::optional<bool> led;  // turn the LED on or off, and keep that for the next boot
  std::optional<bool> long_range;  // keep it for the next boot, and restart
  // Keep these two for restore_links() at the next boot.
  std::optional<std::string> links;
  std::optional<std::string> open_links;
  std::optional<Error> refused;  // why the input was not used, for the log
  std::vector<std::string> news;  // for the log
};

// The bridge's protocol logic, without radio, MQTT, flash or a clock.
// now_ms is the time in milliseconds of a clock that never goes back.
class Bridge {
 public:
  // epoch must be above 0 and above every epoch that an earlier boot had reserved.
  // It and the rest of its block, so epoch + kEpochBlock - 1, must already be saved
  // to flash: the bridge's nonces repeat otherwise.
  // may_rename: it can take another name if another bridge on the broker has this one.
  Bridge(BridgeId own, uint32_t epoch, uint64_t now_ms, bool may_rename = true)
      : own_(std::move(own)),
        may_rename_(may_rename),
        epoch_(epoch),
        epoch_since_(now_ms),
        reserved_epoch_(epoch + kEpochBlock - 1),
        oldest_epoch_(epoch),
        half_epoch_(epoch),
        half_since_(now_ms),
        booted_(now_ms),
        seq_(Seq{epoch, 0}) {}

  // The last given_epoch, if there was one. Call it right after the constructor.
  void set_given_epoch(uint32_t epoch) { given_epoch_ = epoch; }

  // Call once per saved device after the constructor. A saved description
  // that is no longer valid is dropped, and the device describes itself again.
  // settings is what the last SettingsRecord of the device had.
  void restore(const DeviceRecord& record, const Bytes& settings = {});

  // The last Effects::links, so that links work before MQTT does, and the last
  // Effects::open_links, so that nothing stays on because of a restart. Call it after
  // restore().
  void restore_links(std::string_view links, std::string_view open_links = {});

  // Keeps an encrypted backup of the keys on the broker. Without a call there is
  // none. may_restore: this bridge has never had a device, so it takes over the
  // devices of the backup that it finds. It makes no backup of its own until it
  // has paired one, because that would overwrite the one it looks for.
  Effects enable_backup(const BackupKey& key, bool may_restore);

  // The ways in Fetch::ways that the radio can use. Without a call there is none.
  void can_send(uint8_t ways) { ways_ = ways; }

  // After each frame that has left: how long the radio took, and if the device's radio confirmed
  // it. The bridge finds the rate for a download with it. Returns the rate for a repetition.
  Rate sent(const Frame& frame, uint32_t took_us, bool confirmed);

  // If a new device can pair now.
  bool is_pairing() const { return permit_join_until_.has_value(); }
  // If a device gets its firmware now.
  bool is_updating() const { return download_.has_value(); }

  // Call it after the constructor if the keys of the paired devices are gone, so
  // that Home Assistant shows it.
  void lost_all_keys() {
    last_pairing_.text = "The bridge lost its keys. Without a backup, pair every device again";
  }

  // Lets Home Assistant switch an LED on the bridge's board, or no longer. led is
  // as it is now.
  Effects set_led(const std::optional<BridgeLed>& led);

  // Call it after the constructor if the radio can hear Espressif's Long Range mode, with whether
  // it does. Home Assistant can then change that.
  void can_hear_long_range(bool on) { long_range_ = on; }

  // For Home Assistant, which knows what the pins of the board do.
  Effects set_antenna(const BridgeAntenna& antenna);

  // Call it when the radio is on another channel for good. What got lost on the old one says
  // nothing about this one.
  void changed_channel();

  // Says how many bytes are free. A chip without memory restarts, and would do that again and
  // again with the same devices. So the bridge refuses a device that leaves too little. Without
  // a call, there is always enough.
  void set_free_memory(std::function<size_t()> free) { free_memory_ = std::move(free); }

  // Call it after the constructor if the health messages have the chip's temperature.
  void has_temperature() { has_temperature_ = true; }

  const BridgeId& id() const { return own_; }
  // On this connection, so that messages to the bridge's own topics are in order.
  bool has_links() const { return !links_.empty(); }
  bool has_name() const { return link_ == Link::Settled; }
  size_t device_count() const;  // without those that have moved to another bridge

  // While MQTT is away, it drops every frame except for some of the devices in a link. No
  // answer makes the device send it again, so nothing is confirmed that can't be published.
  Effects receive(ByteView frame, const RadioInfo& radio, uint64_t now_ms);

  // A message on one of the topics that the bridge subscribed to.
  Effects on_mqtt_message(std::string_view topic, std::string_view payload, uint64_t now_ms);

  // First the bridge asks whether its name is free and which of its devices have
  // moved to another bridge. The rest follows from tick(), one device per call,
  // because all at once may not fit in RAM.
  Effects on_mqtt_connected(uint64_t now_ms);
  void on_mqtt_disconnected();

  // Call it often, at least every 100 ms, and after on_mqtt_connected() once
  // the messages of the last call have left.
  Effects tick(uint64_t now_ms);

 private:
  static constexpr size_t kMaxRecent = 64;
  // Without MQTT, there is also room for the devices in links after a lot of values
  static constexpr size_t kMaxWaitingValues = 128;

  enum class Link : uint8_t {
    Away,
    Asking,    // sent the claim, and waits for its echo
    Settling,  // works, but another bridge may still say that it has the name
    Settled,
    Taken,     // another bridge has the name, and this one can't change it
  };

  struct Stored {
    Bytes encoded;
    uint16_t hash;
    std::string product;  // from the description, for what looks at all devices

    // Up to four times as large as encoded, for as long as it is there
    Description decode() const;
  };

  // From the last accepted packet.
  struct Contact {
    Mac source;
    int rssi;
    uint32_t epoch;
    uint64_t at;
  };

  // What a relay last said about a device behind it.
  struct RelaySignal {
    Mac relay{};
    int8_t rssi = 0;
  };

  // The way of a packet that passed two relays, as the last one of them said.
  struct TwoRelays {
    Mac last;
    Mac first;
    uint64_t at;
  };

  // What a device on a battery said about its wakes, and what the bridge makes of it
  struct ToldWakes {
    Wakes total;
    uint64_t at;
    Wake usual;
  };

  struct Nudge {
    uint8_t sent;
    uint64_t next;
  };

  // The way that somebody tries for a device while they look for a good place. Without it, what
  // somebody saved for the device counts.
  struct PlaceWay {
    bool is_chosen = false;
    std::optional<Mac> radio{};  // a relay, or the device itself. nullopt for any way
    friend bool operator==(const PlaceWay& a, const PlaceWay& b) {
      return a.is_chosen == b.is_chosen && a.radio == b.radio;
    }
  };

  // Somebody looks for a good place for the device, and sees how well the bridge hears it
  struct Place {
    uint64_t until = 0;
    std::optional<uint64_t> asked_at;  // the last time
    uint16_t answers = 0;  // a bit per question, the last one at the end
    uint8_t asked = 0;     // how many of those bits count
    uint8_t per_second = 2;
    PlaceWay way;
  };

  // A radio that a device's packets came from during an update: its own, or a relay
  struct Path {
    Mac radio;
    int8_t rssi = -128;
    uint64_t heard_at = 0;
    bool takes_long_frames = false;
    bool is_slow = false;  // it got through only at the lowest rate
    uint32_t failures = 0;   // how often it had too much trouble
    uint32_t successes = 0;  // the last answers that arrived
  };

  struct Update {
    uint32_t target = 0;  // the build that the user wants on it, 0 for none
    uint8_t tries = 0;     // without getting further
    uint32_t reached = 0;  // the end of the data that the device has, at most
    std::optional<unsigned> percent;
    std::optional<uint32_t> restarted;  // it had this epoch when it left to start the new firmware
    std::string note;
    std::vector<Path> paths{};
    std::optional<Mac> path{};  // the one that all answers take
    uint32_t trouble = 0;       // on it
    uint32_t asked_for = 0;     // where the data of the last Fetch started
    uint64_t answered_at = 0;   // the last packet
    bool repeated = false;      // the device sent it again
    Mac answered_on{};          // the path of the last answer to that
  };

  // The one firmware that is on its way to a device. A block is empty until it
  // has arrived from the broker.
  struct Download {
    Mac device;
    std::string product;
    uint32_t build;
    uint32_t size;
    uint64_t used_at;
    std::map<uint32_t, Bytes> blocks{};
    Delivery delivery{};
    std::optional<Mac> to{};  // the radio that the data goes to

    // The rate for frames that can go faster, and what decides about the next one
    Rate rate = Rate::Mbit11;
    uint32_t trouble = 0;
    uint32_t confirmed = 0;  // in a row, at this rate
    uint32_t to_go_up = 0;   // that many
    bool went_up = false;

    uint32_t sent_to = 0;  // the end of the data that went out
  };

  // Whether a device is home. It is until it has been silent for some time, in which the
  // bridge could hear it.
  struct Presence {
    std::string key;
    uint32_t away_after_ms = 0;
    std::optional<bool> home;  // what Home Assistant knows from this connection
    uint64_t listens_since = 0;
  };

  struct Device {
    Key key;
    uint64_t key_mark = 0;
    bool owned = false;      // the broker says on this connection that it is ours
    bool elsewhere = false;  // another bridge has paired it
    uint32_t first_epoch = 0;  // of this bridge with its key, if it came from another bridge
    uint64_t joined_at = 0;    // the same
    std::optional<Stored> stored;
    ReplayGuard replay;
    std::optional<Error> refused;  // why the packet at replay.last() got no answer
    std::optional<Error> cant_show;  // why the description that it has now was refused
    DescribeAssembler assembler{kMaxStoredDescription};
    PartAssembler parts;  // of its reports
    CommandQueue commands;
    Bytes saved_settings;  // as they are in flash
    std::optional<Contact> contact;
    bool listening = false;
    bool said_hello = false;  // since the bridge started
    bool long_range = false;  // its radio sent the last frame in that mode, also as a relay
    bool stays_awake = false;  // the same, but also from before the bridge's last restart
    uint32_t expires_after_ms = 0;  // as its description says, 0 for never
    std::optional<Reachable> reachable;  // what the broker has, on this connection
    uint64_t listened_at = 0;  // when it last said so
    bool passes_long_frames = false;  // as a relay
    bool is_relay = false;            // it has said so, or passed something on
    std::optional<uint64_t> heard_at;  // its own radio, not through a relay
    std::vector<std::string> watched;  // the paths of the last Hello
    // The states that it may read. nullopt if Home Assistant doesn't say it, and then it is all
    // that is shared with any device.
    std::optional<std::vector<std::string>> may_read;
    bool old_may_read = false;  // it is from before this connection
    // What Home Assistant knows about them, sorted. nullopt until a Hello has paths.
    std::optional<std::vector<std::string>> told;
    uint32_t told_epoch = 0;  // of the device
    std::optional<Nudge> nudge;
    std::optional<Place> place;
    std::map<uint8_t, KnownState> known;  // by entity id, only what can be toggled
    // How it was before the commands that the device may not have followed yet
    std::map<uint8_t, KnownState> known_before;
    // The last value of each sensor, by entity id, for the links that look at one. A pair is
    // smaller than a node of a map
    std::vector<std::pair<uint8_t, float>> values;
    LossMeter loss;
    std::array<RelaySignal, 2> relay_signals{};  // of the last two that said it, the newest first
    std::optional<TwoRelays> two_relays;
    std::optional<ToldWakes> wakes;
    // The device says it once, so it waits here while MQTT is away
    StartReason start_to_tell = StartReason::None;
    std::optional<uint64_t> diagnostics_at;
    bool to_announce = true;     // on this MQTT connection
    bool newly_paired = false;  // until it has described itself
    bool has_its_key = true;    // it sent more than its description, so it saw an answer
    Update update;
    std::optional<Presence> presence;
  };

  // A packet of a device with what the bridge reads in it. Each is decoded when the first one
  // asks for it and only once, because a description alone takes dozens of allocations.
  class Incoming {
   public:
    // device is nullptr if the bridge has none for the packet yet.
    Incoming(const Packet& packet, const Device* device);

    const Packet& packet() const { return *packet_; }
    const Header& header() const { return packet_->header; }
    // If its entity ids mean what the bridge has stored.
    bool is_described() const { return stored_ != nullptr; }
    // The one that the packet is for. An empty one if the bridge doesn't have it.
    const Description& description();
    // Of a Report. use() joins its parts in place, after all others have read it.
    Result<Report>& report();

   private:
    const Packet* packet_;
    const Stored* stored_;
    std::optional<Description> description_;
    std::optional<Result<Report>> report_;
  };

  struct RunningLink {
    ControlLink link;
    std::optional<bool> met{};  // what the last value of its sensor said
    // It has set something that it has to set back, after the end of what started it
    bool open = false;
    bool over() const { return back_at || setting_back; }
    std::optional<uint64_t> back_at{};  // since that end
    std::optional<uint8_t> setting_back{};  // the control, until its device has the command
  };

  // The way that somebody chose for a device. The device takes the way that its answers come
  // on, so the bridge answers only the packets that came this way, as long as that works.
  struct Choice {
    Mac radio{};  // a relay, or the device itself
    uint32_t trouble = 0;
    uint32_t pause_ms = 0;        // the last one
    uint64_t paused_until = 0;    // until then, the device can take any way
    std::optional<Seq> judged{};  // the last packet that counted
    bool judged_good = false;
  };

  // A value that may have gone into a connection that was dead already.
  struct Recent {
    Mac device;
    Message message;
    uint64_t at;
  };

  // A device that asked to pair. It becomes a Device with its first Describe.
  struct Candidate {
    Mac mac;
    PacketType type;   // of the request
    PublicKey device;  // from the request
    Bytes response;
    Key key;
    uint64_t since;
  };

  // A device that goes to another bridge.
  struct Move {
    Mac mac;
    std::string to;
    uint64_t until;
    uint64_t next;  // when to say it again
    // From the other bridge, once it is ready. From then on, this one is silent for the device.
    std::optional<Challenge> challenge{};
    uint32_t epoch = 0;         // with which the other one begins
    uint32_t given_before = 0;  // given_epoch_ without this move
  };

  // A device that another bridge wants to give to this one.
  struct Expected {
    Mac mac;
    std::string from;
    Challenge challenge;
    uint64_t since;
  };

  // A device that has moved away. Its new bridge may be out of its reach.
  struct Moved {
    Key key;
    std::string to;
    uint32_t epoch;           // the last one that the device can have from this bridge
    std::optional<Seq> last;  // that this bridge has used
    std::optional<Seq> heard{};  // the first packet since
    uint64_t heard_at = 0;
    uint64_t asked_at = 0;
    uint8_t asked = 0;  // how often
  };

  // A device whose requests to pair have all been too weak so far.
  struct Faint {
    Mac mac;
    uint64_t since;
  };

  Result<void> handle(ByteView frame, const RadioInfo& radio, uint64_t now, Effects& out);
  Result<void> ask_again(const Key& key, const Header& header, const RadioInfo& radio,
                         uint64_t now, Effects& out);
  Result<void> put_off(const Key& key, const Header& header, const RadioInfo& radio, Effects& out);
  Result<void> send_resync(const Key& key, const Header& header, const RadioInfo& radio,
                           Effects& out);
  bool is_recent(uint32_t epoch, uint64_t now) const;
  static bool must_be_recent(Incoming& incoming);
  void raise_epoch(uint64_t now, Effects& out);
  void drop_old_epochs(uint64_t now, Effects& out);
  Result<void> pair(const Packet& packet, const RadioInfo& radio, uint64_t now, Effects& out);
  std::optional<Error> refusal_for_code(const Packet& packet) const;
  Result<Candidate> make_candidate(const Mac& mac, const CodePairReq& request, bool with_code,
                                   uint64_t now) const;
  void refuse_pairing(const Mac& mac, Error reason, uint64_t now, Effects& out);
  Device& admit(const Mac& mac, Effects& out);
  void accept(const Mac& mac, Device& device, const Header& header, const RadioInfo& radio,
              uint64_t now, Effects& out);
  // start is for the message right after a Hello that said it
  static void note_relay(Device& device);
  void publish_diagnostics(const Header& header, Device& device, uint64_t now, Effects& out);
  Message diagnostics(const Header& header, const Device& device, uint64_t now,
                      StartReason start = StartReason::None) const;
  Result<void> find_place(const Mac& mac, Device& device, std::string_view order, uint64_t now,
                          Effects& out);
  void ask_from_place(const Mac& mac, Device& device, uint64_t now, Effects& out);
  void hear_in_place(const Header& header, Device& device, uint64_t now, Effects& out);
  void tell_place(const Mac& mac, const Place& place, const std::optional<Message>& heard,
                  Effects& out);
  static void use_wakes(Device& device, const Wakes& total, uint64_t now);
  Route route(const Header& header, const Mac& source) const;
  Result<void> use(Device& device, Incoming& incoming, uint64_t now, Effects& out);
  void follow_silence(Device& device, const Description& description, uint64_t now);
  void tell_presence(const Mac& mac, Device& device, bool home, Effects& out);
  void find_absent(uint64_t now, Effects& out);
  void tell_reachable(const Mac& mac, Device& device, Reachable reachable, Effects& out);
  void tell_heard(const Mac& mac, Device& device, Effects& out);
  // listens_since is from when the bridge could hear it.
  static bool is_silent(const Device& device, uint64_t listens_since, uint64_t now);
  void find_gone(uint64_t now, Effects& out);
  Result<void> push_parts(Device& device, const Entity& entity, const Part& whole,
                          std::optional<uint64_t> deadline);
  void join_parts(Device& device, Report& report);
  Result<void> describe(Device& device, const Packet& packet, uint64_t now, Effects& out);
  Result<void> answer(Device& device, const Packet& packet, const Mac& to, uint64_t now,
                      Effects& out);
  Result<void> send(PacketType type, const Key& key, uint32_t device_epoch, uint16_t desc_hash,
                    ByteView payload, const Mac& to, Effects& out);

  Result<void> command(const CommandTarget& target, std::string_view payload, uint64_t now,
                       Effects& out);
  // When a command is too old to act. A setting has no such time.
  static std::optional<uint64_t> command_deadline(const Description& description,
                                                  const Entity& entity, bool listening,
                                                  uint64_t now);
  Result<void> set_control(const Mac& mac, Device& device, const Entity& entity,
                           std::string_view command, const CommandQueue::Lifetime& life,
                           uint64_t now, Effects& out);
  void save_settings(const Mac& mac, Device& device, Effects& out);
  void forget(const Mac& mac, uint64_t now, Effects& out);
  static bool may_read(const Device& device, const std::string& path);
  void on_may_read(const Mac& mac, std::string_view text, uint64_t now, Effects& out);
  void tell_watched(const Header& header, Device& device, Effects& out);
  Result<void> on_time(std::string_view payload, uint64_t now);
  std::optional<std::string> time_at(uint64_t now) const;
  void announce(const Mac& mac, Device& device, uint64_t now, Effects& out);
  void remember(const Mac& mac, const Message& value, uint64_t now);
  bool waits_for_mqtt(const Recent& recent) const;
  void drop_recent(const Mac& mac);
  void drop_old_recent(uint64_t now);

  // How devices should reach the bridge, in bridge_connections.cpp
  void on_connections(std::string_view text);
  bool uses_long_range(const Mac& radio) const;
  bool should_answer(Device& device, const Header& header, const RadioInfo& radio, uint64_t now);
  void note_chosen_way(Device& device, const Header& header, const RadioInfo& radio, uint64_t now,
                       Effects& out);
  bool choice_failed(const Mac& mac, uint64_t now) const;
  // Where its packets should come from now. nullopt if any way will do.
  std::optional<Mac> chosen_radio(const Mac& mac, const Device& device, uint64_t now) const;

  // More than one bridge on a broker, in bridge_neighbors.cpp
  bool connected() const { return link_ != Link::Away && link_ != Link::Asking; }
  void ask_for_name(uint64_t now, Effects& out);
  void on_claim(std::string_view text, uint64_t now, Effects& out);
  void give_up_name(Effects& out);
  void start_work(uint64_t now, Effects& out);
  void settle(Effects& out);
  void tick_link(uint64_t now, Effects& out);
  void on_owner(const Mac& mac, std::string_view text, Effects& out);
  void come_back(const Mac& mac, Device& device, Effects& out);
  void own_device(const Mac& mac, Device& device, Effects& out);
  void leave_device(const Mac& mac, Device& device, Effects& out);
  void drop_copy(const Mac& mac, Effects& out);

  // A device that moves to another bridge, in bridge_moves.cpp
  void move(const Mac& mac, const Device& device, std::string_view order, uint64_t now,
            Effects& out);
  void on_move(std::string_view text, uint64_t now, Effects& out);
  void on_move_asked(const Mac& mac, const std::string& by, uint64_t now, Effects& out);
  void on_move_ready(std::string_view text, uint64_t now, Effects& out);
  void on_handover(const std::string& by, std::string_view text, uint64_t now, Effects& out);
  void take_device(const Handover& handover, uint32_t epoch, uint64_t now, Effects& out);
  void continue_move(uint64_t now, Effects& out);
  Result<std::string> handover_of(const Mac& mac, const Device& device) const;
  void end_move(const char* result, Effects& out);
  void device_left(const Mac& mac, const Device& device, uint32_t new_epoch, Effects& out);
  bool is_silent_for(const Key& key) const;
  bool expects_device(uint64_t now) const;
  bool hear_moved(const Mac& mac, ByteView frame, uint64_t now, Effects& out);
  bool has_room_for(size_t description) const;
  void say_what_shows(Device& device, const Header& header, const Result<void>& described,
                      uint64_t now, Effects& out);
  void save_device(const Mac& mac, const Device& device, Bytes description, Effects& out);
  void make_room(Effects& out);
  void send_nudge(Device& device, uint64_t now, Effects& out);
  bool nudge(const Device& device, uint64_t now, Effects& out);  // false if it can't
  bool nudge(const Device& device, const Mac& through, uint64_t now, Effects& out);

  void start_backup(Effects& out);
  void publish_backup(Effects& out);
  void read_backup(std::string_view text, Effects& out);

  // Links, in bridge_links.cpp
  void on_links(std::string_view text, Effects& out);
  void take_links(Effects& out);
  void settle_links(Effects& out);
  std::vector<ControlLink> control_links() const;
  void save_open_links(Effects& out) const;
  static bool is_from(const ControlLink& link, const Mac& mac, const Device& device,
                      const Entity& entity);
  void follow_links(const Mac& mac, Device& device, const Description& description,
                    const Report& report, uint64_t now, Effects& out);
  // Whether what a link has as its OnlyIf is true
  enum class Check : uint8_t {
    True,  // also if nobody knows, because a light that is on for nothing is better than none
    False,
    Gone,  // the bridge no longer has what the link looks at
  };
  Check check(const ControlLink& link, uint64_t now);
  void follow_value(RunningLink& running, const Entity& entity, const Value& value, Check checked,
                    uint64_t now, Effects& out);
  // Why a link sets something, which says for how long a device can be out of reach
  enum class Wanted { Now, WhileMet, Back };
  // As the last value says, or as this one does. nullopt if nobody knows.
  static std::optional<bool> says(const OnlyIf& only_if, const Device& device,
                                  const Entity& entity);
  static std::optional<bool> says(const OnlyIf& only_if, const Entity& entity, const Value& value);
  static void note_number(Device& device, uint8_t entity, std::optional<float> number);
  bool goes_on(const ControlLink& link) const;
  void begin(RunningLink& running, Wanted wanted, Check checked, uint64_t now, Effects& out);
  void end(RunningLink& running, uint64_t now, Effects& out);
  static void start_countdown(RunningLink& running, uint64_t now);
  void set_back(uint64_t now, Effects& out);
  void set_back(RunningLink& running, uint64_t now, Effects& out);
  bool still_sets_back(const RunningLink& running) const;
  bool is_open(const Mac& target, std::string_view control, std::string_view back) const;
  void close(RunningLink& running, Effects& out) const;
  bool ends_links(const Mac& target, const Entity& entity, std::string_view command) const;
  void end_links(const Mac& target, const Entity& entity, std::string_view command, Effects& out);
  static std::string_view turned_to(const Entity& entity, std::string_view command);
  static bool can_wait(const Entity& entity, std::string_view command);
  static CommandQueue::Lifetime back_lifetime(std::optional<uint64_t> usual, uint64_t now);
  void close_links(const Mac& target, std::string_view control, std::string_view back,
                   Effects& out);
  void restart_links(const Mac& mac, uint64_t now, Effects& out);
  void try_link(std::string_view line, uint64_t now, Effects& out);
  void tell_failure(const ControlLink& link, Error error, Effects& out) const;
  // For the page, which can't see what the bridge does by itself
  void tell_result(std::string_view result, std::string_view line, Effects& out) const;
  bool listens_now(const Mac& mac, uint64_t now) const;
  Result<void> control(const ControlLink& link, std::string_view command, Wanted wanted,
                       uint64_t now, Effects& out);
  bool changes_a_link(const Device& device, Incoming& incoming) const;
  KnownState known_state(const ControlLink& link) const;
  void ask_known_states(Effects& out);
  bool hear_known_state(std::string_view topic, std::string_view payload, Effects& out);
  void take_known_state(const ControlLink& link, const Mac& mac, std::string_view key,
                        std::string_view payload);
  static void note_state(Device& device, const Entity& entity, const Value& value);
  static void note_command(Device& device, const Entity& entity, const Value& value);
  static void drop_expired(Device& device, uint64_t now);
  static void note_cover(KnownState& known, const Value& value);
  static KnownState& said_state(Device& device, uint8_t entity);
  bool knows_enough(const ControlLink& link, const Mac& mac, const Entity& entity);
  bool is_linked(const Mac& mac) const;
  bool works_offline(const Device& device, Incoming& incoming) const;
  static bool can_wait(const Device& device, Incoming& incoming);

  // Updates, in bridge_updates.cpp
  Result<void> install(const Mac& mac, Device& device, uint64_t now, Effects& out);
  Result<void> use_fetch(Device& device, const Packet& packet, uint64_t now, Effects& out);
  bool may_fetch(const Mac& mac, const Device& device) const;
  // What answers a Fetch, without the ack. Empty if there is nothing to fetch.
  struct Data {
    std::vector<Block> blocks{};
    Rate rate = Rate::Mbit1;
    Rate relay_rate = Rate::Mbit1;  // for a relay to pass them on
  };
  Data blocks_for(const Packet& packet, const Mac& to);
  void start_rate(const Mac& to);
  Mac path_of(Device& device, const Packet& packet, const RadioInfo& radio, uint64_t now);
  std::optional<Mac> path_of_copy(Device& device, const Header& header, const RadioInfo& radio,
                                  uint64_t now);
  static Path& path_to(Device& device, const Mac& radio);
  void note_path(Device& device, const Header& header, const RadioInfo& radio, uint64_t now);
  static bool takes_long_frames(const Device& device, const Mac& mac, const Mac& to);
  void leave_slow_path(Device& device, uint64_t now);
  static bool is_better(const Path& a, const Path& b);
  void on_trouble(Device& device, uint32_t trouble, uint64_t now);
  void want_blocks(uint32_t first, Effects& out);
  void on_firmware(const FirmwareTopic& topic, std::string_view payload, Effects& out);
  void on_new_manifest(const std::string& product, Effects& out);
  void end_download(Effects& out);
  void end_update(const Mac& mac, Device& device, std::string note, Effects& out);
  void judge_update(const Mac& mac, Device& device, const Header& header, Effects& out);
  void publish_update(const Mac& mac, const Device& device, Effects& out);
  void follow_products(Effects& out);
  std::vector<std::string> firmware_topics() const;

  void open_pairing(uint64_t now, Effects& out);
  void close_pairing(Effects& out);
  void publish_status(Effects& out);
  std::string backup_text() const;
  const char* backup_state() const;
  void set_last_pairing(LastPairing last, Effects& out);

  BridgeId own_;
  bool may_rename_;

  // A device names the newest epoch that it knows, so a packet can't be older than the
  // epoch in it. That is how the bridge sees that somebody held a packet back.
  uint32_t epoch_;
  uint64_t epoch_since_;
  std::optional<uint64_t> last_epoch_since_;  // of epoch_ - 1, nullopt if it was another boot's
  uint32_t reserved_epoch_;  // the highest that is in flash
  // Another bridge may have the key of a device that this one still has, with an epoch up to this
  // one: this bridge gave it away, and never heard whether that worked. 0 if there is none.
  uint32_t given_epoch_ = 0;
  uint32_t oldest_epoch_;    // that a packet may name
  uint32_t half_epoch_;      // takes its place at the next step
  uint64_t half_since_;

  uint64_t booted_;
  SeqCounter seq_;
  uint8_t ways_ = 0;  // see can_send()
  std::function<size_t()> free_memory_;
  Link link_ = Link::Away;
  uint64_t asked_first_ = 0;  // on this connection
  uint64_t asked_last_ = 0;
  uint64_t works_since_ = 0;
  std::map<Mac, Device> devices_;
  // The keys of deleted devices, only to tell them. A restart drops them.
  std::map<Mac, Key> forgotten_;
  std::optional<Move> move_;
  std::optional<Expected> expected_;
  std::map<Mac, Moved> moved_;  // a restart drops them
  std::map<Mac, Choice> choices_;  // also for devices that aren't paired yet
  bool heard_choices_ = false;  // on this connection
  StateCache states_;
  uint64_t listens_since_ = 0;  // since the last connect
  std::optional<int64_t> epoch_ms_;  // the time when now_ms was 0
  std::optional<LocalTime> local_time_;
  std::vector<Recent> recent_;  // oldest first, one per topic
  std::vector<RunningLink> links_;
  // From the broker on this connection, until it is sure that they are for this bridge
  std::vector<std::string> asked_states_;  // topics whose first message says how a control is
  std::optional<std::vector<ControlLink>> heard_links_;

  // The products of the devices, with the newest firmware on the broker.
  std::map<std::string, std::optional<Manifest>> products_;
  std::optional<Download> download_;

  std::optional<uint64_t> permit_join_until_;
  std::optional<uint64_t> refusal_shown_at_;
  std::optional<Faint> faint_;
  std::optional<Candidate> candidate_;
  std::string code_;
  uint8_t code_answers_ = 0;  // since pairing opened. Each lets the other side try one code
  LastPairing last_pairing_;
  std::optional<BridgeLed> led_;  // none without an LED
  std::optional<bool> long_range_;  // none if the radio doesn't have it
  BridgeAntenna antenna_;
  bool has_temperature_ = false;

  std::optional<BackupKey> backup_key_;
  bool may_restore_ = false;
  std::optional<Error> backup_error_;  // why the backup on the broker can't be used
  std::string unreadable_backup_;      // that backup, for whoever has its key
};

}  // namespace e2m
