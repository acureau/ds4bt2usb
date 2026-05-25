#pragma once
// CRC32 for Bluetooth DS4 output reports.
// Uses the standard CRC-32 polynomial (ISO 3309 / ITU-T V.42).
// No I/O, no allocations.

#include <cstddef>
#include <cstdint>
#include <span>

namespace ds4 {

// Compute CRC-32 over the given bytes.
[[nodiscard]] uint32_t crc32(std::span<const std::byte> data) noexcept;

// Update a running CRC-32 with additional bytes.
[[nodiscard]] uint32_t crc32_update(uint32_t crc,
                                    std::span<const std::byte> data) noexcept;

}  // namespace ds4
