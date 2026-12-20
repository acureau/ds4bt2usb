#include "ds4/ds4_reports.hpp"

#include <algorithm>
#include <cstring>

#include "ds4/crc32.hpp"

// Parses and encodes all DS4 report types. BT full input (0x11, 78 bytes) is
// CRC-verified (seed 0xa1) and remapped to USB layout before parsing. BT output
// (0x11, 78 bytes) has a CRC32 trailer with seed 0xa2. Report byte offsets
// match hid-playstation.c and psdevwiki.com/ps4/DS4-BT.
namespace ds4 {

std::optional<Ds4State> parse_usb_input_report(
    std::span<const std::byte> bytes) noexcept {
  if (bytes.size() < kUsbInputReportTotalLen) return std::nullopt;
  if (static_cast<uint8_t>(bytes[0]) != kUsbInputReportId) return std::nullopt;

  Ds4State s{};
  s.lx = static_cast<uint8_t>(bytes[1]);
  s.ly = static_cast<uint8_t>(bytes[2]);
  s.rx = static_cast<uint8_t>(bytes[3]);
  s.ry = static_cast<uint8_t>(bytes[4]);

  const uint8_t btn0 = static_cast<uint8_t>(bytes[5]);
  s.dpad = static_cast<Ds4State::Dpad>(btn0 & 0x0fu);
  s.square = (btn0 & 0x10u) != 0u;
  s.cross = (btn0 & 0x20u) != 0u;
  s.circle = (btn0 & 0x40u) != 0u;
  s.triangle = (btn0 & 0x80u) != 0u;

  const uint8_t btn1 = static_cast<uint8_t>(bytes[6]);
  s.l1 = (btn1 & 0x01u) != 0u;
  s.r1 = (btn1 & 0x02u) != 0u;
  s.l2_digital = (btn1 & 0x04u) != 0u;  // L2 digital press bit
  s.r2_digital = (btn1 & 0x08u) != 0u;  // R2 digital press bit
  s.share = (btn1 & 0x10u) != 0u;
  s.options = (btn1 & 0x20u) != 0u;
  s.l3 = (btn1 & 0x40u) != 0u;
  s.r3 = (btn1 & 0x80u) != 0u;

  const uint8_t btn2 = static_cast<uint8_t>(bytes[7]);
  s.ps = (btn2 & 0x01u) != 0u;
  s.touchpad_click = (btn2 & 0x02u) != 0u;
  s.counter = static_cast<uint8_t>(btn2 >> 2u);

  s.l2 = static_cast<uint8_t>(bytes[8]);
  s.r2 = static_cast<uint8_t>(bytes[9]);

  s.sensor_timestamp = static_cast<uint16_t>(
      static_cast<uint8_t>(bytes[10]) |
      (static_cast<uint16_t>(static_cast<uint8_t>(bytes[11])) << 8u));
  s.sensor_temp = static_cast<uint8_t>(bytes[12]);

  auto read_i16 = [&](std::size_t off) -> int16_t {
    const uint16_t lo = static_cast<uint8_t>(bytes[off]);
    const uint16_t hi = static_cast<uint8_t>(bytes[off + 1]);
    return static_cast<int16_t>(lo | (hi << 8u));
  };
  s.gyro_x = read_i16(13);
  s.gyro_y = read_i16(15);
  s.gyro_z = read_i16(17);
  s.accel_x = read_i16(19);
  s.accel_y = read_i16(21);
  s.accel_z = read_i16(23);

  s.status = static_cast<uint8_t>(bytes[30]);

  // Parse first touch frame.
  s.touchpad.frame_counter = static_cast<uint8_t>(bytes[34]);

  auto parse_finger = [&](std::size_t base, Ds4TouchFinger& f) {
    const uint8_t contact = static_cast<uint8_t>(bytes[base]);
    f.active = (contact & 0x80u) == 0u;  // inactive bit inverted
    f.id = contact & 0x7fu;
    const uint8_t x_lo = static_cast<uint8_t>(bytes[base + 1]);
    const uint8_t x_hi_y_lo = static_cast<uint8_t>(bytes[base + 2]);
    const uint8_t y_hi = static_cast<uint8_t>(bytes[base + 3]);
    f.x = static_cast<uint16_t>(
        x_lo | static_cast<uint16_t>((x_hi_y_lo & 0x0fu) << 8u));
    f.y = static_cast<uint16_t>((x_hi_y_lo >> 4u) |
                                static_cast<uint16_t>(y_hi << 4u));
  };
  parse_finger(35, s.touchpad.finger[0]);
  parse_finger(39, s.touchpad.finger[1]);

  return s;
}

// BT full input report (0x11): bytes[3..] map to USB bytes[1..]; CRC seed=0xa1.
static constexpr uint8_t kBtInputCrcSeed = 0xa1u;

std::optional<Ds4State> parse_bt_input_report(
    std::span<const std::byte> bytes) noexcept {
  if (bytes.empty()) return std::nullopt;

  if (static_cast<uint8_t>(bytes[0]) == kUsbInputReportId) {
    // Short BT report: same layout as wired USB.
    return parse_usb_input_report(bytes);
  }

  if (static_cast<uint8_t>(bytes[0]) != kBtFullInputReportId)
    return std::nullopt;
  if (bytes.size() < kBtInputReportTotalLen) return std::nullopt;

  // Verify CRC32 over seed + bytes[0..73].
  constexpr std::size_t kCrcDataLen = kBtInputReportTotalLen - 4;
  const std::byte seed{kBtInputCrcSeed};
  uint32_t computed = crc32_update(0u, std::span<const std::byte>(&seed, 1));
  computed = crc32_update(computed, bytes.subspan(0, kCrcDataLen));

  const uint32_t embedded =
      static_cast<uint32_t>(static_cast<uint8_t>(bytes[74])) |
      (static_cast<uint32_t>(static_cast<uint8_t>(bytes[75])) << 8u) |
      (static_cast<uint32_t>(static_cast<uint8_t>(bytes[76])) << 16u) |
      (static_cast<uint32_t>(static_cast<uint8_t>(bytes[77])) << 24u);

  if (computed != embedded) return std::nullopt;  // CRC mismatch

  // The common fields in the BT full report start at byte 3.
  // Map them into a USB-shaped buffer so parse_usb_input_report() can do the
  // work.
  std::array<std::byte, kUsbInputReportTotalLen> usb_buf{};
  usb_buf[0] = std::byte{kUsbInputReportId};
  const std::size_t copy_len =
      std::min(bytes.size() - 3u, kUsbInputReportTotalLen - 1u);
  std::memcpy(&usb_buf[1], &bytes[3], copy_len);
  return parse_usb_input_report(usb_buf);
}

std::optional<Ds4Output> parse_usb_output_report(
    std::span<const std::byte> bytes) noexcept {
  if (bytes.size() < 11) return std::nullopt;
  if (static_cast<uint8_t>(bytes[0]) != kUsbOutputReportId) return std::nullopt;

  Ds4Output out{};
  out.valid_flags = static_cast<uint8_t>(bytes[1]);  // valid_flag0
  out.rumble_right = static_cast<uint8_t>(bytes[4]);
  out.rumble_left = static_cast<uint8_t>(bytes[5]);
  out.lightbar_r = static_cast<uint8_t>(bytes[6]);
  out.lightbar_g = static_cast<uint8_t>(bytes[7]);
  out.lightbar_b = static_cast<uint8_t>(bytes[8]);
  out.flash_on = static_cast<uint8_t>(bytes[9]);
  out.flash_off = static_cast<uint8_t>(bytes[10]);
  return out;
}

std::array<std::byte, kUsbInputReportTotalLen> encode_usb_input_report(
    const Ds4State& s) noexcept {
  std::array<std::byte, kUsbInputReportTotalLen> buf{};

  buf[0] = std::byte{kUsbInputReportId};
  buf[1] = std::byte{s.lx};
  buf[2] = std::byte{s.ly};
  buf[3] = std::byte{s.rx};
  buf[4] = std::byte{s.ry};

  uint8_t btn0 = static_cast<uint8_t>(s.dpad) & 0x0fu;
  if (s.square) btn0 |= 0x10u;
  if (s.cross) btn0 |= 0x20u;
  if (s.circle) btn0 |= 0x40u;
  if (s.triangle) btn0 |= 0x80u;
  buf[5] = std::byte{btn0};

  uint8_t btn1 = 0;
  if (s.l1) btn1 |= 0x01u;
  if (s.r1) btn1 |= 0x02u;
  if (s.l2_digital) btn1 |= 0x04u;  // L2 digital press bit
  if (s.r2_digital) btn1 |= 0x08u;  // R2 digital press bit
  if (s.share) btn1 |= 0x10u;
  if (s.options) btn1 |= 0x20u;
  if (s.l3) btn1 |= 0x40u;
  if (s.r3) btn1 |= 0x80u;
  buf[6] = std::byte{btn1};

  uint8_t btn2 = 0;
  if (s.ps) btn2 |= 0x01u;
  if (s.touchpad_click) btn2 |= 0x02u;
  btn2 |= static_cast<uint8_t>((s.counter & 0x3fu) << 2u);
  buf[7] = std::byte{btn2};

  buf[8] = std::byte{s.l2};
  buf[9] = std::byte{s.r2};

  buf[10] = std::byte{static_cast<uint8_t>(s.sensor_timestamp & 0xffu)};
  buf[11] = std::byte{static_cast<uint8_t>(s.sensor_timestamp >> 8u)};
  buf[12] = std::byte{s.sensor_temp};

  auto write_i16 = [&](std::size_t off, int16_t v) {
    const uint16_t u = static_cast<uint16_t>(v);
    buf[off] = std::byte{static_cast<uint8_t>(u & 0xffu)};
    buf[off + 1] = std::byte{static_cast<uint8_t>(u >> 8u)};
  };
  write_i16(13, s.gyro_x);
  write_i16(15, s.gyro_y);
  write_i16(17, s.gyro_z);
  write_i16(19, s.accel_x);
  write_i16(21, s.accel_y);
  write_i16(23, s.accel_z);

  buf[30] = std::byte{s.status};

  auto finger_has_data = [](const Ds4TouchFinger& f) {
    return f.active || f.id != 0u || f.x != 0u || f.y != 0u;
  };

  const bool has_touch_report = s.touchpad.frame_counter != 0u ||
                                finger_has_data(s.touchpad.finger[0]) ||
                                finger_has_data(s.touchpad.finger[1]);

  // Touch frame. Idle wired DS4 reports commonly leave num_touch_reports at
  // zero but still mark the resident finger slots inactive.
  buf[33] = std::byte{static_cast<uint8_t>(has_touch_report ? 1u : 0u)};
  buf[34] = std::byte{s.touchpad.frame_counter};

  auto write_finger = [&](std::size_t base, const Ds4TouchFinger& f) {
    const uint8_t contact =
        static_cast<uint8_t>(f.id & 0x7fu) | (f.active ? 0x00u : 0x80u);
    buf[base] = std::byte{contact};
    buf[base + 1] = std::byte{static_cast<uint8_t>(f.x & 0xffu)};
    buf[base + 2] = std::byte{
        static_cast<uint8_t>(static_cast<uint8_t>((f.x >> 8u) & 0x0fu) |
                             static_cast<uint8_t>((f.y & 0x0fu) << 4u))};
    buf[base + 3] = std::byte{static_cast<uint8_t>(f.y >> 4u)};
  };
  buf[35] = std::byte{0x80u};
  buf[39] = std::byte{0x80u};
  buf[44] = std::byte{0x80u};
  buf[48] = std::byte{0x80u};
  buf[53] = std::byte{0x80u};
  buf[57] = std::byte{0x80u};
  buf[62] = std::byte{0x80u};

  write_finger(35, s.touchpad.finger[0]);
  write_finger(39, s.touchpad.finger[1]);

  return buf;
}

// BT output report (0x11): CRC32 with seed 0xa2 appended at bytes[74..77].
static constexpr uint8_t kBtOutputCrcSeed = 0xa2u;
static constexpr std::size_t kBtOutputCrcOffset = kBtOutputReportTotalLen - 4u;

std::array<std::byte, kBtOutputReportTotalLen> encode_bt_output_report(
    const Ds4Output& out) noexcept {
  std::array<std::byte, kBtOutputReportTotalLen> buf{};

  buf[0] = std::byte{kBtOutputReportId};
  buf[1] = std::byte{0xC0u};  // hw_control
  buf[2] = std::byte{0x00u};  // audio_control
  buf[3] = std::byte{0x07u};  // valid_flag0: rumble | lightbar | blink
  buf[6] = std::byte{out.rumble_right};
  buf[7] = std::byte{out.rumble_left};
  buf[8] = std::byte{out.lightbar_r};
  buf[9] = std::byte{out.lightbar_g};
  buf[10] = std::byte{out.lightbar_b};
  buf[11] = std::byte{out.flash_on};
  buf[12] = std::byte{out.flash_off};
  // bytes 13-73 remain zero

  // CRC32: seed byte prepended, then all report bytes except the CRC trailer.
  const std::byte seed{kBtOutputCrcSeed};
  uint32_t crc = crc32_update(0u, std::span<const std::byte>(&seed, 1));
  crc = crc32_update(
      crc, std::span<const std::byte>(buf.data(), kBtOutputCrcOffset));

  buf[kBtOutputCrcOffset] = std::byte{static_cast<uint8_t>(crc & 0xffu)};
  buf[kBtOutputCrcOffset + 1] =
      std::byte{static_cast<uint8_t>((crc >> 8u) & 0xffu)};
  buf[kBtOutputCrcOffset + 2] =
      std::byte{static_cast<uint8_t>((crc >> 16u) & 0xffu)};
  buf[kBtOutputCrcOffset + 3] =
      std::byte{static_cast<uint8_t>((crc >> 24u) & 0xffu)};

  return buf;
}

}  // namespace ds4
