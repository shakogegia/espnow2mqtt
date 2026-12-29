#include "mqtt_login.h"

#if defined(USE_ESP32) && defined(USE_MQTT)

#include <utility>
#include <vector>

#include "esphome/components/api/api_server.h"
#include "esphome/components/mqtt/mqtt_client.h"
#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::espnow2mqtt {

static const char *const TAG = "espnow2mqtt.mqtt_login";

// NVS layout: a format number, the flags, the port (little-endian), then the host, the user name and the password, each
// with a zero at the end. One blob, so that a power loss can't mix two logins.
static constexpr const char *NVS_LOGIN = "mqtt";
static constexpr uint8_t FORMAT = 1;
static constexpr uint8_t FLAG_AT_HOME_ASSISTANT = 1;
static constexpr size_t HEADER_SIZE = 4;

static constexpr int32_t DEFAULT_PORT = 1883;
static constexpr size_t MAX_HOST = 253;
static constexpr size_t MAX_TEXT = 256;

// The connection and the server's answer may each take this long
static constexpr int NETWORK_TIMEOUT_MS = 5000;
// A slow DNS lookup can take longer than that. The caller stops waiting, but the client can't be stopped before its task
// comes back.
static constexpr uint32_t TRIAL_TIMEOUT_MS = 18 * 1000;
// Lets the answer reach Home Assistant first
static constexpr uint32_t RESTART_DELAY_MS = 1000;

// Trial::result, or REFUSED plus the server's return code
static constexpr int PENDING = 0;
static constexpr int CONNECTED = 1;
static constexpr int UNREACHABLE = 2;
static constexpr int REFUSED = 0x100;

bool is_api_encrypted() {
#ifdef USE_API_NOISE
  // With a key, the api refuses every connection that doesn't prove it
  return api::global_api_server != nullptr && api::global_api_server->get_noise_ctx().has_psk();
#else
  return false;
#endif
}

static bool is_text(const std::string &text, size_t max) {
  return text.size() <= max && text.find('\0') == std::string::npos;
}

void MqttLogin::setup(nvs_handle_t flash) {
  this->flash_ = flash;
  this->current_ = this->load_();
  if (this->current_) {
    this->use_(*this->current_);
  } else {
    ESP_LOGW(TAG, "No MQTT login yet. Add the bridge in Home Assistant, which hands it over");
  }
}

void MqttLogin::loop() {
  if (this->restart_at_ && static_cast<int32_t>(millis() - *this->restart_at_) >= 0)
    App.safe_reboot();
  if (!this->trial_)
    return;
  const int result = this->trial_->result.load();
  if (result == PENDING) {
    if (this->waiting_ && millis() - this->trial_->since >= TRIAL_TIMEOUT_MS)
      this->finish_("No answer from " + this->trial_->login.host + ". Check the address of the MQTT server");
    return;
  }

  // Waits for the client's task, which looks for a stop once a second
  esp_mqtt_client_destroy(this->trial_->client);
  const Login login = std::move(this->trial_->login);
  this->trial_.reset();
  if (!this->waiting_)
    return;
  // Home Assistant looks for the start of this text, in handover.py
  if (result == UNREACHABLE)
    return this->finish_("Can't reach an MQTT server at " + login.host + ", port " + std::to_string(login.port));
  if (result == REFUSED + MQTT_CONNECTION_REFUSE_BAD_USERNAME ||
      result == REFUSED + MQTT_CONNECTION_REFUSE_NOT_AUTHORIZED)
    return this->finish_("The MQTT server refused the user name or the password");
  if (result != CONNECTED)
    return this->finish_("The MQTT server refused the connection, code " + std::to_string(result - REFUSED));
  if (!this->save_(login))
    return this->finish_("The bridge can't save the login in its flash");
  this->finish_("");
  if (!this->current_) {
    this->use_(login);
  } else {
    // ESPHome's client keeps the login of its first connection
    this->restart_at_ = millis() + RESTART_DELAY_MS;
  }
  this->current_ = login;
}

void MqttLogin::on_home_assistant(std::string address) {
  this->home_assistant_ = std::move(address);
  if (!is_api_encrypted() || !this->current_ || !this->current_->at_home_assistant || this->restart_at_ ||
      this->current_->host == this->home_assistant_ || mqtt::global_mqtt_client->is_connected())
    return;
  ESP_LOGW(TAG, "Home Assistant has a new address, so the MQTT server has it too");
  Login moved = *this->current_;
  moved.host = this->home_assistant_;
  if (this->save_(moved))
    this->restart_at_ = millis() + RESTART_DELAY_MS;
}

void MqttLogin::refuse(std::string error) {
  if (!this->waiting_)
    this->finish_(std::move(error));
}

void MqttLogin::connect(std::string host, int32_t port, std::string username, std::string password,
                        bool came_sealed) {
  if (this->waiting_)
    return;  // The first caller's result is for both
  this->error_.clear();
  const bool at_home_assistant = host.empty();
  if (at_home_assistant)
    host = this->home_assistant_;
  if (port == 0)
    port = DEFAULT_PORT;

  if (!came_sealed && !is_api_encrypted())
    return this->finish_("The connection to the bridge is not encrypted yet. Try again in a minute");
  if (this->trial_ || this->restart_at_)
    return this->finish_("The bridge is still busy with the last login. Try again in a minute");
  if (host.empty())
    return this->finish_("Enter the address of the MQTT server");
  if (port < 0 || port > UINT16_MAX)
    return this->finish_("The port must be a number from 1 to 65535");
  if (!is_text(host, MAX_HOST) || !is_text(username, MAX_TEXT) || !is_text(password, MAX_TEXT))
    return this->finish_("The address, the user name or the password is too long");
  std::string error = this->start_trial_(
      {std::move(host), static_cast<uint16_t>(port), std::move(username), std::move(password), at_home_assistant});
  if (!error.empty())
    this->finish_(std::move(error));
}

