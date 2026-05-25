#pragma once
// DS4 wired USB HID report descriptor.
// These bytes must exactly match the report descriptor of the real wired DS4
// so that SDL, Steam, and games recognise the fake device correctly.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace gadget {

// Captured from a real wired DS4 v2 (VID 054c, PID 09cc).
extern const std::array<std::byte, 507> kDs4UsbReportDescriptor;

// Wired DS4 USB input report length (bytes, excluding report ID).
inline constexpr std::size_t kUsbInputReportLen = 63;

// Wired DS4 USB input report ID.
inline constexpr std::byte kUsbInputReportId{0x01};

// Wired DS4 USB output report ID.
inline constexpr std::byte kUsbOutputReportId{0x05};

// Return a span over the descriptor bytes.
inline std::span<const std::byte> ds4_usb_report_descriptor() noexcept {
  return std::span<const std::byte>{kDs4UsbReportDescriptor};
}

}  // namespace gadget
