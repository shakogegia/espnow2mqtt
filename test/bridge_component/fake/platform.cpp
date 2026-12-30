#include "platform.h"

#include <cstdarg>
#include <cstdlib>
#include <utility>


#include "../../host/topics.h"

Chip chip;

namespace {

// Handles are indexes into this list, plus 1
std::vector<std::string> &namespaces() {
  static std::vector<std::string> names;
  return names;
}

std::string path(nvs_handle_t handle, const char *key) { return namespaces().at(handle - 1) + "/" + key; }

e2m::Mac mac_of(const uint8_t *bytes) {
  e2m::Mac mac;
  std::copy_n(bytes, mac.size(), mac.begin());
  return mac;
}

}  // namespace

const char *esp_err_to_name(esp_err_t err) {
  switch (err) {
    case ESP_OK:
      return "ESP_OK";
    case ESP_ERR_NVS_NOT_FOUND:
      return "ESP_ERR_NVS_NOT_FOUND";
    case ESP_ERR_NVS_NOT_ENOUGH_SPACE:
      return "ESP_ERR_NVS_NOT_ENOUGH_SPACE";
    default:
      return "ESP_FAIL";
  }
}

esp_err_t nvs_open(const char *name, nvs_open_mode_t, nvs_handle_t *handle) {
  if (strlen(name) > 15)
    return ESP_ERR_NVS_KEY_TOO_LONG;
  namespaces().push_back(name);
  *handle = namespaces().size();
  return ESP_OK;
}

void nvs_close(nvs_handle_t) {}

esp_err_t nvs_commit(nvs_handle_t) {
  chip.effect();
  chip.flash = chip.written;
  return ESP_OK;
}

esp_err_t nvs_get_blob(nvs_handle_t handle, const char *key, void *out, size_t *size) {
  auto found = chip.written.find(path(handle, key));
  if (found == chip.written.end())
    return ESP_ERR_NVS_NOT_FOUND;
  const size_t room = *size;
  *size = found->second.size();
  if (out == nullptr)
    return ESP_OK;
  if (room < *size)
    return ESP_ERR_NVS_INVALID_LENGTH;
  memcpy(out, found->second.data(), *size);
  return ESP_OK;
}

esp_err_t nvs_set_blob(nvs_handle_t handle, const char *key, const void *data, size_t size) {
  chip.effect();
  if (strlen(key) > 15)
    return ESP_ERR_NVS_KEY_TOO_LONG;
  if (chip.write_fails(path(handle, key)))
    return ESP_FAIL;
  // The old version goes only after the new one is complete
  if (chip.used_entries() + 2 + (size + 31) / 32 > chip.flash_entries)
    return ESP_ERR_NVS_NOT_ENOUGH_SPACE;
  const auto *bytes = static_cast<const uint8_t *>(data);
  chip.written[path(handle, key)].assign(bytes, bytes + size);
  return ESP_OK;
}

static const esp_partition_t PARTITIONS[] = {{ESP_PARTITION_SUBTYPE_APP_OTA_0, 0x10000},
                                            {ESP_PARTITION_SUBTYPE_APP_OTA_1, 0x1d0000}};

const esp_partition_t *esp_partition_find_first(esp_partition_type_t, esp_partition_subtype_t subtype, const char *) {
  const auto found = std::find_if(std::begin(PARTITIONS), std::end(PARTITIONS),
                                  [&](const esp_partition_t &partition) { return partition.subtype == subtype; });
  return found == std::end(PARTITIONS) ? nullptr : &*found;
}

const esp_partition_t *esp_ota_get_running_partition() {
  return esp_partition_find_first(ESP_PARTITION_TYPE_APP, static_cast<esp_partition_subtype_t>(chip.app), nullptr);
}

esp_err_t esp_partition_read(const esp_partition_t *partition, size_t offset, void *out, size_t size) {
  chip.crashed = chip.crashes_on_read;
  if (chip.crashes_on_read)
    throw Restart{"crash"};
  if (std::exchange(chip.loses_power_on_read, false))
    throw Restart{"brownout"};
  if (offset + size > partition->size)
    return ESP_FAIL;
  std::string part = offset < chip.apps[partition->subtype].size() ? chip.apps[partition->subtype].substr(offset, size) : "";
  part.resize(size, '\xff');
  memcpy(out, part.data(), size);
  return ESP_OK;
}

