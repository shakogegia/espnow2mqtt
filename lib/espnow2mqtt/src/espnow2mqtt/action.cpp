#include "espnow2mqtt/action.h"

#include <cmath>
#include <cstdlib>

namespace e2m {

namespace {

class JsonReader {
 public:
  explicit JsonReader(std::string_view text) : text_(text) {}

  void skip_space() {
    while (at_ < text_.size() && (peek() == ' ' || peek() == '\t' || peek() == '\n' || peek() == '\r')) ++at_;
  }

  bool take(char c) {
    skip_space();
    if (at_ >= text_.size() || peek() != c) return false;
    ++at_;
    return true;
  }

  bool take(std::string_view word) {
    if (text_.substr(at_, word.size()) != word) return false;
    at_ += word.size();
    return true;
  }

  bool at_end() {
    skip_space();
    return at_ == text_.size();
  }

  std::optional<std::string> string() {
    if (!take('"')) return std::nullopt;
    std::string out;
    while (at_ < text_.size()) {
      const char c = text_[at_++];
      if (c == '"') return out;
      if (static_cast<unsigned char>(c) < 0x20) return std::nullopt;
      if (c != '\\') {
        out += c;
        continue;
      }
      if (at_ >= text_.size()) return std::nullopt;
      switch (text_[at_++]) {
        case '"': out += '"'; break;
        case '\\': out += '\\'; break;
        case '/': out += '/'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        case 'u': {
          std::optional<uint32_t> code = code_point();
          if (!code) return std::nullopt;
          append_utf8(out, *code);
          break;
        }
        default: return std::nullopt;
      }
    }
    return std::nullopt;
  }

  std::optional<double> number() {
    skip_space();
    const size_t from = at_;
    if (at_ < text_.size() && peek() == '-') ++at_;
    if (!digits()) return std::nullopt;
    // JSON has no 007
    if (text_[from + (text_[from] == '-')] == '0' && at_ - from > 1u + (text_[from] == '-')) return std::nullopt;
    if (at_ < text_.size() && peek() == '.') {
      ++at_;
      if (!digits()) return std::nullopt;
    }
    if (at_ < text_.size() && (peek() == 'e' || peek() == 'E')) {
      ++at_;
      if (at_ < text_.size() && (peek() == '+' || peek() == '-')) ++at_;
      if (!digits()) return std::nullopt;
    }
    const std::string copy(text_.substr(from, at_ - from));  // strtod wants an end
    const double value = std::strtod(copy.c_str(), nullptr);
    if (!std::isfinite(value)) return std::nullopt;
    return value;
  }

  char next() {
    skip_space();
    return at_ < text_.size() ? peek() : '\0';
  }

 private:
  char peek() const { return text_[at_]; }

  bool digits() {
    const size_t from = at_;
    while (at_ < text_.size() && peek() >= '0' && peek() <= '9') ++at_;
    return at_ > from;
  }

  std::optional<uint32_t> hex4() {
    if (text_.size() - at_ < 4) return std::nullopt;
    uint32_t value = 0;
    for (int i = 0; i < 4; ++i) {
      const char c = text_[at_++];
      uint32_t digit;
      if (c >= '0' && c <= '9') {
        digit = static_cast<uint32_t>(c - '0');
      } else if (c >= 'a' && c <= 'f') {
        digit = static_cast<uint32_t>(c - 'a' + 10);
      } else if (c >= 'A' && c <= 'F') {
        digit = static_cast<uint32_t>(c - 'A' + 10);
      } else {
        return std::nullopt;
      }
      value = value * 16 + digit;
    }
    return value;
  }

  // What follows \u, with the second half of a pair if it is one
  std::optional<uint32_t> code_point() {
    std::optional<uint32_t> first = hex4();
    if (!first || (*first >= 0xDC00 && *first <= 0xDFFF)) return std::nullopt;
    if (*first < 0xD800 || *first > 0xDBFF) return first;
    if (!take(std::string_view("\\u"))) return std::nullopt;
    std::optional<uint32_t> second = hex4();
    if (!second || *second < 0xDC00 || *second > 0xDFFF) return std::nullopt;
    return 0x10000 + ((*first - 0xD800) << 10) + (*second - 0xDC00);
  }

