// A bridge with a real cable, for the tests of the Home Assistant integration: the program from the firmware runs here in
// real time, with a simulated radio and one simulated device. E2M_CABLE has the number of the open file that is the
// bridge's end of the cable. A line on the standard input is something that happens:
//
//   pair     somebody holds the button of the device that starts pairing
//   press    somebody presses the button that is an event
//   replace  another board with the same firmware takes the place of this one
//   restart  the power fails for a moment
//
// It ends with the standard input.

#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

#include <chrono>

#include "world.h"

namespace {

void make_non_blocking(int file) { fcntl(file, F_SETFL, fcntl(file, F_GETFL) | O_NONBLOCK); }

class Cable {
 public:
  explicit Cable(int file) : file_(file) { make_non_blocking(file); }

  void run() {
    // The log goes over the same cable, between the frames
    for (const std::string &line : std::exchange(chip.log, {})) {
      const std::string text = "\033[0;32m[" + line + "]\033[0m\r\n";
      chip.usb_to_computer.insert(chip.usb_to_computer.end(), text.begin(), text.end());
    }
    this->out_.insert(this->out_.end(), chip.usb_to_computer.begin(), chip.usb_to_computer.end());
    chip.usb_to_computer.clear();
    if (!this->out_.empty()) {
      const ssize_t written = write(this->file_, this->out_.data(), this->out_.size());
      if (written > 0)
        this->out_.erase(this->out_.begin(), this->out_.begin() + written);
    }
    uint8_t bytes[256];
    const ssize_t size = read(this->file_, bytes, sizeof bytes);
    if (size > 0)
      chip.usb_to_bridge.insert(chip.usb_to_bridge.end(), bytes, bytes + size);
  }

 private:
  const int file_;
  Bytes out_;
};

void happens(World &world, const std::string &what) {
  Node &node = world.node();
  if (what == "pair")
    CHECK(node.session->start_pairing().ok());
  if (what == "press")
    CHECK(node.session->add_event(BUTTON, 0).ok());
  if (what == "restart")
    world.start();
  if (what == "replace")
    world.replace_board();
}

}  // namespace

TEST(a_bridge_with_a_real_cable) {
  World::over_usb = true;
  Cable cable(atoi(getenv("E2M_CABLE")));
  World world;
  chip.networks = {{{0x0A, 0, 0, 0, 0, 1}, 1, -45}, {{0x0A, 0, 0, 0, 0, 2}, 6, -85}, {{0x0A, 0, 0, 0, 0, 3}, 11, -60}};
  world.other_end = [&] { cable.run(); };
  world.start();
  world.restarts = 0;
  make_non_blocking(STDIN_FILENO);

  const auto start = std::chrono::steady_clock::now();
  const uint64_t offset = chip.now;
  std::string line;
  while (true) {
    const auto real = std::chrono::steady_clock::now() - start;
    const uint64_t now = offset + std::chrono::duration_cast<std::chrono::milliseconds>(real).count();
    if (chip.now >= now) {
      usleep(500);
      continue;
    }
    world.run(now - chip.now);
    // What Home Assistant sets on the device, the device has
    for (const ReportItem &command : std::exchange(world.node().commands, {}))
      CHECK(world.node().session->set_value(command.entity_id, command.value).ok());
    char byte;
    ssize_t size;
    while ((size = read(STDIN_FILENO, &byte, 1)) == 1) {
      if (byte == '\n') {
        happens(world, std::exchange(line, ""));
      } else {
        line += byte;
      }
    }
    if (size == 0)
      break;
  }
}
