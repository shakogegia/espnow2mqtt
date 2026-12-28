#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "espnow2mqtt/crypto.h"
#include "espnow2mqtt/description.h"
#include "espnow2mqtt/error.h"
#include "espnow2mqtt/firmware.h"
#include "espnow2mqtt/pairing.h"
#include "espnow2mqtt/payloads.h"
#include "espnow2mqtt/protocol.h"
#include "espnow2mqtt/relay.h"
#include "espnow2mqtt/replay.h"

namespace e2m {

constexpr size_t kMaxQueuedEvents = 16;
constexpr uint32_t kPairingMs = 60 * 1000;
constexpr uint32_t kHelloGapMs = 50 * 1000;  // of a listening device, at most

struct DeviceConfig {
  Mac mac;
  Description description;
  std::string pairing_code;  // the user types the same one into Home Assistant; empty for none
  bool listening = false;    // the radio stays on, so the bridge can reach the device any time
  // Whose firmware it takes. Its own is in the description. Without a key, it takes none.
  std::optional<SigningKey> update_key{};
  bool relay = false;  // pass on the frames of others. Only with listening
  // The caller does what DeviceEffects::low_power says. Some boards can only be heard then.
  bool can_lower_power = false;
  // Frames that arrive while the caller stores a part of a firmware reach the session later.
  // Without it, the session never asks for more before a part is stored.
  bool hears_while_storing = true;
  bool takes_long_frames = false;  // up to kMaxLongFrame
  // The radio also sends and hears in Espressif's Long Range mode, and the device prefers that.
  bool long_range = false;
  // Why the chip started, for a session that doesn't follow a deep sleep. The bridge hears it once.
  StartReason start = StartReason::None;
};

// Lines of the log that wait for the bridge. The oldest one makes room.
constexpr size_t kMaxLogLines = 4;
// Lines that the bridge has, which the device remembers so that it doesn't say them again. One
// that sleeps has little memory for them.
constexpr size_t kToldLines = 3;
constexpr size_t kToldLinesAwake = 16;
constexpr uint64_t kSameLineMs = 60 * 60000;
// With a live log, more lines wait, and a Hello takes them this often
constexpr size_t kMaxLiveLines = 16;
constexpr uint64_t kLiveLogGapMs = 250;

// What the device keeps in flash. All zero on a new device. Store it as one
// blob, and commit it before anything else in the same DeviceEffects.
struct DeviceFlash {
  uint32_t epoch = 0;
  Seq applied;  // the last batch of commands
  Key key{};
  Mac bridge{};
  uint8_t paired = 0;
  uint8_t channel = 0;  // the bridge's last one, 0 if unknown
};

// Every firmware that is out there takes a DeviceFlash of another size for a new device: the
// ESP32 by the size of its blob, the ESP8266 by the mark of its record, and ESPHome by its
// preference. A field more would unpair each device with its next update, and once more when
// an update fails and the old firmware comes back. So keep what is new in a record of its own.
static_assert(sizeof(DeviceFlash) == 36, "a paired device would have to pair again");

// For a port that has moved the DeviceFlash to another place, and still finds one in the
// old place: whether that is the one to go on with. `moved` is what the new place has, if
// anything.
//
// An older version of the firmware may have run since, and it writes to the old place. So
// that one counts after a new pairing, and with a later epoch.
inline bool old_flash_counts(const DeviceFlash& old, const DeviceFlash* moved) {
  if (moved == nullptr) return true;
  if (!old.paired) return false;
  const bool same = moved->paired && moved->key.bytes == old.key.bytes;
  return !same || old.epoch > moved->epoch;
}

// What the device keeps in RTC memory during deep sleep.
struct DeviceRtc {
  uint32_t check = 0;
  uint32_t counter = 0;
  uint32_t bridge_epoch = 0;
  DeviceFlash flash;
  uint8_t failed_searches = 0;
  uint8_t searches_to_skip = 0;
  uint8_t relayed = 0;  // the last answer came through a relay
  uint8_t low_power_wins = 0;
  uint8_t late_sleeps = 0;  // in a row, each with values that didn't arrive
  uint8_t relay_first = 0;  // see DeviceSession::learn_way()
  uint8_t untold_wakes = 0;  // see DeviceSession::has_news()
  uint8_t tell_after = 0;
  uint32_t wakes = 0;
  uint32_t awake_ms = 0;
  uint8_t failed_starts = 0;  // see failed_start()
  uint8_t start = 0;  // a StartReason that the bridge hasn't heard yet
  uint16_t told_lines[kToldLines] = {};  // see DeviceSession::add_log(). 0 is none
  uint8_t normal_answers = 0;  // see DeviceSession::learn_mode()
  uint8_t unused[3] = {};
};

// What a device that sleeps keeps while it waits after a start that failed, because its
// flash or its radio didn't work: how many of them there were in a row, and no session.
DeviceRtc failed_start(uint8_t count);
// That count, or 0 for anything else.
uint8_t failed_starts(const DeviceRtc& rtc);

enum class Notice : uint8_t {
  // The bridge did not answer. Queued events and calls are dropped, and the
  // ones already sent may or may not have arrived. Queued values stay.
  GaveUp,
  Paired,
  PairingFailed,
  WrongPairingCode,
  // Someone pressed "Forget device". The key is gone, and the device is like a new one.
  Forgotten,
};

struct StateValue {
  std::string path;
  std::optional<std::string> value;  // nullopt if Home Assistant published none
};

// The next piece of a new firmware. Write it, in the order in which they come.
struct FirmwarePart {
  uint32_t offset = 0;
  uint32_t size = 0;  // of the whole firmware
  Bytes data;
  bool last = false;  // the whole firmware was authentic, so let the chip start it from now on
};

// What the caller must do, in the order of the members.
struct DeviceEffects {
  // If this can't be committed to flash, do nothing else and restart. It is
  // what keeps nonces and commands from repeating after a power loss.
  std::optional<DeviceFlash> save;
  std::vector<ReportItem> commands;  // set these controls
  std::vector<StateValue> states;
  std::optional<Frame> pass_on;    // of another device, on the channel where it came
  std::optional<uint8_t> channel;  // switch the radio before sending
  // From now on, send with low or with full power. A radio that starts has full power.
  std::optional<bool> low_power;
  std::optional<Frame> send;
  std::optional<Notice> notice;
  std::optional<FirmwarePart> firmware;  // then call part_stored() or update_failed()
  bool restart = false;                  // with the new firmware
  // The bridge has started again or is another one. Values that the last one had confirmed
  // may never have reached MQTT, so report all of them again.
  bool new_bridge = false;
};

// A device's side of the protocol, without radio, flash or a clock. The inputs
// only queue. tick() and receive() say what to do. now_ms is the time in
// milliseconds of a clock that doesn't go back while the session lives.
class DeviceSession {
 public:
  // After every reset except a wake from deep sleep. Raises the epoch. The
  // first tick() only asks to save it, and the session uses it from the next
  // call on.
  static Result<DeviceSession> boot(const DeviceConfig& config, const DeviceFlash& flash);