void MqttLogin::finish_(std::string error) {
  this->waiting_ = false;
  this->error_ = std::move(error);
  if (this->error_.empty()) {
    ESP_LOGI(TAG, "The MQTT login works");
  } else {
    ESP_LOGW(TAG, "%s", this->error_.c_str());
  }
}

void MqttLogin::use_(const Login &login) {
  auto *client = mqtt::global_mqtt_client;
  client->set_broker_address(login.host);
  client->set_broker_port(login.port);
  client->set_username(login.username);
  client->set_password(login.password);
  client->enable();
}

// The trial

std::string MqttLogin::start_trial_(Login login) {
  this->trial_.emplace();
  Trial &trial = *this->trial_;
  trial.login = std::move(login);
  // The server would drop the connection of a client with the same id
  trial.client_id = App.get_name().c_str() + std::string("-setup");
  trial.since = millis();

  esp_mqtt_client_config_t config{};
  config.broker.address.hostname = trial.login.host.c_str();
  config.broker.address.port = trial.login.port;
  config.broker.address.transport = MQTT_TRANSPORT_OVER_TCP;
  config.credentials.client_id = trial.client_id.c_str();
  if (!trial.login.username.empty()) {
    config.credentials.username = trial.login.username.c_str();
    if (!trial.login.password.empty())
      config.credentials.authentication.password = trial.login.password.c_str();
  }
  config.network.disable_auto_reconnect = true;
  config.network.timeout_ms = NETWORK_TIMEOUT_MS;

  trial.client = esp_mqtt_client_init(&config);
  if (trial.client != nullptr &&
      esp_mqtt_client_register_event(trial.client, MQTT_EVENT_ANY, MqttLogin::on_event_, &trial) == ESP_OK &&
      esp_mqtt_client_start(trial.client) == ESP_OK) {
    this->waiting_ = true;
    return "";
  }
  if (trial.client != nullptr)
    esp_mqtt_client_destroy(trial.client);
  this->trial_.reset();
  return "The bridge has too little memory to try the login. Restart it and try again";
}

// Runs in the client's task. The first result counts: a disconnect follows every error.
void MqttLogin::on_event_(void *trial, esp_event_base_t, int32_t id, void *data) {
  int result = UNREACHABLE;
  if (id == MQTT_EVENT_CONNECTED) {
    result = CONNECTED;
  } else if (id == MQTT_EVENT_ERROR) {
    const auto *error = static_cast<esp_mqtt_event_handle_t>(data)->error_handle;
    if (error != nullptr && error->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED)
      result = REFUSED + error->connect_return_code;
  } else if (id != MQTT_EVENT_DISCONNECTED) {
    return;
  }
  int pending = PENDING;
  static_cast<Trial *>(trial)->result.compare_exchange_strong(pending, result);
}

// Flash

std::optional<MqttLogin::Login> MqttLogin::load_() {
  size_t size = 0;
  esp_err_t err = nvs_get_blob(this->flash_, NVS_LOGIN, nullptr, &size);
  if (err == ESP_ERR_NVS_NOT_FOUND)
    return std::nullopt;
  std::vector<uint8_t> blob(size);
  if (err == ESP_OK)
    err = nvs_get_blob(this->flash_, NVS_LOGIN, blob.data(), &size);
  if (err != ESP_OK || size <= HEADER_SIZE || blob[0] != FORMAT || blob.back() != 0) {
    ESP_LOGE(TAG, "Can't read the MQTT login. Hand it over again from Home Assistant");
    return std::nullopt;
  }
  Login login{};
  login.at_home_assistant = (blob[1] & FLAG_AT_HOME_ASSISTANT) != 0;
  login.port = static_cast<uint16_t>(blob[2] | blob[3] << 8);
  const auto *text = reinterpret_cast<const char *>(blob.data()) + HEADER_SIZE;
  const auto *end = reinterpret_cast<const char *>(blob.data()) + size;
  for (std::string *field : {&login.host, &login.username, &login.password}) {
    if (text == end)
      break;
    *field = text;
    text += field->size() + 1;
  }
  return login;
}

bool MqttLogin::save_(const Login &login) {
  std::vector<uint8_t> blob = {FORMAT, login.at_home_assistant ? FLAG_AT_HOME_ASSISTANT : uint8_t{0},
                               static_cast<uint8_t>(login.port), static_cast<uint8_t>(login.port >> 8)};
  for (const std::string *field : {&login.host, &login.username, &login.password})
    blob.insert(blob.end(), field->c_str(), field->c_str() + field->size() + 1);
  esp_err_t err = nvs_set_blob(this->flash_, NVS_LOGIN, blob.data(), blob.size());
  if (err == ESP_OK)
    err = nvs_commit(this->flash_);
  if (err != ESP_OK)
    ESP_LOGE(TAG, "Can't save the MQTT login: %s", esp_err_to_name(err));
  return err == ESP_OK;
}

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32 && USE_MQTT
