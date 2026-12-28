#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "espnow2mqtt/error.h"

namespace e2m {

// What an Action gets from Home Assistant: a JSON object with a value for each name, such as
// {"line": "Hello", "seconds": 5}. A value is true, false, a number or a text.
struct ActionValue {
  std::string name;
  std::variant<bool, double, std::string> value;
};

inline constexpr size_t kMaxActionValues = 16;

class ActionValues {
 public:
  ActionValues() = default;
  explicit ActionValues(std::vector<ActionValue> values) : values_(std::move(values)) {}

  const std::vector<ActionValue>& all() const { return values_; }

  // Nothing if the name is missing or its value is of another kind.
  std::optional<bool> flag(std::string_view name) const;
  std::optional<double> number(std::string_view name) const;
  // Nothing as well if the number has a fraction or is too large.
  std::optional<int32_t> whole_number(std::string_view name) const;
  std::optional<std::string> text(std::string_view name) const;

 private:
  const ActionValue* find(std::string_view name) const;

  std::vector<ActionValue> values_;
};

// An Action names its values in the options of its entity, each with its type behind a colon:
// "line:string", "seconds:int", "bright:bool" or "volume:float". The name has letters from a to z, digits and _.
bool is_action_variable(std::string_view option);

// BadValue unless each of these variables has a value of its type, and no other value is there.
// An int is a whole number that fits 32 bits. Without variables, any values pass.
Result<void> check_action_values(const std::vector<std::string>& variables, const ActionValues& values);

// BadValue for anything else than such an object: a list, an object inside, null, a name
// twice or more than kMaxActionValues values. The bridge checks it before the device gets it.
Result<ActionValues> parse_action_values(std::string_view json);

}  // namespace e2m