  // After deep sleep. Clears rtc, so that a crash from here on leads to
  // boot() and never back to a counter that was used. Fails with NoSavedState
  // if rtc does not hold what sleep() returned: call boot() then.
  static Result<DeviceSession> wake(const DeviceConfig& config, DeviceRtc& rtc);

  // Ends the session. Keep the result in RTC memory and go to sleep. What is
  // still queued is lost, so wait for idle(). awake_ms is the time since the chip
  // started, or 0 if that isn't known.
  DeviceRtc sleep(uint32_t awake_ms = 0);

  // With values that didn't arrive, a device should sleep no longer than this. It is a minute
  // at first, and twice as long after each sleep that they led to.
  std::optional<uint32_t> late_after_ms() const;

  // Nothing to do until the next input. A device that isn't listening can
  // sleep. Also true after GaveUp.
  bool idle() const;

  bool paired() const { return flash_.paired != 0; }

  // Looks for a bridge that permits joining, for at most kPairingMs. The old
  // pairing stays until the bridge has used the new one.
  Result<void> start_pairing();

  // The newest value of an entity replaces one that is still queued.
  Result<void> set_value(uint8_t entity_id, Value value);
  // The option is an index into the entity's options. Events never merge.
  Result<void> add_event(uint8_t entity_id, uint8_t option);
  // The same for a Tag, with the id of the tag.
  Result<void> add_scan(uint8_t entity_id, std::string tag);
  // The same for an InfraredReceiver, with 1 to kMaxContent bytes.
  Result<void> add_content(uint8_t entity_id, ByteView content);
  Result<void> add_call(Call call);
  // A warning or an error for the owner, who reads it in Home Assistant without a cable to the
  // device. At most kMaxLogText bytes, and the rest is cut off. It leaves with the next Hello.
  // A device that sleeps sends one Hello per wake for such lines. Nobody gets a line again that
  // the bridge got within the last hour, or in the wake before this one.
  void add_log(LogLevel level, std::string_view text, uint64_t now);
  // While it is on, a device that listens sends every line of add_log() as it is, also the ones
  // that are less bad than a warning, with a Hello a few times a second. Not during an update.
  void set_live_log(bool on);
  bool live_log() const { return live_log_; }
  // For a Picture, with a whole JPEG file of up to kMaxPicture bytes. It goes piece by
  // piece, after everything else, and is lost when the bridge doesn't answer. Fails with
  // QueueFull while the last one is on its way.
  Result<void> send_picture(uint8_t entity_id, std::shared_ptr<const uint8_t> data, size_t size);
  bool sending_picture() const { return picture_.has_value(); }

