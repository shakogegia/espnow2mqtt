// Random days of a bridge with some devices: the broker, the radio, the flash and the power fail at any moment. When
// everything works again, the devices have to work too, without help. E2M_DAYS=600 tries more of them, and
// E2M_FIRST_DAY=123 E2M_DAYS=1 only number 123. With E2M_TRACE=1, it says what happens.

#include <random>

#include "world.h"

namespace {

uint32_t setting(const char *name, uint32_t normal) {
  const char *value = getenv(name);
  return value ? strtoul(value, nullptr, 10) : normal;
}

struct Expected {
  std::optional<float> interval{};  // the last one that surely arrived at the bridge
  int events = 0;
};

class Day {
 public:
  explicit Day(uint32_t number) : random_(number), world_(1 + number % 4, number % 3 != 0), expected_(1 + number % 4) {}

  void run() {
    for (size_t i = 0; i < this->expected_.size(); i++) {
      REQUIRE(this->world_.pair(this->world_.node(i)));
      CHECK(this->world_.node(i).session->watch({"light.desk"}).ok());
    }
    this->world_.loses_answer = [this](const Node &) { return this->below_(100) < this->lost_; };
    chip.loses = [this](const Frame &) { return this->below_(100) < this->lost_; };
    for (int step = 10 + this->below_(60); step > 0; step--) {
      this->do_something_();
      this->world_.run(this->below_(4) == 0 ? this->below_(20000) : this->below_(300));
    }
    this->say_("calm");
    this->calm_();
    this->world_.run(90 * 1000);
    this->check_();
  }

 private:
  uint32_t below_(uint32_t n) { return this->random_() % n; }

  void calm_() {
    this->lost_ = 0;
    chip.broker_up = true;
    chip.connection_breaks = chip.publish_fails = false;
    chip.cut_after = -1;
  }

  // A device that sleeps asks for the state each time
  void wake_(Node &node) {
    CHECK(node.session->watch({"light.desk"}).ok());
    node.session->poll();
  }

  void say_(const std::string &what) {
    if (getenv("E2M_TRACE"))
      printf("%8llu --- %s\n", static_cast<unsigned long long>(chip.now), what.c_str());
  }

  void do_something_() {
    const size_t i = this->below_(this->expected_.size());
    Node &node = this->world_.node(i);
    Expected &expected = this->expected_[i];
    const std::string who = " " + std::to_string(i + 1);
    switch (this->below_(20)) {
      case 0:
      case 1:
      case 2:
        this->say_("value" + who);
        CHECK(node.session->set_value(LEVEL, ++this->number_).ok());
        break;
      case 3:
        this->say_("event" + who);
        expected.events += node.session->add_event(BUTTON, 0).ok();
        break;
      case 4:
      case 5:
        this->say_("setting" + who);
        if (chip.broker_up && listens_to(chip.client_topics, node.topic("set/interval"))) {
          const int value = ++this->number_ % 1000;
          const size_t lines = chip.log.size();
          const int restarts = this->world_.restarts;
          this->world_.from_home(node.topic("set/interval"), std::to_string(value));
          this->world_.run(50);
          const bool lost = std::any_of(chip.log.begin() + lines, chip.log.end(), [](const std::string &line) {
            return line.find("Lost a command") != std::string::npos;
          });
          if (chip.cut_after >= 0 || !chip.broker_up || this->world_.restarts != restarts) {
            expected.interval.reset();  // it can be the old or the new one
          } else if (!lost) {
            expected.interval = value;
          }
        }
        break;
      case 6:
        this->say_("command" + who);
        this->world_.from_home(node.topic("set/relay"), this->below_(2) ? "ON" : "OFF");
        break;
      case 7:
        this->say_("state");
        this->state_ = std::to_string(++this->number_);
        this->world_.from_home("statestream/light/desk/state", this->state_, true);
        break;
      case 8:
        chip.broker_up = !chip.broker_up;
        this->say_(chip.broker_up ? "broker up" : "broker down");
        break;
      case 9:
        this->say_("connection breaks");
        chip.connection_breaks = true;
        break;
      case 10:
        this->say_("restart");
        this->world_.start();
        break;
      case 11:
        this->say_("power cut soon");
        chip.cut_after = this->below_(30);
        break;
      case 12:
        this->lost_ = this->below_(2) ? 0 : this->below_(90);
        this->say_("loses " + std::to_string(this->lost_) + "%");
        break;
      case 13:
        this->say_("no send report");
        chip.send_reports = false;
        this->world_.run(this->below_(3000));
        chip.send_reports = true;
        break;
      case 14:
        this->say_("wake" + who);
        this->wake_(node);
        break;
      case 15:
        chip.publish_fails = !chip.publish_fails;
        this->say_(chip.publish_fails ? "publish fails" : "publish works");
        break;
      case 16:
        this->say_("dead connection");
        chip.connection_dead = true;
        this->world_.run(this->below_(20000));
        chip.connection_dead = false;
        chip.broker_up = false;
        this->world_.run(this->below_(3000));
        break;
      case 17:
        this->say_("flash fails");
        chip.write_fails = [this](const std::string &) { return this->below_(4) == 0; };
        this->world_.run(this->below_(5000));
        chip.write_fails = [](const std::string &) { return false; };
        expected.interval.reset();
        break;
      case 18:
        // The person who forgets it sees that it is gone, and pairs it again
        this->say_("forget" + who);
        this->calm_();
        this->world_.run(90 * 1000);  // after an error of the flash, the bridge starts again in a minute
        this->world_.forget(node);
        CHECK(this->world_.run_until([&] { return chip.retained.count(node.discovery()) == 0; }, 5000));
        node.session->poll();
        this->world_.run(5000);
        node.commands.clear();
        expected.interval.reset();
        CHECK(this->world_.pair(node));
        this->wake_(node);
        break;
      case 19: {
        this->say_("links");
        const Node &to = this->world_.node(this->below_(this->expected_.size()));
        this->links_ = this->below_(3) == 0
                           ? std::string()
                           : links_text({{node.config.mac, key_mark(node.flash.key), "button", "press", to.config.mac,
                                          "relay", kToggle}});
        this->world_.from_home(LINKS, this->links_, true);
        break;
      }
    }
  }