esp_err_t esp_partition_erase_range(const esp_partition_t *partition, size_t offset, size_t size) {
  chip.effect();
  std::string &content = chip.apps[partition->subtype];
  for (size_t at = offset; at < std::min(offset + size, content.size()); at++)
    content[at] = '\xff';
  return ESP_OK;
}

esp_err_t esp_image_get_metadata(const esp_partition_pos_t *position, esp_image_metadata_t *image) {
  const auto partition = std::find_if(std::begin(PARTITIONS), std::end(PARTITIONS),
                                      [&](const esp_partition_t &p) { return p.address == position->offset; });
  const std::string &content = chip.apps[partition->subtype];
  if (!content.starts_with("firmware "))
    return ESP_FAIL;
  image->image_len = std::min(content.find('\n') + 1, content.size());
  if (image->image_len == 0)
    image->image_len = content.size();
  return ESP_OK;
}

esp_err_t esp_ota_set_boot_partition(const esp_partition_t *partition) {
  chip.effect();
  if (partition->subtype != chip.app && !chip.other_app_works)
    return ESP_FAIL;
  chip.next_app = partition->subtype;
  return ESP_OK;
}

esp_err_t nvs_get_u32(nvs_handle_t handle, const char *key, uint32_t *value) {
  size_t size = sizeof *value;
  return nvs_get_blob(handle, key, value, &size);
}

esp_err_t nvs_get_u8(nvs_handle_t handle, const char *key, uint8_t *value) {
  size_t size = sizeof *value;
  return nvs_get_blob(handle, key, value, &size);
}

esp_err_t nvs_set_u8(nvs_handle_t handle, const char *key, uint8_t value) {
  return nvs_set_blob(handle, key, &value, sizeof value);
}

esp_err_t nvs_set_u32(nvs_handle_t handle, const char *key, uint32_t value) {
  return nvs_set_blob(handle, key, &value, sizeof value);
}

esp_err_t nvs_get_str(nvs_handle_t handle, const char *key, char *out, size_t *size) {
  return nvs_get_blob(handle, key, out, size);
}

esp_err_t nvs_set_str(nvs_handle_t handle, const char *key, const char *value) {
  return nvs_set_blob(handle, key, value, strlen(value) + 1);
}

esp_err_t nvs_erase_key(nvs_handle_t handle, const char *key) {
  chip.effect();
  if (chip.write_fails(path(handle, key)))
    return ESP_FAIL;
  return chip.written.erase(path(handle, key)) == 1 ? ESP_OK : ESP_ERR_NVS_NOT_FOUND;
}

esp_err_t nvs_erase_all(nvs_handle_t handle) {
  chip.effect();
  std::erase_if(chip.written, [&](const auto &entry) { return entry.first.starts_with(path(handle, "")); });
  return ESP_OK;
}

esp_err_t nvs_get_stats(const char *, nvs_stats_t *stats) {
  stats->available_entries = chip.flash_entries - std::min(chip.flash_entries, chip.used_entries());
  return ESP_OK;
}

esp_err_t nvs_entry_find_in_handle(nvs_handle_t handle, nvs_type_t, nvs_iterator_t *it) {
  const std::string prefix = path(handle, "");
  auto *found = new nvs_opaque_iterator_t;
  for (const auto &[key, value] : chip.written) {
    if (key.starts_with(prefix))
      found->keys.insert(found->keys.begin(), key.substr(prefix.size()));
  }
  *it = found;
  if (!found->keys.empty())
    return ESP_OK;
  nvs_release_iterator(found);
  *it = nullptr;
  return ESP_ERR_NVS_NOT_FOUND;
}

