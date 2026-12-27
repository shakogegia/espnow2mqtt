// A bridge and a device on one chip hand each other their frames: the device
// pairs, describes itself and reports a value. Shows that both sides and the
// crypto work with the framework's mbedTLS, and how long the pairing takes.

#include <Arduino.h>
#include <esp_random.h>

#include "espnow2mqtt/bridge.h"
#include "espnow2mqtt/device.h"

using namespace e2m;

namespace {

const Mac kDevice = {0x24, 0x6f, 0x28, 0xa1, 0xb2, 0xc3};
const Mac kBridge = {0x34, 0x85, 0x18, 0x0d, 0x0e, 0x0f};
const RadioInfo kNear = {kDevice, -40};

void print(const Effects& effects) {
  for (const Publish& p : effects.publish) {
    Serial.printf("%s %s\n", p.topic.c_str(), p.payload.c_str());
  }
}

DeviceConfig config() {
  Entity temperature;
  temperature.id = 1;
  temperature.key = "temperature";
  temperature.name = "Temperature";
  temperature.unit = "C";
  DeviceConfig c;
  c.mac = kDevice;
  c.description.name = "Target check";
  c.description.model = "esp32-c3";
  c.description.sw_version = kLibraryVersion;
  c.description.entities.push_back(temperature);
  return c;
}

}  // namespace

void setup() {
  Serial.begin(115200);

  // A real device keeps its flash state in NVS. A random epoch does for a
  // key that lives for one run.
  DeviceFlash flash;
  flash.epoch = esp_random() / 2;
  Result<DeviceSession> session = DeviceSession::boot(config(), flash);
  if (!session) {
    Serial.printf("no session: %s\n", error_name(session.error()));
    return;
  }
  Bridge bridge(kBridge, 1 + esp_random() / 2, 0);
  print(bridge.on_mqtt_connected(0));
  print(bridge.on_mqtt_message(bridge.id().topic(kClaimPart), claim_text({kBridge}), 0));
  print(bridge.on_mqtt_message(bridge.id().topic(kPermitJoinPart), "ON", 0));

  const uint32_t started = millis();
  bool reported = session->start_pairing().ok() && session->set_value(1, 21.5f).ok();
  for (uint64_t now = kRequestLifetimeMs; !session->idle() && now < 2 * kPairingMs; now += 10) {
    DeviceEffects step = session->tick(now);
    while (step.send) {
      Effects answer = bridge.receive(step.send->bytes, kNear, now);
      print(answer);
      step = answer.send.empty() ? DeviceEffects{}
                                 : session->receive(answer.send.front().bytes, kBridge, now);
    }
  }
  reported = reported && session->paired();
  DeviceRtc rtc = session->sleep(millis());
  const bool woke = DeviceSession::wake(config(), rtc).ok();
  Serial.printf("paired and reported %d, woke again %d, %lu ms\n", reported, woke,
                millis() - started);
}

void loop() { delay(1000); }
