#include "espnow2mqtt/state_cache.h"

#include <algorithm>
#include <charconv>
#include <utility>

#include "espnow2mqtt/bytes.h"

namespace e2m {
namespace {

constexpr char kAttributeMark = '#';

std::string topic_of(std::string_view path) {
  std::string topic = "statestream/";
  const size_t mark = path.find(kAttributeMark);
  for (char c : path.substr(0, mark)) topic += c == '.' ? '/' : c;
  topic += '/';
  topic += mark == path.npos ? "state" : path.substr(mark + 1);
  return topic;
}

void append_utf8(std::string& out, uint32_t code) {
  if (code < 0x80) {
    out += static_cast<char>(code);
  } else if (code < 0x800) {
    out += static_cast<char>(0xC0 | code >> 6);
    out += static_cast<char>(0x80 | (code & 0x3F));
  } else if (code < 0x10000) {
    out += static_cast<char>(0xE0 | code >> 12);
    out += static_cast<char>(0x80 | (code >> 6 & 0x3F));
    out += static_cast<char>(0x80 | (code & 0x3F));
  } else {
    out += static_cast<char>(0xF0 | code >> 18);
    out += static_cast<char>(0x80 | (code >> 12 & 0x3F));
    out += static_cast<char>(0x80 | (code >> 6 & 0x3F));
    out += static_cast<char>(0x80 | (code & 0x3F));
  }
}

// Reads the four hex digits of \uXXXX.
std::optional<uint32_t> code_unit(std::string_view text) {
  uint32_t unit = 0;
  if (text.size() < 4) return std::nullopt;
  std::from_chars_result parsed = std::from_chars(text.data(), text.data() + 4, unit, 16);
  if (parsed.ec != std::errc() || parsed.ptr != text.data() + 4) return std::nullopt;
  return unit;
}

// The text of a JSON string, or at least its first kMaxString bytes. Home
// Assistant escapes everything outside ASCII. nullopt for any other JSON.
std::optional<std::string> text_of(std::string_view json) {
  if (json.size() < 2 || json.front() != '"' || json.back() != '"') return std::nullopt;
  json = json.substr(1, json.size() - 2);
  constexpr std::string_view kEscapes = "\"\\/bfnrt";
  constexpr std::string_view kMeanings = "\"\\/\b\f\n\r\t";
  std::string out;
  while (!json.empty() && out.size() <= kMaxString) {
    if (json.front() != '\\') {
      out += json.front();
      json.remove_prefix(1);
      continue;
    }
    const size_t escape = json.size() < 2 ? kEscapes.npos : kEscapes.find(json[1]);
    if (escape != kEscapes.npos) {
      out += kMeanings[escape];
      json.remove_prefix(2);
      continue;
    }
    if (json.size() < 2 || json[1] != 'u') return std::nullopt;
    std::optional<uint32_t> code = code_unit(json.substr(2));
    if (!code) return std::nullopt;
    json.remove_prefix(6);
    if (*code >= 0xD800 && *code < 0xE000) {
      const bool pair = *code < 0xDC00 && json.substr(0, 2) == "\\u";
      const std::optional<uint32_t> low = pair ? code_unit(json.substr(2)) : std::nullopt;
      if (low && *low >= 0xDC00 && *low < 0xE000) {
        code = 0x10000 + ((*code - 0xD800) << 10) + (*low - 0xDC00);
        json.remove_prefix(6);
      } else {
        code = 0xFFFD;
      }
    }
    append_utf8(out, *code);
  }
  return out;
}

std::string cut(std::string_view text) {
  if (text.size() <= kMaxString) return std::string(text);
  size_t size = kMaxString;
  while (size > 0 && (static_cast<uint8_t>(text[size]) & 0xC0) == 0x80) --size;
  return std::string(text.substr(0, size));
}

}  // namespace

StateCache::Answer StateCache::ask(const std::vector<std::string>& paths) {
  Answer answer;
  ++asks_;
  for (const std::string& path : paths) {
    auto found = std::find_if(entries_.begin(), entries_.end(),
                              [&](const Entry& entry) { return entry.path == path; });
    if (found == entries_.end()) {
      if (entries_.size() >= kMaxPaths) {
        auto oldest = std::min_element(entries_.begin(), entries_.end(),
                                       [this](const Entry& a, const Entry& b) {
                                         return asks_ - a.asked > asks_ - b.asked;
                                       });
        answer.unsubscribe.push_back(std::move(oldest->topic));
        entries_.erase(oldest);
      }
      entries_.push_back(Entry{path, topic_of(path), std::nullopt, asks_});
      answer.subscribe.push_back(entries_.back().topic);
      found = entries_.end() - 1;
    }
    found->asked = asks_;
    answer.values.push_back(found->value);
  }
  return answer;
}

std::optional<std::string> StateCache::update(std::string_view topic, std::string_view payload) {
  auto found = std::find_if(entries_.begin(), entries_.end(),
                            [&](const Entry& entry) { return entry.topic == topic; });
  if (found == entries_.end()) return std::nullopt;

  std::optional<std::string> value;  // an empty message removes a retained one
  if (!payload.empty()) {
    const bool attribute = found->path.find(kAttributeMark) != std::string::npos;
    std::optional<std::string> text = attribute ? text_of(payload) : std::nullopt;
    value = cut(text ? *text : payload);
  }
  if (value == found->value) return std::nullopt;
  found->value = std::move(value);
  return found->path;
}

std::vector<std::string> StateCache::topics() const {
  std::vector<std::string> topics;
  for (const Entry& entry : entries_) topics.push_back(entry.topic);
  return topics;
}

}  // namespace e2m