esp_err_t nvs_entry_next(nvs_iterator_t *it) {
  (*it)->keys.pop_back();
  if (!(*it)->keys.empty())
    return ESP_OK;
  nvs_release_iterator(*it);
  *it = nullptr;
  return ESP_ERR_NVS_NOT_FOUND;
}

esp_err_t nvs_entry_info(nvs_iterator_t it, nvs_entry_info_t *info) {
  snprintf(info->key, sizeof info->key, "%s", it->keys.back().c_str());
  return ESP_OK;
}

void nvs_release_iterator(nvs_iterator_t it) { delete it; }

esp_err_t esp_wifi_get_mac(wifi_interface_t, uint8_t *mac) {
  std::copy(chip.mac.begin(), chip.mac.end(), mac);
  return ESP_OK;
}

esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t *router) {
  if (chip.usb || chip.ethernet)
    return ESP_FAIL;
  *router = {{}, chip.router_channel, WIFI_SECOND_CHAN_NONE, -55};
  return ESP_OK;
}

esp_err_t esp_wifi_get_max_tx_power(int8_t *power) {
  *power = chip.max_tx_power;
  return ESP_OK;
}

esp_err_t esp_wifi_set_max_tx_power(int8_t power) {
  chip.max_tx_power = power;
  return ESP_OK;
}

esp_err_t esp_wifi_get_protocol(wifi_interface_t, uint8_t *modes) {
  if (!chip.radio_on)
    return ESP_FAIL;
  *modes = chip.modes;
  return ESP_OK;
}

esp_err_t esp_wifi_set_protocol(wifi_interface_t, uint8_t modes) {
  chip.modes = modes;
  return ESP_OK;
}

namespace {

void (*scan_handler)(void *, const char *, int32_t, void *);
void *scan_handler_arg;

}  // namespace

esp_err_t esp_event_handler_register(const char *, int32_t,
                                     void (*handler)(void *arg, const char *base, int32_t id, void *data), void *arg) {
  scan_handler = handler;
  scan_handler_arg = arg;
  return ESP_OK;
}

esp_err_t esp_wifi_get_country(wifi_country_t *country) {
  *country = {{'0', '1', 0}, 1, chip.channels, WIFI_COUNTRY_POLICY_AUTO};
  return ESP_OK;
}

esp_err_t esp_wifi_set_country(const wifi_country_t *country) {
  if (chip.country_fails)
    return ESP_FAIL;
  chip.channels = country->nchan;
  return ESP_OK;
}

esp_err_t esp_wifi_set_channel(uint8_t channel, wifi_second_chan_t) {
  if (chip.scan_ends != 0 || channel > chip.channels)
    return ESP_FAIL;
  chip.channel = channel;
  chip.away = false;
  return ESP_OK;
}

esp_err_t esp_wifi_scan_start(const wifi_scan_config_t *config, bool) {
  if (chip.scan_fails)
    return ESP_FAIL;
  chip.away = true;
  chip.scanned.push_back(config->channel);
  chip.scan_ends = chip.now + config->scan_time.passive;
  chip.heard.clear();
  // A strong one is heard on the next channel, too
  for (const Chip::Network &network : chip.networks) {
    const int off_by = std::abs(network.channel - config->channel);
    if (off_by == 0 || (off_by == 1 && network.rssi > -60)) {
      chip.heard.push_back(network);
      chip.heard.back().rssi -= off_by * 10;
    }
  }
  return ESP_OK;
}

void run_wifi_scan() {
  if (chip.scan_ends == 0 || chip.now < chip.scan_ends || chip.scan_hangs)
    return;
  chip.scan_ends = 0;
  scan_handler(scan_handler_arg, WIFI_EVENT, WIFI_EVENT_SCAN_DONE, nullptr);
}

esp_err_t esp_wifi_scan_stop() {
  chip.scan_ends = 0;
  return ESP_OK;
}