  // Asks for Home Assistant states. They arrive in DeviceEffects::states. A
  // listening device also gets later changes, until the next watch().
  Result<void> watch(const std::vector<std::string>& paths);

  // Asks for commands. Not needed around a Report, whose answer says if there
  // are any, nor on a listening device.
  void poll();

  // The answers to DeviceEffects::firmware.
  void part_stored(uint32_t took_ms = 0);
  void update_failed(UpdateProblem problem);
  bool updating() const { return update_ != nullptr; }

  // True once a bridge has answered with the device's key.
  bool reached_bridge() const { return reached_bridge_; }

  // The same, until the bridge doesn't answer any more. It can answer without MQTT.
  bool connected() const { return connected_; }

  // True while the bridge hears the device better at low power than at full power.
  bool prefers_low_power() const;

  // True if this device has Long Range mode and the bridge answered in it, or hasn't answered yet.
  bool uses_long_range() const { return config_.long_range && normal_answers_ == 0; }

  // from is the MAC address of the radio that sent the frame, and rssi its signal in dBm,
  // if the chip measures it.
  DeviceEffects receive(ByteView frame, const Mac& from, uint64_t now_ms,
                        std::optional<int8_t> rssi = std::nullopt);
  DeviceEffects tick(uint64_t now_ms);

 private:
  using Outgoing = std::variant<ReportItem, Call>;

  // The one packet that waits for its answer. Resends differ only in the tries.
  struct Request {
    PacketType type;
    uint32_t counter;
    Bytes frame;
    uint64_t first_sent;
    uint64_t next_send;
    size_t sends = 0;
    size_t items = 0;                // how many of outbox_ are in it
    std::vector<std::string> asked;  // the paths in a Hello
    bool answered = false;           // but more Blocks of the answer are on their way
    bool tells_start = false;        // a Hello with the reason for the start
    size_t lines = 0;                // how many of lines_ are in a Hello
  };

  struct Attempt {
    uint8_t channel;
    uint32_t wait_ms;
    bool low_power;
    bool long_range;
  };

  struct Watched {
    std::string path;
    bool answered = false;  // in this round of Hellos
    bool settled = false;   // in any round
  };

  struct Link {
    Key key;
    Mac bridge;
  };

  struct Pairing {
    std::optional<KeyPair> keys;       // for PairReq
    Bytes frame;                       // the PairReq
    std::optional<KeyPair> code_keys;  // for CodePairReq, if the device has a code
    SessionId session{};
    Bytes code_frame;  // the CodePairReq
    uint64_t deadline = 0;
    uint64_t next_send = 0;
    size_t sends = 0;
    size_t wrong_codes = 0;
    std::optional<Link> trial;  // derived, but the bridge has not used it yet
  };

