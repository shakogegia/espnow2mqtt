#pragma once

// The subscriptions of a fake MQTT broker. A filter may end in "/+".

#include <set>
#include <string>
#include <vector>

inline std::string filter_of(const std::string& topic) {
  return topic.substr(0, topic.rfind('/') + 1) + "+";
}

inline bool fits(const std::string& filter, const std::string& topic) {
  return filter == topic || filter == filter_of(topic);
}

inline bool listens_to(const std::set<std::string>& filters, const std::string& topic) {
  return filters.count(topic) > 0 || filters.count(filter_of(topic)) > 0;
}

// Calls use(topic, payload) for each retained message.
template <class Retained, class Use>
void each_retained(const Retained& retained, const std::string& filter, Use use) {
  for (const auto& [topic, payload] : retained) {
    if (fits(filter, topic)) use(topic, payload);
  }
}

// What the caller does with Effects::clear, between unsubscribe and subscribe.
template <class Retained>
void clear_retained(Retained& retained, const std::set<std::string>& filters,
                    const std::vector<std::string>& topics) {
  for (const std::string& topic : topics) {
    if (filters.count(filter_of(topic)) == 0) retained.erase(topic);
  }
}