esp_err_t esp_wifi_scan_get_ap_record(wifi_ap_record_t *network) {
  if (chip.heard.empty())
    return ESP_FAIL;
  const Chip::Network &next = chip.heard.front();
  *network = {{}, next.channel,
              next.second > 0   ? WIFI_SECOND_CHAN_ABOVE
              : next.second < 0 ? WIFI_SECOND_CHAN_BELOW
                                : WIFI_SECOND_CHAN_NONE,
              next.rssi};
  std::copy(next.mac.begin(), next.mac.end(), network->bssid);
  chip.heard.pop_front();
  return ESP_OK;
}

int uart_read_bytes(int, void *bytes, uint32_t size, uint32_t) {
  const size_t taken = std::min<size_t>(size, chip.usb_to_bridge.size());
  std::copy_n(chip.usb_to_bridge.begin(), taken, static_cast<uint8_t *>(bytes));
  chip.usb_to_bridge.erase(chip.usb_to_bridge.begin(), chip.usb_to_bridge.begin() + taken);
  return taken;
}

esp_err_t esp_wifi_clear_ap_list() {
  chip.heard.clear();
  return ESP_OK;
}

bool esp_now_is_peer_exist(const uint8_t *mac) { return chip.peers.count(mac_of(mac)) > 0; }

esp_err_t esp_now_set_peer_rate_config(const uint8_t *mac, esp_now_rate_config_t *config) {
  if (!esp_now_is_peer_exist(mac))
    return ESP_FAIL;
  if (config->rate == WIFI_PHY_RATE_1M_L) {
    chip.rates.erase(mac_of(mac));
  } else {
    chip.rates[mac_of(mac)] = config->rate;
  }
  return ESP_OK;
}

namespace {

std::vector<esp_mqtt_client *> &mqtt_clients() {
  static std::vector<esp_mqtt_client *> clients;
  return clients;
}

// The answer of the server, as a return code, or nothing if there is no server
std::optional<int> server_answer(const std::string &host, uint32_t port, const std::string &user,
                                 const std::string &password) {
  if (!chip.broker_up || host != BROKER_HOST || port != 1883)
    return std::nullopt;
  if (!chip.broker_user.empty() && (user != chip.broker_user || password != chip.broker_password))
    return MQTT_CONNECTION_REFUSE_NOT_AUTHORIZED;
  return MQTT_CONNECTION_ACCEPTED;
}

std::string text_of(const char *text) { return text == nullptr ? "" : text; }

}  // namespace

esp_mqtt_client_handle_t esp_mqtt_client_init(const esp_mqtt_client_config_t *config) {
  auto *client = new esp_mqtt_client{*config, nullptr, nullptr, false};
  mqtt_clients().push_back(client);
  return client;
}

esp_err_t esp_mqtt_client_register_event(esp_mqtt_client_handle_t client, esp_mqtt_event_id_t,
                                         esp_event_handler_t handler, void *arg) {
  client->handler = handler;
  client->arg = arg;
  return ESP_OK;
}

esp_err_t esp_mqtt_client_start(esp_mqtt_client_handle_t client) {
  client->started = true;
  chip.trials.push_back(client->config.broker.address.hostname);
  return ESP_OK;
}

esp_err_t esp_mqtt_client_destroy(esp_mqtt_client_handle_t client) {
  std::erase(mqtt_clients(), client);
  delete client;
  return ESP_OK;
}

void run_mqtt_clients() {
  for (esp_mqtt_client *client : mqtt_clients()) {
    if (!std::exchange(client->started, false))
      continue;
    const auto &config = client->config;
    client->handler(client->arg, nullptr, MQTT_EVENT_BEFORE_CONNECT, nullptr);
    const std::optional<int> answer =
        server_answer(config.broker.address.hostname, config.broker.address.port, text_of(config.credentials.username),
                      text_of(config.credentials.authentication.password));
    esp_mqtt_error_codes_t error{MQTT_ERROR_TYPE_TCP_TRANSPORT, MQTT_CONNECTION_ACCEPTED};
    if (answer)
      error = {MQTT_ERROR_TYPE_CONNECTION_REFUSED, static_cast<esp_mqtt_connect_return_code_t>(*answer)};
    esp_mqtt_event_t event{&error};
    if (answer == MQTT_CONNECTION_ACCEPTED) {
      client->handler(client->arg, nullptr, MQTT_EVENT_CONNECTED, &event);
    } else {
      client->handler(client->arg, nullptr, MQTT_EVENT_ERROR, &event);
      client->handler(client->arg, nullptr, MQTT_EVENT_DISCONNECTED, &event);
    }
  }
}

