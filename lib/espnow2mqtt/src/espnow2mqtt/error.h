#pragma once

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <utility>
#include <variant>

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
  UnknownField,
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
};

inline const char* error_name(Error error) {
  constexpr const char* kNames[] = {
      "Truncated",      "TrailingBytes", "TooLarge",     "BadString",
      "BadMagic",       "BadVersion",    "UnknownType",  "WrongFraming",
      "AuthFailed",     "CryptoFailed",  "UnknownKind",  "UnknownField",
      "BadKey",         "DuplicateId",   "DuplicateKey", "MissingOptions",
      "MissingRange",   "UnknownTag",    "BadValue",     "BadPart",
      "HashMismatch",   "UnknownEntity", "WrongDirection", "UnknownDevice",
      "Unsupported",    "Replayed",      "OutOfCounters", "BadPath",
      "BadAction",      "ReservedKey",   "OtherEpoch",   "Offline",
      "JustBooted",     "PairingClosed", "PairingBusy",  "TooFarAway",
      "TooManyDevices", "NotPaired",     "QueueFull",    "NoSavedState",
      "NotStarted",
  };
  static_assert(std::size(kNames) == static_cast<size_t>(Error::NotStarted) + 1);
  return kNames[static_cast<size_t>(error)];
}

template <class T>
class [[nodiscard]] Result {
 public:
  Result(T value) : value_(std::move(value)) {}
  Result(Error error) : value_(error) {}

  bool ok() const { return value_.index() == 0; }
  explicit operator bool() const { return ok(); }

  T& value() & { return *std::get_if<0>(&value_); }
  const T& value() const& { return *std::get_if<0>(&value_); }
  T&& value() && { return std::move(*std::get_if<0>(&value_)); }
  T& operator*() & { return value(); }
  const T& operator*() const& { return value(); }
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
