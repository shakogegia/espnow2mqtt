// What an ESP8266 checks before its bootloader copies a new firmware over the old one.

#include <algorithm>

#include "check.h"
#include "espnow2mqtt/esp8266_update.h"

using namespace e2m;

namespace {

constexpr uint8_t kFlashConfig = 0x40;  // 4 MB

void put_word(Bytes& image, size_t at, uint32_t word) {
  for (int i = 0; i < 4; ++i) image[at + i] = static_cast<uint8_t>(word >> 8 * i);
}

// As crc8266() and add_crc() in the core's elf2bin.py
Bytes make_image(size_t size) {
  Bytes image(size);
  for (size_t i = 0; i < size; ++i) image[i] = static_cast<uint8_t>(i * 7 + i / 251);
  image[0] = image[4096] = 0xe9;
  image[3] = kFlashConfig;
  put_word(image, 4112, 0);
  put_word(image, 4116, 0);
  uint32_t crc = 0xffffffff;
  for (const uint8_t byte : image) {
    for (int bit = 7; bit >= 0; --bit) {
      const bool high = crc >> 31 != (byte >> bit & 1u);
      crc = crc << 1 ^ (high ? 0x04c11db7 : 0);
    }
  }
  put_word(image, 4112, static_cast<uint32_t>(size));
  put_word(image, 4116, crc);
  return image;
}

bool is_good(const Bytes& image, uint8_t flash_config = kFlashConfig) {
  return is_esp8266_image(static_cast<uint32_t>(image.size()), flash_config,
                          [&](uint32_t offset, uint8_t* out, size_t size) {
                            CHECK(offset % 4 == 0 && size % 4 == 0);
                            // The flash goes on behind the image
                            for (size_t i = 0; i < size; ++i) {
                              out[i] = offset + i < image.size() ? image[offset + i] : 0xff;
                            }
                            return true;
                          });
}

}  // namespace

TEST(a_whole_esp8266_image_is_good) {
  for (const size_t size : {4120, 4351, 4352, 5000}) CHECK(is_good(make_image(size)));
  CHECK(is_good(make_image(5000), 0x4f));  // the speed of the flash doesn't matter
}

TEST(a_damaged_esp8266_image_is_found) {
  Bytes image = make_image(5001);
  for (const size_t at : {0, 1, 2, 3, 100, 4095, 4096, 4112, 4115, 4116, 4119, 4120, 4999, 5000}) {
    image[at] ^= 0x10;
    CHECK(!is_good(image));
    image[at] ^= 0x10;
  }
  CHECK(is_good(image));
  for (const size_t size : {5000, 4096, 100, 0}) {
    image.resize(size);
    CHECK(!is_good(image));
  }
  image = make_image(5001);
  image.push_back(0);
  CHECK(!is_good(image));
}

TEST(an_image_for_another_board_is_refused) {
  CHECK(!is_good(make_image(5000), 0x20));  // 1 MB
  Bytes esp32(5000, 0x5a);
  esp32[0] = 0xe9;
  esp32[3] = kFlashConfig;
  CHECK(!is_good(esp32));
}

TEST(a_flash_that_can_not_be_read_is_no_image) {
  CHECK(!is_esp8266_image(9000, kFlashConfig, [](uint32_t, uint8_t*, size_t) { return false; }));
}

namespace {

constexpr uint32_t kRoomEnd = 7 * 4096;
constexpr uint32_t kOldEnd = 9000;

// Like the real one, it can only clear bits until a sector is erased.
struct Flash final : Esp8266Flash {
  Bytes bytes = Bytes(8 * 4096, 0x00);
  bool sticks = false;  // one bit can't be written

  Flash() {
    bytes[0] = 0xe9;
    bytes[2] = 3;  // DOUT, as many cheap boards need it
    bytes[3] = kFlashConfig;
  }
  bool read(uint32_t at, uint8_t* out, size_t size) override {
    CHECK(at % 4 == 0 && size % 4 == 0 && at + size <= bytes.size());
    std::copy_n(bytes.begin() + at, size, out);
    return true;
  }
  bool write(uint32_t at, const uint8_t* data, size_t size) override {
    CHECK(at % 4 == 0 && size % 4 == 0 && at >= kOldEnd && at + size <= kRoomEnd);
    for (size_t i = 0; i < size; ++i) bytes[at + i] &= data[i];
    if (sticks) bytes[at] |= 1;
    return true;
  }
  bool erase(uint32_t sector) override {
    CHECK(sector * kSector >= kOldEnd && sector * kSector < kRoomEnd);
    std::fill_n(bytes.begin() + sector * kSector, kSector, uint8_t{0xff});
    return true;
  }
};

std::optional<UpdateProblem> store(Esp8266Update& update, const Bytes& image, size_t end) {
  for (size_t at = 0; at < end; at += kFirmwareChunk) {
    FirmwarePart part{static_cast<uint32_t>(at), static_cast<uint32_t>(image.size()), {}, false};
    const ByteView piece = ByteView(image).skip(at).first(kFirmwareChunk);
    part.data.assign(piece.begin(), piece.end());
    part.last = at + piece.size() == image.size();
    if (const auto problem = update.store(part, kOldEnd, kRoomEnd)) return problem;
  }
  return std::nullopt;
}

}  // namespace

TEST(an_esp8266_stores_a_firmware_behind_the_old_one) {
  Flash flash;
  Esp8266Update update(flash);
  Bytes image = make_image(9001);
  CHECK(!store(update, image, 6000));  // the connection got lost, so it starts again
  CHECK(!store(update, image, image.size()));
  CHECK_EQ(update.start(), 4u * 4096);
  image[2] = 3;  // the mode of the board
  const auto stored = flash.bytes.begin() + update.start();
  CHECK(std::equal(image.begin(), image.end(), stored));
}

TEST(an_esp8266_finds_a_firmware_that_can_not_start) {
  Flash flash;
  Esp8266Update update(flash);
  Bytes image = make_image(9001);
  image[8000] ^= 1;
  CHECK(store(update, image, image.size()) == UpdateProblem::FlashFailed);
  image = make_image(9001);
  image[0] = 0x1f;  // a compressed one
  CHECK(store(update, image, kFirmwareChunk) == UpdateProblem::FlashFailed);
  flash.sticks = true;
  CHECK(store(update, make_image(9001), 9001) == UpdateProblem::FlashFailed);
}

TEST(an_esp8266_never_writes_over_the_old_firmware) {
  Flash flash;
  Esp8266Update update(flash);
  FirmwarePart part{0, 4 * 4096, Bytes(200, 0xe9), false};
  CHECK(!update.store(part, kOldEnd, kRoomEnd));
  for (const uint32_t size : {4 * 4096 + 1, 7 * 4096, 7 * 4096 + 1, 100 * 4096}) {
    part.size = size;
    CHECK(update.store(part, kOldEnd, kRoomEnd) == UpdateProblem::NoRoom);
  }
  part.size = 0xffffffff;
  CHECK(update.store(part, kOldEnd, kRoomEnd) == UpdateProblem::NoRoom);
}

TEST(an_esp8266_stores_the_parts_in_their_order) {
  Flash flash;
  Esp8266Update update(flash);
  const FirmwarePart first{0, 9000, Bytes(200, 0xe9), false};
  CHECK(!update.store(first, kOldEnd, kRoomEnd));
  CHECK(update.store({400, 9000, Bytes(200), false}, kOldEnd, kRoomEnd) == UpdateProblem::FlashFailed);
  CHECK(update.store({200, 9000, Bytes(9000), true}, kOldEnd, kRoomEnd) == UpdateProblem::FlashFailed);
}
