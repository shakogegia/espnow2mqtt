#pragma once

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <utility>
#include <variant>

#include "espnow2mqtt/toolchain.h"

namespace e2m {

enum class Error : uint8_t {
  Truncated,
  TrailingBytes,
  TooLarge,
  BadString,
  BadMagic,
  BadVersion,
  UnknownType,
  WrongFraming,
  AuthFailed,
  CryptoFailed,
  UnknownKind,
  BadKey,
  DuplicateId,
  DuplicateKey,
  MissingOptions,
  MissingRange,
  UnknownTag,
  BadValue,
  BadPart,
  HashMismatch,
  UnknownEntity,
  WrongDirection,
  UnknownDevice,
  Unsupported,
  Replayed,
  OutOfCounters,
  BadPath,
  BadAction,
  ReservedKey,
  OtherEpoch,
  Offline,
  JustBooted,
  PairingClosed,
  PairingBusy,
  TooFarAway,
  TooManyDevices,
  NotPaired,
  QueueFull,
  NoSavedState,
  NotStarted,
  BadAttribute,
  AlreadyPaired,
  NeedsCode,
  HasNoCode,
  TooOldForCode,
  TooManyTries,
  NoMemory,
  NoBackupKey,
  NoAnswer,
  Updating,
  Busy,
  UnreadableBackup,
};

inline const char* error_name(Error error) {
  constexpr const char* kNames[] = {
      "Truncated",      "TrailingBytes", "TooLarge",     "BadString",
      "BadMagic",       "BadVersion",    "UnknownType",  "WrongFraming",
      "AuthFailed",     "CryptoFailed",  "UnknownKind",
      "BadKey",         "DuplicateId",   "DuplicateKey", "MissingOptions",
      "MissingRange",   "UnknownTag",    "BadValue",     "BadPart",
      "HashMismatch",   "UnknownEntity", "WrongDirection", "UnknownDevice",
      "Unsupported",    "Replayed",      "OutOfCounters", "BadPath",
      "BadAction",      "ReservedKey",   "OtherEpoch",   "Offline",
      "JustBooted",     "PairingClosed", "PairingBusy",  "TooFarAway",
      "TooManyDevices", "NotPaired",     "QueueFull",    "NoSavedState",
      "NotStarted",     "BadAttribute", "AlreadyPaired",
      "NeedsCode",      "HasNoCode",     "TooOldForCode", "TooManyTries",
      "NoMemory",       "NoBackupKey",   "NoAnswer",     "Updating",
      "Busy",           "UnreadableBackup",
  };
  static_assert(std::size(kNames) == static_cast<size_t>(Error::UnreadableBackup) + 1);
  return kNames[static_cast<size_t>(error)];
}

// What an error means to a person who sets up a device. The rest are faults in a
// packet, for which the name has to do.
inline const char* error_text(Error error) {
  switch (error) {
    case Error::TooLarge:
      return "it is too large";
    case Error::BadString:
      return "a text is longer than 63 bytes";
    case Error::BadVersion:
      return "it has another version of espnow2mqtt than the bridge, update both";
    case Error::AuthFailed:
      return "it was made with another key, so pair the device again";
    case Error::CryptoFailed:
      return "the encryption failed";
    case Error::BadKey:
      return "a key needs 1 to 32 characters from a-z, 0-9 and _";
    case Error::DuplicateId:
      return "two entities have the same id";
    case Error::DuplicateKey:
      return "two entities have the same key";
    case Error::MissingOptions:
      return "an event, a select, an effect, a mode or a preset needs options, and a thermostat needs modes";
    case Error::MissingRange:
      return "a number, a color temperature, a fan's speed, a target temperature or a radio needs a range that makes sense";
    case Error::BadValue:
      return "the value does not fit the entity";
    case Error::UnknownEntity:
      return "there is no such entity";
    case Error::UnknownDevice:
      return "the device is not paired with this bridge";
    case Error::UnknownKind:
      return "it has a kind of entity that this version of the bridge doesn't know, update the bridge";
    case Error::BadAttribute:
      return "it has an attribute, a mode or an option that this kind of entity can't have";
    case Error::BadPath:
      return "an entity must look like light.desk, or light.desk#brightness to watch an attribute";
    case Error::BadAction:
      return "an action must look like light.turn_on";
    case Error::ReservedKey:
      return "a key can't start with e2m_";
    case Error::OtherEpoch:
      return "the device has to prove that it is not an old frame, and sends it again";
    case Error::Offline:
      return "MQTT is not connected";
    case Error::JustBooted:
      return "the bridge started less than 3 seconds ago";
    case Error::PairingClosed:
      return "a device wants to pair, but \"Pair new devices\" is off";
    case Error::PairingBusy:
      return "another device is pairing";
    case Error::AlreadyPaired:
      return "it is already paired, press its Forget device button first";
    case Error::NeedsCode:
      return "it has a pairing code, enter that first";
    case Error::HasNoCode:
      return "it has no pairing code, start again without one";
    case Error::TooOldForCode:
      return "it has no pairing code, or its espnow2mqtt is too old for one, so update it first";
    case Error::TooManyTries:
      return "too many tries with a wrong code, start again";
    case Error::TooFarAway:
      return "too far away, hold it within a meter of the bridge";
    case Error::TooManyDevices:
      return "the bridge is full, forget another device first";
    case Error::NoMemory:
      return "the bridge has too little free memory left for it, use another bridge";
    case Error::NoBackupKey:
      return "the bridge has no backup key";
    case Error::NoAnswer:
      return "the other bridge doesn't answer";
    case Error::Updating:
      return "the device gets its new firmware now";
    case Error::Busy:
      return "a device is moving to another bridge";
    case Error::NotPaired:
      return "the device is not paired yet";
    case Error::QueueFull:
      return "too many events are waiting";
    case Error::NotStarted:
      return "the device has not started, call begin() first";
    default:
      return error_name(error);
  }
}

template <class T>
class [[nodiscard]] Result {
 public:
  // Not by value, because a large one would then be on the stack once more.
  Result(T&& value) : value_(std::move(value)) {}
  Result(const T& value) : value_(value) {}
  Result(Error error) : value_(error) {}

  bool ok() const { return value_.index() == 0; }
  explicit operator bool() const { return ok(); }

  T& value() & { return *std::get_if<0>(&value_); }
  const T& value() const& { return *std::get_if<0>(&value_); }
  T&& value() && { return std::move(*std::get_if<0>(&value_)); }
  T& operator*() & { return value(); }
  const T& operator*() const& { return value(); }
  T&& operator*() && { return std::move(*this).value(); }
  T* operator->() { return &value(); }
  const T* operator->() const { return &value(); }

  Error error() const { return *std::get_if<1>(&value_); }

 private:
  std::variant<T, Error> value_;
};

template <>
class [[nodiscard]] Result<void> {
 public:
  Result() = default;
  Result(Error error) : error_(error) {}

  bool ok() const { return !error_; }
  explicit operator bool() const { return ok(); }
  Error error() const { return *error_; }

 private:
  std::optional<Error> error_;
};

}  // namespace e2m
