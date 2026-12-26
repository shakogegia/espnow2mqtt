#include "bridge_rig.h"

using namespace rig;

namespace {

const std::string kSet = "espnow2mqtt/246f28a1b2c3/set/display";

struct Display {
  Device device = hall_device();
  Bridge bridge = bridge_with({device});

  Display() {
    Description d;
    d.name = "Display";
    d.entities = {make_entity(1, EntityKind::Notify, "display", "Display")};
    device.set(d);
    describe(bridge, device);
    receive(bridge, device.report(Report{}));
  }

  std::optional<Error> send(const std::string& text, uint64_t now = kNow) {
    return bridge.on_mqtt_message(kSet, text, now).refused;
  }

  // Everything that waits, as the device gets it.
  std::vector<std::string> messages(uint64_t now = kNow) {
    std::vector<std::string> out;
    PartAssembler assembler;
    std::optional<Seq> confirm;
    while (true) {
      Result<Answer> answer = opened(device, receive(bridge, device.hello({true, confirm, {}}), now));
      CHECK(answer.ok());
      if (!answer || answer->header.type != PacketType::Set) return out;
      Result<Set> set = decode_set(answer->payload);
      CHECK(set.ok());
      if (!set) return out;
      confirm = set->batch;
      for (const ReportItem& item : set->items) {
        if (auto whole = assembler.add(item.entity_id, std::get<Part>(item.value))) {
          out.emplace_back(whole->data.begin(), whole->data.end());
        }
      }
    }
  }
};

}  // namespace

TEST(messages_wait_in_their_order) {
  Display display;
  const std::string long_one(500, 'x');
  CHECK(!display.send("Door open"));
  CHECK(!display.send(long_one));
  CHECK(!display.send("Door open"));
  CHECK(display.send("") == Error::BadValue);
  CHECK(display.messages() == (std::vector<std::string>{"Door open", long_one, "Door open"}));
  CHECK(display.messages().empty());
}

TEST(the_newest_messages_push_out_the_oldest) {
  Display display;
  for (int i = 0; i < 30; ++i) CHECK(!display.send("message " + std::to_string(i)));
  std::vector<std::string> waiting = display.messages();
  REQUIRE(waiting.size() == 20);
  CHECK_EQ(waiting.front(), std::string("message 10"));
  CHECK_EQ(waiting.back(), std::string("message 29"));

  const std::string longest(kMaxContent, 'y');
  for (const char* text : {"a", "b", "c"}) display.send(text);
  CHECK(!display.send(longest));
  CHECK(!display.send(longest));  // no room for the others
  CHECK(display.messages() == (std::vector<std::string>{longest, longest}));
}

TEST(a_message_that_has_begun_to_leave_arrives) {
  Display display;
  const std::string longest(kMaxContent, 'y');
  display.send(longest);
  Result<Answer> answer = opened(display.device, receive(display.bridge, display.device.hello({true, {}, {}})));
  REQUIRE_OK(answer);
  CHECK_EQ(answer->header.type, PacketType::Set);
  CHECK(!display.send(longest));
  CHECK(display.send(longest) == std::nullopt);  // takes the place of the second
  CHECK(display.messages() == (std::vector<std::string>{longest, longest}));
}

TEST(a_message_that_is_too_long_ends_after_a_whole_character) {
  Display display;
  std::string text(kMaxContent - 1, 'z');
  CHECK(!display.send(text + "\xC3\xA9 and more"));
  CHECK(display.messages() == std::vector<std::string>{text});
}

TEST(a_message_for_a_device_that_sleeps_waits_for_an_hour) {
  Display display;
  display.send("Rain at five");
  CHECK_EQ(display.messages(kNow + 59 * 60 * 1000).size(), 1u);
  display.send("Rain at six", kNow + 59 * 60 * 1000);
  // It said that it listens, so an old message is of no use to it
  CHECK(display.messages(kNow + 61 * 60 * 1000).empty());
}