  void check_() {
    for (size_t i = 0; i < this->expected_.size(); i++) {
      Node &node = this->world_.node(i);
      const Expected &expected = this->expected_[i];
      // A device that sleeps learns with the second one what its first one made the bridge ask for
      for (int wakes = 0; wakes < 2; wakes++) {
        this->wake_(node);
        CHECK(this->world_.run_until([&] { return this->world_.works(node); }, 20000));
        this->world_.run(3000);
      }
      if (expected.interval) {
        const auto last = std::find_if(node.commands.rbegin(), node.commands.rend(),
                                       [](const ReportItem &command) { return command.entity_id == INTERVAL; });
        REQUIRE(last != node.commands.rend());
        CHECK(last->value == Value(*expected.interval));
      }
      const auto events = std::count_if(chip.published.begin(), chip.published.end(), [&](const Chip::Message &message) {
        return message.topic == node.topic("event/button");
      });
      CHECK(events <= expected.events);
      const float level = ++this->number_;
      CHECK(node.session->set_value(LEVEL, level).ok());
      this->world_.run(2000);
      CHECK_EQ(chip.retained[node.topic("state/level")], std::to_string(static_cast<int>(level)));
      if (!this->state_.empty()) {
        REQUIRE(!node.states["light.desk"].empty());
        CHECK_EQ(node.states["light.desk"].back().value_or("none"), this->state_);
      }
      node.commands.clear();
      this->world_.from_home(node.topic("set/relay"), "ON");
      this->world_.run(500);
      node.session->poll();
      this->world_.run(5000);
      CHECK_EQ(node.commands.size(), 1u);
    }
  }

  std::mt19937 random_;
  World world_;
  std::vector<Expected> expected_;
  uint32_t lost_ = 0;  // percent
  int number_ = 0;
  std::string state_, links_;
};

}  // namespace

TEST(random_days) {
  const uint32_t first = setting("E2M_FIRST_DAY", 0), days = setting("E2M_DAYS", World::over_usb ? 5 : 20);
  for (uint32_t number = first; number < first + days; number++) {
    const int before = check::failures();
    Day(number).run();
    if (check::failures() != before) {
      printf("  random day %u%s\n", number, World::over_usb ? " over USB" : "");
      if (check::failures() > 10) break;
    }
  }
}
