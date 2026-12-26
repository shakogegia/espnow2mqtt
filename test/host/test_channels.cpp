#include "check.h"
#include "espnow2mqtt/channels.h"

using namespace e2m;

namespace {

Mac network(uint8_t number) { return {0x0A, 0, 0, 0, 0, number}; }

}  // namespace

TEST(the_quietest_channel_has_the_fewest_and_weakest_networks) {
  ChannelSurvey survey;
  CHECK_EQ(survey.quietest(), 1);  // nothing speaks against any
  survey.add(network(1), 1, -80);
  CHECK_EQ(survey.quietest(), 6);
  survey.add(network(2), 6, -70);
  CHECK_EQ(survey.quietest(), 11);
  survey.add(network(3), 11, -40);
  CHECK_EQ(survey.quietest(), 1);
  // Two that are far away disturb less than one in the same room
  survey.add(network(4), 1, -85);
  CHECK_EQ(survey.quietest(), 1);
  CHECK_EQ(survey.load(1).networks, 2);
  CHECK(survey.load(1).busy < survey.load(11).busy);
}

TEST(a_network_reaches_into_the_channels_next_to_its_own) {
  ChannelSurvey survey;
  survey.add(network(1), 3, -50);
  CHECK_EQ(survey.load(1).networks, 1);
  CHECK_EQ(survey.load(6).networks, 1);
  CHECK_EQ(survey.load(7).networks, 0);
  CHECK(survey.load(3).busy > survey.load(1).busy);
  CHECK(survey.load(1).busy > survey.load(6).busy);
  CHECK_EQ(survey.quietest(), 11);
  // Not every country allows 13, but a router there disturbs channel 11
  survey.add(network(2), 13, -30);
  CHECK_EQ(survey.load(11).networks, 1);
  CHECK_EQ(survey.quietest(), 6);
}

TEST(a_wide_network_takes_two_channels) {
  ChannelSurvey above, below;
  above.add(network(1), 1, -50, 1);
  CHECK_EQ(above.load(6).networks, 1);
  CHECK_EQ(above.quietest(), 11);
  below.add(network(1), 11, -50, -1);
  CHECK_EQ(below.load(6).networks, 1);
  CHECK_EQ(below.quietest(), 1);
}

TEST(a_network_that_is_heard_twice_counts_once) {
  ChannelSurvey survey;
  survey.add(network(1), 6, -60);
  const ChannelLoad once = survey.load(6);
  survey.add(network(1), 6, -75);
  CHECK_EQ(survey.load(6).networks, 1);
  CHECK_EQ(survey.load(6).busy, once.busy);
  survey.add(network(1), 6, -50);
  CHECK(survey.load(6).busy > once.busy);
}

TEST(any_number_of_networks_is_fine) {
  ChannelSurvey survey;
  for (int i = 0; i < 300; ++i) {
    survey.add({0x0A, 0, 0, 0, static_cast<uint8_t>(i >> 8), static_cast<uint8_t>(i)}, 6, i % 2 == 0 ? 20 : -120);
  }
  CHECK(survey.load(6).networks > 50);
  CHECK(survey.load(6).busy > 5000);
  CHECK_EQ(survey.load(6).channel, 6);
  CHECK_EQ(survey.quietest(), 1);
}