  // A firmware on its way into the flash.
  struct Update {
    std::optional<Manifest> manifest;  // authentic and newer
    uint32_t received = 0;
    Bytes gathered;                    // the last part of that, which the caller doesn't have yet
    Sha256 hash;
    uint64_t ask_at = 0;
    std::optional<uint64_t> waits_since;  // for a block that the bridge doesn't have yet
    std::optional<Fetch> result;          // to tell the bridge
    Fetch asked;                          // the last one
    uint8_t max_chunks = 1;               // that the bridge can send for one Fetch
    uint8_t chunks = 1;                   // that get through, see on_chunks()
    uint8_t whole_answers = 0;            // in a row
    uint8_t offered = 0;                  // ways that the bridge and this device can use
    uint8_t ways = 0;                     // those that get through
    bool relays_can = false;              // the bridge can use them through a relay
    uint8_t trouble = 0;                  // with them, see on_faster_answer()
    uint16_t whole_since = 0;             // answers since the device gave up one of them
    uint16_t answers_to_retry = 0;
    std::map<uint32_t, Bytes> later;      // by offset, after one that is missing
    uint32_t first_ask = 0;               // counter of the first Fetch for data
    uint8_t came = 0;                     // Blocks of this answer
    bool last_came = false;               // of this answer
    uint64_t came_at = 0;                 // the last Block, or when the last Fetch went out
    uint32_t pace_ms = 0;                 // see note_pace()
    bool storing = false;                 // no Fetch until the caller has stored a part
    DownloadReport report;
    bool told = false;
  };

  struct Picture {
    std::shared_ptr<const uint8_t> data;
    Piece next;  // without its data
  };

  DeviceSession(const DeviceConfig& config, Bytes description, const DeviceFlash& flash, Seq next);
  static Result<Bytes> check(const DeviceConfig& config);

  std::optional<Link> link() const;
  void start(uint64_t now, DeviceEffects& out);
  void start_describe(uint64_t now, DeviceEffects& out);
  void start_outbox(uint64_t now, DeviceEffects& out);
  void start_hello(uint64_t now, DeviceEffects& out);
  bool only_measurements() const;
  bool wants_hello(uint64_t now) const;
  bool has_news() const;
  bool has_wakes_to_tell() const;
  bool has_lines_to_tell() const;
  void drop_line(size_t index);
  void lines_told(size_t count, uint64_t now);
  void start_picture(uint64_t now, DeviceEffects& out);
  void start_fetch(uint64_t now, DeviceEffects& out);
  void begin(PacketType type, ByteView payload, uint64_t now, DeviceEffects& out);
  std::optional<Attempt> attempt(size_t sends) const;
  void transmit(uint64_t now, DeviceEffects& out);
  void tune(uint8_t channel, bool low_power, DeviceEffects& out);
  void compare_powers();
  void learn_way();
  void learn_mode(bool long_range);
  bool starts_with_broadcast() const;
  void be_forgotten(DeviceEffects& out);
  void stop_update();
  void continue_update();
  uint32_t spread(uint64_t now, uint32_t most) const;
  void give_up(uint64_t now, DeviceEffects& out);
  void release();

  void on_answer(const Packet& packet, const Mac& sender, uint64_t now, DeviceEffects& out);
  void on_hello_answer(const Packet& packet, uint64_t now, DeviceEffects& out);
  void on_states(const std::vector<std::optional<std::string>>& values, uint64_t now,
                 DeviceEffects& out);
  void on_fetch_answer(const Packet& packet, uint64_t now, DeviceEffects& out);
  void on_late_block(const Packet& packet, uint32_t in_reply_to, uint64_t now, DeviceEffects& out);
  std::optional<UpdateProblem> take_block(Block block);
  uint32_t asked_until() const;
  void note_pace(uint64_t now);
  uint32_t wait_for_chunk() const;
  void on_chunks(bool all_came);
  void on_faster_answer(bool all_came);
  void retry_faster();
  bool can_be_faster() const;
  void restart_ways();
  std::optional<UpdateProblem> on_manifest(ByteView encoded);
  std::optional<UpdateProblem> on_firmware(ByteView data);
  void store_gathered(DeviceEffects& out);
  Result<void> make_pairing_keys(bool with_code);
  Result<void> make_pairing_frame(bool with_code);
  void on_pair_resp(ByteView frame);
  void on_code_pair_resp(ByteView frame);
  void on_wrong_code();
  void try_key(const Link& link);
  void seek_bridge(uint64_t now, DeviceEffects& out);