bool broker_publish(const Chip::Message &message) {
  const auto &[topic, payload, qos, retain] = message;
  if (!chip.broker_up || chip.publish_fails)
    return false;
  if (std::exchange(chip.connection_breaks, false)) {
    chip.broker_up = false;
    if (qos > 0)
      chip.outbox.insert(chip.outbox.end(), 2, message);
    return qos > 0;
  }
  if (chip.connection_dead) {
    if (qos > 0)
      chip.outbox.push_back(message);
    return true;
  }
  chip.published.push_back(message);
  if (qos > 0 && chip.confirms_late)
    chip.published.push_back(message);
  if (retain && payload.empty()) {
    chip.retained.erase(topic);
  } else if (retain) {
    chip.retained[topic] = payload;
  }
  if (listens_to(chip.client_topics, topic))
    chip.to_client.push_back({topic, payload, qos, false});
  return true;
}

void broker_subscribe(const std::string &topic) {
  chip.client_topics.insert(topic);
  each_retained(chip.retained, topic, [](const std::string &found, const std::string &payload) {
    chip.to_client.push_back({found, payload, 0, true});
  });
}

void write_log(char level, const char *format, ...) {
  char line[512];
  va_list args;
  va_start(args, format);
  vsnprintf(line, sizeof line, format, args);
  va_end(args);
  chip.log.push_back(std::string(1, level) + " " + line);
  static const bool trace = getenv("E2M_TRACE") != nullptr;
  if (trace)
    printf("%8llu %s\n", static_cast<unsigned long long>(chip.now), chip.log.back().c_str());
}

