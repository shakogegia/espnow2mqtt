#include "espnow2mqtt/esp8266_update.h"

#include <algorithm>
#include <array>
#include <utility>

#include "espnow2mqtt/bytes.h"

namespace e2m {
namespace {

constexpr uint8_t kImageMagic = 0xe9;
constexpr size_t kFlashModeAt = 2;    // how the chip reads its flash
constexpr size_t kFlashConfigAt = 3;  // the size of the flash is in the upper 4 bits
constexpr uint32_t kAppAt = 4096;
constexpr uint32_t kLengthAt = kAppAt + 16;  // and the CRC behind it

// The CRC of the core's crc32(): the highest bit first, and not inverted at the end.
uint32_t add_to_crc(uint32_t crc, ByteView data) {
  static const std::array<uint32_t, 16> kTable = [] {
    std::array<uint32_t, 16> table{};
    for (uint32_t i = 0; i < table.size(); ++i) {
      uint32_t value = i << 28;
      for (int bit = 0; bit < 4; ++bit) value = value << 1 ^ (value >> 31 ? 0x04c11db7 : 0);
      table[i] = value;
    }
    return table;
  }();
  for (const uint8_t byte : data) {
    crc = crc << 4 ^ kTable[crc >> 28 ^ byte >> 4];
    crc = crc << 4 ^ kTable[crc >> 28 ^ (byte & 15)];
  }
  return crc;
}

}  // namespace

bool is_esp8266_image(uint32_t size, uint8_t flash_config,
                      const std::function<bool(uint32_t offset, uint8_t* out, size_t size)>& read) {
  if (size < kLengthAt + 8) return false;
  std::array<uint8_t, 256> piece;  // the length and the CRC are in one
  static_assert(kLengthAt % piece.size() + 8 <= piece.size());
  uint32_t crc = 0xffffffff;
  uint32_t wanted = 0;
  for (uint32_t at = 0; at < size; at += piece.size()) {
    const ByteView data = ByteView(piece).first(size - at);
    if (!read(at, piece.data(), (data.size() + 3) & ~size_t{3})) return false;
    if (at == 0 && (piece[0] != kImageMagic || (piece[kFlashConfigAt] ^ flash_config) >> 4 != 0)) {
      return false;
    }
    if (at == kAppAt) {
      Reader words(data.skip(kLengthAt - kAppAt));
      const uint32_t length = words.u32();
      wanted = words.u32();
      if (piece[0] != kImageMagic || length != size) return false;
      std::fill_n(piece.begin() + (kLengthAt - kAppAt), 8, uint8_t{0});  // as when it was made
    }
    crc = add_to_crc(crc, data);
  }
  return crc == wanted;
}

std::optional<UpdateProblem> Esp8266Update::store(const FirmwarePart& part, uint32_t old_end,
                                                  uint32_t room_end) {
  Bytes data = part.data;
  if (part.offset == 0) {
    // At the end of the room, as the core does it
    const uint32_t sectors = (part.size - 1) / Esp8266Flash::kSector + 1;
    const uint32_t end = room_end / Esp8266Flash::kSector;
    if (sectors > end || (end - sectors) * Esp8266Flash::kSector < old_end) {
      return UpdateProblem::NoRoom;
    }
    start_ = (end - sectors) * Esp8266Flash::kSector;
    stored_ = 0;
    if (data.size() < sizeof board_header_ || data[0] != kImageMagic ||
        !flash_.read(0, board_header_, sizeof board_header_)) {
      return UpdateProblem::FlashFailed;
    }
    // A board can need another mode than the one that somebody built for, and esptool changes
    // that byte too
    flash_mode_ = std::exchange(data[kFlashModeAt], board_header_[kFlashModeAt]);
  }
  const bool fits = part.offset == stored_ && data.size() <= part.size - stored_;
  if (!fits || (data.size() % 4 != 0 && !part.last)) return UpdateProblem::FlashFailed;
  stored_ += static_cast<uint32_t>(data.size());
  data.resize((data.size() + 3) & ~size_t{3}, 0xff);
  if (!write(start_ + part.offset, data)) return UpdateProblem::FlashFailed;
  if (part.last && !is_whole(part.size)) return UpdateProblem::FlashFailed;
  return std::nullopt;
}

bool Esp8266Update::write(uint32_t at, const Bytes& data) {
  constexpr uint32_t kSector = Esp8266Flash::kSector;
  for (uint32_t sector = (at + kSector - 1) / kSector; sector * kSector < at + data.size(); ++sector) {
    if (!flash_.erase(sector)) return false;
  }
  return flash_.write(at, data.data(), data.size());
}

// Reads it back, because the hash was made of what came over the radio.
bool Esp8266Update::is_whole(uint32_t size) const {
  if (stored_ != size) return false;
  const auto read = [this](uint32_t offset, uint8_t* out, size_t count) {
    if (!flash_.read(start_ + offset, out, count)) return false;
    if (offset == 0) out[kFlashModeAt] = flash_mode_;
    return true;
  };
  return is_esp8266_image(size, board_header_[kFlashConfigAt], read);
}

}  // namespace e2m
