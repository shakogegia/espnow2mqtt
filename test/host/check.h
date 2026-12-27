#pragma once

#include <string>
#include <type_traits>
#include <vector>

#include "espnow2mqtt/bytes.h"

namespace check {

struct Case {
  const char* name;
  void (*run)();
};

std::vector<Case>& cases();
void fail(const char* file, int line, const std::string& what);
int failures();  // of the test that runs

e2m::Bytes hex(const char* text);
e2m::Bytes text(std::string_view s);

std::string show(const e2m::Bytes& bytes);
std::string show(const std::string& s);
std::string show(e2m::Error error);
std::string show(float value);
template <class T, class = std::enable_if_t<std::is_integral_v<T> || std::is_enum_v<T>>>
std::string show(T value) {
  return std::to_string(static_cast<long long>(value));
}

}  // namespace check

#define TEST(name)                                                                   \
  static void name();                                                                \
  [[maybe_unused]] static const bool name##_registered =                             \
      (check::cases().push_back({#name, name}), true);                               \
  static void name()

#define CHECK(...)                                                \
  do {                                                            \
    if (!(__VA_ARGS__)) check::fail(__FILE__, __LINE__, #__VA_ARGS__); \
  } while (0)

#define REQUIRE(...)                                                   \
  do {                                                                 \
    if (!(__VA_ARGS__)) {                                              \
      check::fail(__FILE__, __LINE__, #__VA_ARGS__);                   \
      return;                                                          \
    }                                                                  \
  } while (0)

#define CHECK_EQ(actual, expected)                                                     \
  do {                                                                                 \
    const auto& a_ = (actual);                                                         \
    const auto& e_ = (expected);                                                       \
    if (!(a_ == e_))                                                                   \
      check::fail(__FILE__, __LINE__,                                                  \
                  std::string(#actual) + "\n    got      " + check::show(a_) +         \
                      "\n    expected " + check::show(e_));                           \
  } while (0)

#define REQUIRE_OK(result)                                                             \
  do {                                                                                 \
    if (!(result).ok()) {                                                              \
      check::fail(__FILE__, __LINE__,                                                  \
                  std::string(#result) + " failed with " + check::show((result).error())); \
      return;                                                                          \
    }                                                                                  \
  } while (0)

#define CHECK_ERROR(result, expected)                                                  \
  do {                                                                                 \
    const auto& r_ = (result);                                                         \
    if (r_.ok())                                                                       \
      check::fail(__FILE__, __LINE__,                                                  \
                  std::string(#result) + " succeeded, expected " + check::show(expected)); \
    else if (r_.error() != (expected))                                                 \
      check::fail(__FILE__, __LINE__,                                                  \
                  std::string(#result) + " failed with " + check::show(r_.error()) +   \
                      ", expected " + check::show(expected));                          \
  } while (0)