namespace esphome {

Application App;

void Application::safe_reboot() {
  if (chip.usb) {
    this->usb_connection->on_safe_shutdown();
  } else {
    mqtt::global_mqtt_client->on_shutdown();
  }
  chip.restarted_itself = true;
  throw Restart{"safe_reboot"};
}

char *format_mac_addr_upper(const uint8_t *mac, char *output) {
  snprintf(output, MAC_ADDRESS_PRETTY_BUFFER_SIZE, "%02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3],
           mac[4], mac[5]);
  return output;
}

bool parse_hex(const char *str, uint8_t *data, size_t count) {
  if (strlen(str) < 2 * count)
    return false;
  for (size_t i = 0; i < count; i++) {
    const std::string digits(str + 2 * i, 2);
    if (digits.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
      return false;
    data[i] = std::stoi(digits, nullptr, 16);
  }
  return true;
}

namespace api {

static APIServer server;
APIServer *global_api_server = &server;

}  // namespace api

namespace logger {

static Logger port;
Logger *global_logger = &port;

size_t Logger::console_write(const uint8_t *data, size_t size) {
  if (!chip.cable || !chip.computer_reads) {
    chip.now += 20;
    return 0;
  }
  chip.effect();
  chip.usb_to_computer.insert(chip.usb_to_computer.end(), data, data + size);
  return size;
}

}  // namespace logger

namespace mqtt {

MQTTClientComponent *global_mqtt_client = nullptr;

void MQTTClientComponent::subscribe(const std::string &topic, std::function<void(StringRef, StringRef)> callback,
                                    uint8_t) {
  chip.effect();
  chip.double_subscriptions += std::count_if(this->subscriptions_.begin(), this->subscriptions_.end(),
                                             [&](const Subscription &s) { return s.topic == topic; });
  this->subscriptions_.push_back({topic, std::move(callback)});
  if (this->connected_)
    broker_subscribe(topic);
}

void MQTTClientComponent::unsubscribe(const std::string &topic) {
  std::erase_if(this->subscriptions_, [&](const Subscription &s) { return s.topic == topic; });
  if (this->connected_)
    chip.client_topics.erase(topic);
}

bool MQTTClientComponent::publish(const std::string &topic, const std::string &payload, uint8_t qos, bool retain) {
  if (!this->connected_)
    return false;
  if (chip.broker_up && !chip.publish_fails)
    chip.effect();
  return broker_publish({topic, payload, qos, retain});
}

void MQTTClientComponent::send_last_will() {
  if (this->connected_ && !this->will_.topic.empty())
    chip.retained[this->will_.topic] = this->will_.payload;
}

void MQTTClientComponent::loop() {
  const bool reachable =
      this->enabled_ && server_answer(this->host, this->port, this->username, this->password) == MQTT_CONNECTION_ACCEPTED;
  if (reachable || !this->enabled_ || this->last_connected_ == 0)
    this->last_connected_ = chip.now;
  if (this->reboot_timeout_ != 0 && chip.now - this->last_connected_ > this->reboot_timeout_)
    App.safe_reboot();
  if (this->connected_ != reachable) {
    this->connected_ = reachable;
    if (!this->connected_) {
      chip.client_topics.clear();
      chip.to_client.clear();
      this->on_disconnect_(MQTTClientDisconnectReason::TCP_DISCONNECTED);
      return;
    }
    for (const Subscription &subscription : this->subscriptions_)
      broker_subscribe(subscription.topic);
    for (const Chip::Message &message : std::exchange(chip.outbox, {}))
      this->publish(message.topic, message.payload, message.qos, message.retain);
    this->on_connect_(false);
    if (!this->birth_.topic.empty())
      this->publish(this->birth_.topic, this->birth_.payload, this->birth_.qos, this->birth_.retain);
  }
  for (size_t waiting = chip.to_client.size(); waiting > 0; waiting--) {
    const Chip::Message message = std::move(chip.to_client.front());
    chip.to_client.pop_front();
    // Without the zero after a string, as the real payload may come
    const std::vector<char> payload(message.payload.begin(), message.payload.end());
    const std::vector<Subscription> subscriptions = this->subscriptions_;
    for (const Subscription &subscription : subscriptions) {
      if (fits(subscription.topic, message.topic))
        subscription.callback({message.topic.c_str(), message.topic.size()}, {payload.data(), payload.size()});
    }
  }
}

}  // namespace mqtt

namespace espnow {

esp_err_t ESPNowComponent::add_peer(const uint8_t *mac) {
  chip.peers.insert(mac_of(mac));
  chip.most_peers = std::max(chip.most_peers, chip.peers.size());
  return ESP_OK;
}

esp_err_t ESPNowComponent::del_peer(const uint8_t *mac) {
  chip.peers.erase(mac_of(mac));
  chip.rates.erase(mac_of(mac));
  return ESP_OK;
}

esp_err_t ESPNowComponent::send(const uint8_t *mac, const std::vector<uint8_t> &payload, send_callback_t callback) {
  if (!esp_now_is_peer_exist(mac) || payload.size() > ESPNOW_MAX_DATA_LEN)
    return ESP_FAIL;
  this->queue_.push_back({{mac_of(mac), payload}, std::move(callback)});
  return ESP_OK;
}

void ESPNowComponent::loop() {
  // The real queue has room for 15 frames
  std::vector<Chip::Received> received = std::exchange(chip.on_air, {});
  if (received.size() > 15)
    received.resize(15);
  for (const Chip::Received &frame : received) {
    if (this->unknown_peer_ == nullptr)
      break;
    ESPNowRecvInfo::RxControl control{frame.rssi};
    const ESPNowRecvInfo info{frame.from.data(), frame.to.data(), &control};
    if (!esp_now_is_peer_exist(info.src_addr))
      this->unknown_peer_->on_unknown_peer(info, frame.bytes.data(), frame.bytes.size());
    // Not else: a handler that adds the peer gets the frame twice
    if (esp_now_is_peer_exist(info.src_addr)) {
      if (frame.to == e2m::kBroadcast) {
        this->broadcast_->on_broadcast(info, frame.bytes.data(), frame.bytes.size());
      } else {
        this->receive_->on_receive(info, frame.bytes.data(), frame.bytes.size());
      }
    }
  }
  if (this->in_the_air_ && chip.send_reports) {
    const Outgoing sent = std::move(*this->in_the_air_);
    this->in_the_air_.reset();
    sent.callback(sent.arrives ? ESP_OK : ESP_FAIL);
  }
  if (!this->in_the_air_ && !this->queue_.empty()) {
    this->in_the_air_ = std::move(this->queue_.front());
    this->queue_.pop_front();
    chip.effect();
    this->in_the_air_->arrives = chip.arrives(this->in_the_air_->frame);
    if (this->in_the_air_->arrives)
      chip.transmit(this->in_the_air_->frame);
  }
}

}  // namespace espnow
}  // namespace esphome

// driver/temperature_sensor.h

esp_err_t temperature_sensor_install(const temperature_sensor_config_t *, temperature_sensor_handle_t *sensor) {
  if (chip.temperature_fails)
    return ESP_ERR_INVALID_STATE;
  static FakeTemperatureSensor only;
  only = {};
  *sensor = &only;
  return ESP_OK;
}

esp_err_t temperature_sensor_uninstall(temperature_sensor_handle_t sensor) { return ESP_OK; }

esp_err_t temperature_sensor_enable(temperature_sensor_handle_t sensor) {
  sensor->enabled = true;
  return ESP_OK;
}

esp_err_t temperature_sensor_get_celsius(temperature_sensor_handle_t sensor, float *celsius) {
  if (!sensor->enabled)
    return ESP_ERR_INVALID_STATE;
  if (!chip.temperature)
    return ESP_FAIL;
  *celsius = *chip.temperature;
  return ESP_OK;
}

// driver/rmt_tx.h

esp_err_t rmt_new_tx_channel(const rmt_tx_channel_config_t *config, rmt_channel_handle_t *channel) {
  chip.effect();
  if (chip.rmt_fails)
    return ESP_FAIL;
  // Two outputs on one pin
  if (chip.pins.count(config->gpio_num) > 0 || config->resolution_hz != 10000000 || config->mem_block_symbols < 24)
    abort();
  chip.claimed |= 1ULL << config->gpio_num;
  static FakeRmtChannel only;
  only = {config->gpio_num, false};
  *channel = &only;
  return ESP_OK;
}

esp_err_t rmt_new_bytes_encoder(const rmt_bytes_encoder_config_t *config, rmt_encoder_handle_t *encoder) {
  static FakeRmtEncoder only;
  only = {*config};
  *encoder = &only;
  return ESP_OK;
}

esp_err_t rmt_enable(rmt_channel_handle_t channel) {
  channel->enabled = true;
  return ESP_OK;
}

esp_err_t rmt_disable(rmt_channel_handle_t channel) {
  channel->enabled = false;
  return ESP_OK;
}

esp_err_t rmt_del_channel(rmt_channel_handle_t channel) {
  if (channel->enabled)
    abort();
  return ESP_OK;
}

esp_err_t rmt_del_encoder(rmt_encoder_handle_t encoder) {
  return ESP_OK;
}

esp_err_t rmt_transmit(rmt_channel_handle_t channel, rmt_encoder_handle_t encoder, const void *data, size_t size,
                       const rmt_transmit_config_t *) {
  if (!channel->enabled)
    return ESP_ERR_INVALID_STATE;
  const auto &[zero, one, flags] = encoder->bits;
  // As a WS2812 reads it: the first bit is the highest, and a pulse above 0.55 us is a 1
  const bool readable = flags.msb_first && zero.level0 && one.level0 && !zero.level1 && !one.level1 &&
                        zero.duration0 >= 2 && zero.duration0 <= 5 && one.duration0 >= 6 && one.duration0 <= 10 &&
                        zero.duration0 + zero.duration1 == 12 && one.duration0 + one.duration1 == 12;
  const auto *bytes = static_cast<const uint8_t *>(data);
  if (readable && std::exchange(chip.rmt_paused, false))
    chip.colors[channel->pin].assign(bytes, bytes + size);
  return ESP_OK;
}
