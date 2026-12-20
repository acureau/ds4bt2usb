// CRC-32 implementation with a compile-time lookup table.
#include "ds4/crc32.hpp"

#include <array>

namespace ds4 {

namespace {

// Generate the CRC-32 lookup table at compile time.
consteval auto make_crc32_table() {
  std::array<uint32_t, 256> table{};
  for (uint32_t i = 0; i < 256; ++i) {
    uint32_t crc = i;
    for (int j = 0; j < 8; ++j) {
      crc = (crc & 1u) ? (0xEDB88320u ^ (crc >> 1)) : (crc >> 1);
    }
    table[i] = crc;
  }
  return table;
}

constexpr auto kCrc32Table = make_crc32_table();

}  // namespace

uint32_t crc32_update(uint32_t crc, std::span<const std::byte> data) noexcept {
  crc = ~crc;
  for (std::byte b : data) {
    const uint8_t index = static_cast<uint8_t>(crc ^ static_cast<uint8_t>(b));
    crc = kCrc32Table[index] ^ (crc >> 8);
  }
  return ~crc;
}

uint32_t crc32(std::span<const std::byte> data) noexcept {
  return crc32_update(0u, data);
}

}  // namespace ds4
