#include <Arduino.h>
#include <esp_random.h>

#include "espnow2mqtt/description.h"
#include "espnow2mqtt/discovery.h"
#include "espnow2mqtt/protocol.h"
#include "espnow2mqtt/replay.h"
#include "espnow2mqtt/report.h"

using namespace e2m;

void setup() {
  Serial.begin(115200);

  Key key;
  esp_fill_random(key.bytes.data(), key.bytes.size());
  const Mac device = {0x24, 0x6f, 0x28, 0xa1, 0xb2, 0xc3};
  const Mac bridge = {0x34, 0x85, 0x18, 0x0d, 0x0e, 0x0f};

  Description description;
  description.name = "Target check";
  description.model = "esp32-c3";
  description.sw_version = kLibraryVersion;
  Entity temperature;
  temperature.id = 1;
  temperature.key = "temperature";
  temperature.name = "Temperature";
  temperature.unit = "C";
  description.entities.push_back(temperature);

  Result<Bytes> encoded = encode(description);
  Result<Bytes> payload = encode(Report{{{1, 21.5f}}});
  if (!encoded || !payload) return;

  Header header{PacketType::Report, device, Seq{1, esp_random()}, 0, description_hash(*encoded), 2};
  Result<Bytes> frame = seal(key, header, *payload);
  if (!frame) return;
  Result<Packet> packet = open(key, *frame);
  ReplayGuard guard;
  bool accepted = packet && guard.accept(packet->header.seq);

  Serial.printf("frame %u bytes, opened %d, accepted %d\n", static_cast<unsigned>(frame->size()),
                packet.ok(), accepted);
  Serial.println(discovery_payload(device, bridge, description).c_str());
}

void loop() { delay(1000); }
