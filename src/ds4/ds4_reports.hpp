#pragma once
// Pure report parsing and encoding functions.
// No I/O, no logging, no allocations in the hot path.
// All report structures use little-endian byte order (matches hardware).

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "ds4/ds4_state.hpp"

namespace ds4 {

// Report length constants (authoritative sizes from hid-playstation.c)

// Wired USB input report: report ID 0x01 + 63 bytes payload = 64 bytes total.
inline constexpr std::size_t kUsbInputReportTotalLen = 64;

// Bluetooth full input report: ID 0x11 + payload + 4-byte CRC32 = 78 bytes.
// Short BT report (ID 0x01) reuses the same layout as USB.
inline constexpr std::size_t kBtInputReportTotalLen = 78;

// Wired USB output report: ID 0x05 + common(10) + reserved(21) = 32 bytes.
inline constexpr std::size_t kUsbOutputReportTotalLen = 32;

// Bluetooth output report: ID 0x11 + hw_ctrl(1) + audio_ctrl(1)
//   + common(10) + reserved(61) + CRC32(4) = 78 bytes.
inline constexpr std::size_t kBtOutputReportTotalLen = 78;

// Report IDs
inline constexpr uint8_t kUsbInputReportId = 0x01;
inline constexpr uint8_t kBtFullInputReportId = 0x11;
inline constexpr uint8_t kUsbOutputReportId = 0x05;
inline constexpr uint8_t kBtOutputReportId = 0x11;

// Output state (host → controller)
struct Ds4Output {
  // Bitfield indicating which fields in this report are valid.
  // BIT(0)=rumble, BIT(1)=lightbar color, BIT(2)=lightbar blink.
  // Mirrors valid_flag0 from the USB/BT output report. Not part of equality.
  uint8_t valid_flags = 0;
  uint8_t rumble_right = 0;  // small motor (right)
  uint8_t rumble_left = 0;   // large motor (left)
  uint8_t lightbar_r = 0;
  uint8_t lightbar_g = 0;
  uint8_t lightbar_b = 0;
  uint8_t flash_on = 0;   // lightbar flash-on time (units: 2.5 ms)
  uint8_t flash_off = 0;  // lightbar flash-off time

  // Compares only the actual output state, not which fields were marked valid.
  [[nodiscard]] bool operator==(const Ds4Output& o) const noexcept {
    return rumble_right == o.rumble_right && rumble_left == o.rumble_left &&
           lightbar_r == o.lightbar_r && lightbar_g == o.lightbar_g &&
           lightbar_b == o.lightbar_b && flash_on == o.flash_on &&
           flash_off == o.flash_off;
  }
};

// Parsing

// Parse a wired USB input report (ID 0x01, 64 bytes).
// Returns nullopt if the data is too short or has the wrong report ID.
[[nodiscard]] std::optional<Ds4State> parse_usb_input_report(
    std::span<const std::byte> bytes) noexcept;

// Parse a Bluetooth input report (ID 0x01 short-form or 0x11 full-form).
// Verifies CRC32 for full BT reports.
// Returns nullopt if the data is malformed or CRC fails.
[[nodiscard]] std::optional<Ds4State> parse_bt_input_report(
    std::span<const std::byte> bytes) noexcept;

// Parse a wired USB output report (ID 0x05, 32 bytes).
// Returns nullopt if the data is too short or has the wrong report ID.
[[nodiscard]] std::optional<Ds4Output> parse_usb_output_report(
    std::span<const std::byte> bytes) noexcept;

// Encoding

// Encode a Ds4State into a full wired USB input report (64 bytes, ID 0x01).
[[nodiscard]] std::array<std::byte, kUsbInputReportTotalLen>
encode_usb_input_report(const Ds4State& state) noexcept;

// Encode a Ds4Output into a BT output report (78 bytes, ID 0x11) with CRC32.
[[nodiscard]] std::array<std::byte, kBtOutputReportTotalLen>
encode_bt_output_report(const Ds4Output& output) noexcept;

}  // namespace ds4