  static void append_utf8(std::string& out, uint32_t code) {
    if (code < 0x80) {
      out += static_cast<char>(code);
    } else if (code < 0x800) {
      out += static_cast<char>(0xC0 | (code >> 6));
      out += static_cast<char>(0x80 | (code & 0x3F));
    } else if (code < 0x10000) {
      out += static_cast<char>(0xE0 | (code >> 12));
      out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (code & 0x3F));
    } else {
      out += static_cast<char>(0xF0 | (code >> 18));
      out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
      out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (code & 0x3F));
    }
  }

  std::string_view text_;
  size_t at_ = 0;
};

}  // namespace

const ActionValue* ActionValues::find(std::string_view name) const {
  for (const ActionValue& value : values_) {
    if (value.name == name) return &value;
  }
  return nullptr;
}

std::optional<bool> ActionValues::flag(std::string_view name) const {
  const ActionValue* found = find(name);
  const bool* value = found ? std::get_if<bool>(&found->value) : nullptr;
  return value ? std::optional<bool>(*value) : std::nullopt;
}

std::optional<double> ActionValues::number(std::string_view name) const {
  const ActionValue* found = find(name);
  const double* value = found ? std::get_if<double>(&found->value) : nullptr;
  return value ? std::optional<double>(*value) : std::nullopt;
}

std::optional<int32_t> ActionValues::whole_number(std::string_view name) const {
  const std::optional<double> value = number(name);
  if (!value || *value < -2147483648.0 || *value > 2147483647.0 || std::floor(*value) != *value) {
    return std::nullopt;
  }
  return static_cast<int32_t>(*value);
}

std::optional<std::string> ActionValues::text(std::string_view name) const {
  const ActionValue* found = find(name);
  const std::string* value = found ? std::get_if<std::string>(&found->value) : nullptr;
  return value ? std::optional<std::string>(*value) : std::nullopt;
}

namespace {

constexpr std::string_view kTypes[] = {"bool", "int", "float", "string"};

}  // namespace

bool is_action_variable(std::string_view option) {
  const size_t colon = option.find(':');
  if (colon == std::string_view::npos || colon == 0) return false;
  for (const char c : option.substr(0, colon)) {
    const bool is_letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    if (!is_letter && !(c >= '0' && c <= '9') && c != '_') return false;
  }
  const std::string_view type = option.substr(colon + 1);
  for (const std::string_view known : kTypes) {
    if (type == known) return true;
  }
  return false;
}

Result<void> check_action_values(const std::vector<std::string>& variables, const ActionValues& values) {
  if (variables.empty()) return {};
  if (values.all().size() != variables.size()) return Error::BadValue;
  for (const std::string& variable : variables) {
    const size_t colon = variable.find(':');
    const std::string_view name = std::string_view(variable).substr(0, colon);
    const std::string_view type = std::string_view(variable).substr(colon + 1);
    const bool fits = type == "bool"    ? values.flag(name).has_value()
                      : type == "int"   ? values.whole_number(name).has_value()
                      : type == "float" ? values.number(name).has_value()
                                        : values.text(name).has_value();
    if (!fits) return Error::BadValue;
  }
  return {};
}

Result<ActionValues> parse_action_values(std::string_view json) {
  JsonReader reader(json);
  std::vector<ActionValue> values;
  if (!reader.take('{')) return Error::BadValue;
  if (!reader.take('}')) {
    do {
      ActionValue value;
      std::optional<std::string> name = reader.string();
      if (!name || name->empty() || !reader.take(':')) return Error::BadValue;
      if (values.size() == kMaxActionValues) return Error::BadValue;
      for (const ActionValue& other : values) {
        if (other.name == *name) return Error::BadValue;
      }
      value.name = std::move(*name);
      const char next = reader.next();
      if (next == '"') {
        std::optional<std::string> text = reader.string();
        if (!text) return Error::BadValue;
        value.value = std::move(*text);
      } else if (reader.take(std::string_view("true"))) {
        value.value = true;
      } else if (reader.take(std::string_view("false"))) {
        value.value = false;
      } else {
        std::optional<double> number = reader.number();
        if (!number) return Error::BadValue;
        value.value = *number;
      }
      values.push_back(std::move(value));
    } while (reader.take(','));
    if (!reader.take('}')) return Error::BadValue;
  }
  if (!reader.at_end()) return Error::BadValue;
  return ActionValues(std::move(values));
}

}  // namespace e2m
