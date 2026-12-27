#include "bridge_rig.h"

#include <algorithm>

#include "espnow2mqtt/action.h"
#include "espnow2mqtt/discovery.h"

using namespace rig;

namespace {

const std::string kSet = "espnow2mqtt/246f28a1b2c3/set/show";

struct Screen {
  Device device = hall_device();
  Bridge bridge = bridge_with({device});

  explicit Screen(std::vector<std::string> variables = {"line:string", "seconds:int"}) {
    Description d;
    d.name = "Screen";
    Entity show = make_entity(1, EntityKind::Action, "show", "show");
    show.options = std::move(variables);
    d.entities = {show, make_entity(2, EntityKind::Sensor, "temperature", "Temperature")};
    device.set(d);
    describe(bridge, device);
    receive(bridge, device.report(Report{}));
  }

  std::optional<Error> send(const std::string& text, uint64_t now = kNow) {
    return bridge.on_mqtt_message(kSet, text, now).refused;
  }

  // Everything that waits, as the device gets it.
  std::vector<std::string> waiting(uint64_t now = kNow) {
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

TEST(the_values_of_an_action_are_a_json_object) {
  Result<ActionValues> values = parse_action_values(
      " { \"line\" : \"Caf\\u00e9 \\\"5\\\"\\n\\ud83d\\ude00\", \"seconds\": 5, \"bright\":true,\r\n"
      "\"dim\":false, \"volume\": -0.25e1 } ");
  REQUIRE_OK(values);
  CHECK_EQ(values->all().size(), size_t{5});
  CHECK(values->text("line") == std::string("Caf\xC3\xA9 \"5\"\n\xF0\x9F\x98\x80"));
  CHECK(values->whole_number("seconds") == 5);
  CHECK(values->flag("bright") == true);
  CHECK(values->flag("dim") == false);
  CHECK(values->number("volume") == -2.5);

  // Of another kind, or not there
  CHECK(!values->text("seconds") && !values->number("line") && !values->flag("seconds"));
  CHECK(!values->whole_number("volume") && !values->text("more"));
  REQUIRE_OK(parse_action_values("{}"));
  CHECK(parse_action_values("{}")->all().empty());
  CHECK(!parse_action_values("{\"big\": 3000000000}")->whole_number("big"));
  CHECK(parse_action_values("{\"low\": -2147483648}")->whole_number("low") == INT32_MIN);
}

TEST(what_is_not_such_an_object_is_refused) {
  for (const char* text : {
           "",
           "5",
           "[1]",
           "{",
           "{\"a\"}",
           "{\"a\": }",
           "{\"a\": 1,}",
           "{\"a\": 1} 2",
           "{\"a\": null}",
           "{\"a\": [1]}",
           "{\"a\": {\"b\": 1}}",
           "{\"a\": 1, \"a\": 2}",
           "{\"\": 1}",
           "{a: 1}",
           "{\"a\": 01}",
           "{\"a\": 1.}",
           "{\"a\": .5}",
           "{\"a\": 1e}",
           "{\"a\": +1}",
           "{\"a\": 1e999}",
           "{\"a\": True}",
           "{\"a\": \"open}",
           "{\"a\": \"tab\there\"}",
           "{\"a\": \"\\x\"}",
           "{\"a\": \"\\u12\"}",
           "{\"a\": \"\\ud83d\"}",
           "{\"a\": \"\\ude00\"}",
       }) {
    CHECK_ERROR(parse_action_values(text), Error::BadValue);
  }
  std::string many = "{";
  for (size_t i = 0; i <= kMaxActionValues; ++i) {
    if (i == kMaxActionValues) CHECK(parse_action_values(many.substr(0, many.size() - 1) + "}").ok());
    many += "\"v" + std::to_string(i) + "\":1,";
  }
  CHECK_ERROR(parse_action_values(many.substr(0, many.size() - 1) + "}"), Error::BadValue);
}

TEST(an_action_names_its_values_and_their_types) {
  CHECK(is_action_variable("line:string") && is_action_variable("seconds_2:int"));
  CHECK(is_action_variable("on:bool") && is_action_variable("Volume:float"));
  for (const char* option : {"", "line", ":int", "line:", "line:text", "lin\xC3\xA9:string", "a b:int", "a:int[]"}) {
    CHECK(!is_action_variable(option));
  }

  Description d;
  d.name = "Screen";
  Entity show = make_entity(1, EntityKind::Action, "show", "show");
  show.options = {"line:string", "seconds:int"};
  d.entities = {show};
  Result<Bytes> encoded = encode(d);
  REQUIRE_OK(encoded);
  Result<Description> decoded = decode_description(*encoded);
  REQUIRE_OK(decoded);
  CHECK(*decoded == d);

  d.entities[0].options = {"line:text"};
  CHECK_ERROR(encode(d), Error::BadAttribute);
  d.entities[0].options.clear();  // a device that checks the values itself
  CHECK(encode(d).ok());
}

TEST(the_bridge_passes_on_values_that_fit) {
  Screen screen;
  const std::string hello = "{\"line\": \"Hello\", \"seconds\": 5}";
  const std::string turned = "{\"seconds\": 60, \"line\": \"\"}";
  CHECK(!screen.send(hello));
  CHECK(!screen.send(turned));
  for (const char* text : {
           "Hello",
           "{}",
           "{\"line\": \"Hello\"}",
           "{\"line\": \"Hello\", \"seconds\": 5, \"more\": 1}",
           "{\"line\": \"Hello\", \"seconds\": 1.5}",
           "{\"line\": \"Hello\", \"seconds\": \"5\"}",
           "{\"line\": 5, \"seconds\": 5}",
       }) {
    CHECK(screen.send(text) == Error::BadValue);
  }
  // In their order, and each of them: the second one doesn't replace the first
  CHECK(screen.waiting() == (std::vector<std::string>{hello, turned}));
  CHECK(screen.waiting().empty());
}

TEST(long_values_take_several_packets_and_too_long_ones_are_refused) {
  Screen screen;
  const std::string start = "{\"seconds\": 5, \"line\": \"";
  const std::string longest = start + std::string(kMaxContent - start.size() - 2, 'x') + "\"}";
  CHECK(!screen.send(longest));
  CHECK(screen.send(start + std::string(kMaxContent, 'x') + "\"}") == Error::TooLarge);
  CHECK(screen.waiting() == std::vector<std::string>{longest});
}

TEST(an_action_without_named_values_takes_any) {
  Screen screen({});
  CHECK(!screen.send("{}"));
  CHECK(!screen.send("{\"anything\": true}"));
  CHECK(screen.send("go") == Error::BadValue);
  CHECK_EQ(screen.waiting().size(), size_t{2});
}

TEST(home_assistant_gets_no_entity_for_an_action) {
  const Mac device = {0x24, 0x6f, 0x28, 0xa1, 0xb2, 0xc3};
  const Mac bridge = {0x34, 0x85, 0x18, 0x0d, 0x0e, 0x0f};
  Description d;
  d.name = "Screen";
  d.entities = {make_entity(1, EntityKind::Action, "show", "show"),
                make_entity(2, EntityKind::Switch, "light", "Light")};
  const std::string payload = discovery_payload(device, bridge, d);
  CHECK(payload.find("\"show\"") == std::string::npos);
  CHECK(payload.find("\"light\":{\"platform\":\"switch\"") != std::string::npos);
  // The bridge listens for its values all the same
  const std::vector<std::string> topics = command_topics(device, d);
  CHECK(std::find(topics.begin(), topics.end(), "espnow2mqtt/246f28a1b2c3/set/show") != topics.end());

  // Nothing is there to remove when the action goes, and a switch that becomes one does go
  Description without = d;
  without.entities.erase(without.entities.begin());
  CHECK_EQ(device_discovery(device, bridge, without, &d).size(), size_t{1});
  Description turned = d;
  turned.entities[1].kind = EntityKind::Action;
  const std::vector<Message> messages = device_discovery(device, bridge, turned, &d);
  REQUIRE(messages.size() == 3);
  CHECK(messages[0].payload.find("\"light\":{\"platform\":\"switch\"}") != std::string::npos);
  CHECK(messages[1].payload.find("\"light\"") == std::string::npos);
}

TEST(the_bridge_says_which_actions_a_device_has) {
  const Mac device = {0x24, 0x6f, 0x28, 0xa1, 0xb2, 0xc3};
  const Mac bridge = {0x34, 0x85, 0x18, 0x0d, 0x0e, 0x0f};
  const std::string topic = "espnow2mqtt/246f28a1b2c3/actions";
  Description d;
  d.name = "Screen";
  Entity show = make_entity(1, EntityKind::Action, "show", "show");
  show.options = {"line:string", "seconds:int"};
  d.entities = {show, make_entity(2, EntityKind::Switch, "light", "Light"),
                make_entity(3, EntityKind::Action, "beep", "beep")};
  const std::vector<Message> messages = device_discovery(device, bridge, d);
  REQUIRE(messages.size() == 2);
  CHECK_EQ(messages[1].topic, topic);
  CHECK_EQ(messages[1].payload, std::string(R"({"show":{"line":"string","seconds":"int"},"beep":{}})"));

  // A device without one has no such topic, and one that had some clears it
  auto cleared = [&](const Description& previous, const Description* next) {
    size_t count = 0;
    for (const Message& message : state_removals(device, previous, next)) {
      if (message.topic != topic) continue;
      CHECK(message.payload.empty());
      ++count;
    }
    return count;
  };
  Description plain = d;
  plain.entities = {d.entities[1]};
  CHECK_EQ(device_discovery(device, bridge, plain).size(), size_t{1});
  CHECK_EQ(cleared(plain, nullptr), size_t{0});
  CHECK_EQ(cleared(d, &d), size_t{0});
  CHECK_EQ(cleared(d, &plain), size_t{1});
  CHECK_EQ(cleared(d, nullptr), size_t{1});
}