  Result<void> add_moment(ReportItem item);
  bool is_event(const Outgoing& item) const;
  Result<void> queue_event(Outgoing item);
  Result<void> check_room(size_t events) const;
  bool save_epoch(DeviceEffects& out);
  void save_in(DeviceEffects& out);
  bool is_new_bridge(uint64_t now) const;

  DeviceConfig config_;
  Bytes description_;
  DeviceFlash flash_;
  bool unsaved_ = false;
  bool ended_ = false;

  SeqCounter seq_;
  uint32_t bridge_epoch_ = 0;
  struct Confirmed {
    uint32_t epoch;
    uint64_t at;
  };
  std::optional<Confirmed> confirmed_;  // the last packet that the bridge has used
  bool relayed_ = false;       // the last answer came through a relay
  uint8_t relay_first_ = 0;    // for so many more answers of the bridge itself, see learn_way()
  uint8_t normal_answers_ = 0;  // since the last one in Long Range mode, see learn_mode()
  bool wants_signals_ = false;  // what the last answer said
  bool takes_extras_ = false;
  uint8_t radio_channel_ = 0;  // 0 until the first tune()
  bool radio_low_ = false;
  uint8_t low_power_wins_ = 0;  // packets that needed low power, see compare_powers()
  std::optional<Request> request_;
  uint8_t unused_answers_ = 0;  // in a row, each asked to send again

  std::vector<Outgoing> outbox_;
  std::optional<uint64_t> reported_at_;
  bool resting_ = false;  // has only measurements, and the last report was a moment ago
  std::optional<Picture> picture_;
  std::optional<size_t> next_part_;  // of the description
  std::optional<Seq> confirm_;
  PartAssembler parts_;
  bool hello_due_ = false;
  bool nudged_ = false;
  bool hello_was_last_ = true;
  std::optional<uint64_t> heard_at_;  // the bridge, by its last answer
  std::optional<uint64_t> last_hello_;
  uint32_t hello_gap_ms_ = kHelloGapMs;
  std::vector<Watched> watched_;
  uint64_t ask_at_ = 0;
  std::optional<uint64_t> unknown_after_;  // from then on, unknown is an answer

  bool stalled_ = false;  // gave up, and nothing new to do since
  uint64_t resume_at_ = 0;
  uint8_t failed_searches_ = 0;
  uint8_t late_sleeps_ = 0;
  bool woke_ = false;  // from deep sleep, and not from a reset
  Wakes wakes_;        // before this one
  uint8_t untold_wakes_ = 0;
  uint8_t tell_after_ = 1;
  StartReason start_ = StartReason::None;  // until the bridge has heard it
  struct ToldLine {
    uint16_t hash = 0;
    uint64_t at = 0;
    bool seen = false;  // in this session, so a device that sleeps remembers it for the next one
  };
  std::vector<LogLine> lines_;         // until the bridge has them
  std::vector<ToldLine> told_lines_;   // the newest one is last
  bool lines_sent_ = false;            // a device that sleeps sends one Hello for them per wake
  bool asked_for_lines_ = false;       // and asks for it once
  bool live_log_ = false;
  uint32_t left_out_ = 0;              // lines of a live log that had no room
  uint8_t searches_to_skip_ = 0;

  std::optional<Pairing> pairing_;
  std::unique_ptr<Update> update_;  // large, and rarely there
  std::unique_ptr<Update> unfinished_;  // when the connection got lost, see continue_update()
  bool reached_bridge_ = false;
  bool connected_ = false;
  std::unique_ptr<Relay> relay_;  // only if config_.relay, because it is large
};

}  // namespace e2m
