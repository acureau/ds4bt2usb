// Comprehensive self-contained test runner for DS4 report parsing and encoding.
// No external test framework; uses assert-style macros.
// Run via: ./build/report_parse_tests

#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>

#include "ds4/crc32.hpp"
#include "ds4/ds4_output.hpp"
#include "ds4/ds4_reports.hpp"
#include "ds4/ds4_state.hpp"

#define TEST(name) static void test_##name()
#define RUN(name)                     \
  do {                                \
    test_##name();                    \
    std::printf("PASS  " #name "\n"); \
  } while (false)

// Helpers

// Embed a valid CRC32 into a 78-byte BT input report (seed = 0xA1).
// Call after filling bytes[0..73]; this writes CRC into bytes[74..77].
static void stamp_bt_crc(std::array<std::byte, 78>& buf) {
  const std::byte seed{0xa1u};
  uint32_t crc = ds4::crc32_update(0u, std::span<const std::byte>(&seed, 1));
  crc = ds4::crc32_update(crc, std::span<const std::byte>(buf.data(), 74));
  buf[74] = std::byte{static_cast<uint8_t>(crc & 0xffu)};
  buf[75] = std::byte{static_cast<uint8_t>((crc >> 8u) & 0xffu)};
  buf[76] = std::byte{static_cast<uint8_t>((crc >> 16u) & 0xffu)};
  buf[77] = std::byte{static_cast<uint8_t>((crc >> 24u) & 0xffu)};
}

// Build a neutral 78-byte BT full input report (ID 0x11) with valid CRC.
// BT full layout:
//   byte[0]  = 0x11 (report ID)
//   byte[1]  = 0x01 (BT header)
//   byte[2]  = 0x00 (reserved)
//   byte[3]  = LX (=128 neutral)
//   byte[4]  = LY (=128 neutral)
//   byte[5]  = RX (=128 neutral)
//   byte[6]  = RY (=128 neutral)
//   byte[7]  = buttons[0]  (dpad neutral = 0x08, no face buttons)
//   byte[8]  = buttons[1]  (shoulder/stick buttons)
//   byte[9]  = buttons[2]  (PS, touchpad click, counter)
//   byte[10] = L2 analog
//   byte[11] = R2 analog
//   bytes[3..73] map to USB report bytes[1..71] after the 3-byte BT header.
static std::array<std::byte, 78> make_neutral_bt_report() {
  std::array<std::byte, 78> buf{};
  buf[0] = std::byte{0x11u};  // report ID
  buf[1] = std::byte{0x01u};  // BT header
  buf[2] = std::byte{0x00u};
  buf[3] = std::byte{128};    // LX centred
  buf[4] = std::byte{128};    // LY centred
  buf[5] = std::byte{128};    // RX centred
  buf[6] = std::byte{128};    // RY centred
  buf[7] = std::byte{0x08u};  // dpad neutral (hat = 8), no face buttons
  // everything else zero
  stamp_bt_crc(buf);
  return buf;
}

// Section 1: existing tests (kept for regression)

TEST(neutral_encode_round_trip) {
  ds4::Ds4State neutral = ds4::ds4_neutral();
  auto report = ds4::encode_usb_input_report(neutral);

  assert(report[0] == std::byte{0x01});              // Report ID
  assert(report[1] == std::byte{128});               // LX centred
  assert(report[2] == std::byte{128});               // LY centred
  assert(report[3] == std::byte{128});               // RX centred
  assert(report[4] == std::byte{128});               // RY centred
  assert(static_cast<uint8_t>(report[5]) == 0x08u);  // dpad neutral = 8
  assert(report[6] == std::byte{0});                 // no shoulder buttons
  assert(report[8] == std::byte{0});                 // L2 = 0
  assert(report[9] == std::byte{0});                 // R2 = 0
  assert(report[30] == std::byte{0});                // status byte zero
  // Touchpad fingers: both inactive (bit7=1)
  assert(static_cast<uint8_t>(report[35]) == 0x80u);  // finger0 inactive
  assert(static_cast<uint8_t>(report[39]) == 0x80u);  // finger1 inactive
}

TEST(usb_parse_report_id_check) {
  std::array<std::byte, 64> buf{};
  buf[0] = std::byte{0x02};  // wrong ID
  auto result = ds4::parse_usb_input_report(buf);
  assert(!result.has_value());
}

TEST(usb_parse_short_buffer) {
  std::array<std::byte, 10> buf{};
  buf[0] = std::byte{0x01};
  auto result = ds4::parse_usb_input_report(
      std::span<const std::byte>{buf.data(), buf.size()});
  assert(!result.has_value());
}

TEST(usb_parse_cross_button) {
  auto report = ds4::encode_usb_input_report(ds4::ds4_neutral());
  report[5] = report[5] | std::byte{0x20u};  // cross = bit5 of byte5
  auto result = ds4::parse_usb_input_report(report);
  assert(result.has_value());
  assert(result->cross == true);
  assert(result->square == false);
}

TEST(usb_parse_dpad_up) {
  ds4::Ds4State s = ds4::ds4_neutral();
  s.dpad = ds4::Ds4State::Dpad::Up;
  auto report = ds4::encode_usb_input_report(s);
  auto result = ds4::parse_usb_input_report(report);
  assert(result.has_value());
  assert(result->dpad == ds4::Ds4State::Dpad::Up);
}

TEST(usb_parse_touchpad) {
  ds4::Ds4State s = ds4::ds4_neutral();
  s.touchpad.frame_counter = 5;
  s.touchpad.finger[0].active = true;
  s.touchpad.finger[0].id = 1;
  s.touchpad.finger[0].x = 960;
  s.touchpad.finger[0].y = 471;
  auto report = ds4::encode_usb_input_report(s);
  auto result = ds4::parse_usb_input_report(report);
  assert(result.has_value());
  assert(result->touchpad.frame_counter == 5u);
  assert(result->touchpad.finger[0].active == true);
  assert(result->touchpad.finger[0].id == 1u);
  assert(result->touchpad.finger[0].x == 960u);
  assert(result->touchpad.finger[0].y == 471u);
  assert(result->touchpad.finger[1].active == false);
}

TEST(crc32_known_value) {
  // CRC32 of "123456789" = 0xCBF43926 (ISO 3309 / ITU-T V.42)
  const char* data = "123456789";
  auto span =
      std::span<const std::byte>(reinterpret_cast<const std::byte*>(data), 9);
  assert(ds4::crc32(span) == 0xCBF43926u);
}

TEST(usb_output_parse) {
  std::array<std::byte, 32> buf{};
  buf[0] = std::byte{0x05};
  buf[1] = std::byte{0x07};  // valid_flag0
  buf[4] = std::byte{0x50};  // motor_right (rumble_right)
  buf[5] = std::byte{0x80};  // motor_left  (rumble_left)
  buf[6] = std::byte{0x00};  // lightbar R
  buf[7] = std::byte{0xff};  // lightbar G
  buf[8] = std::byte{0x00};  // lightbar B
  auto result = ds4::parse_usb_output_report(
      std::span<const std::byte>{buf.data(), buf.size()});
  assert(result.has_value());
  assert(result->rumble_right == 0x50u);
  assert(result->rumble_left == 0x80u);
  assert(result->lightbar_g == 0xffu);
  assert(result->lightbar_r == 0x00u);
}

TEST(bt_output_crc) {
  ds4::Ds4Output out{};
  out.lightbar_b = 200;
  auto report = ds4::encode_bt_output_report(out);
  assert(report.size() == 78u);
  assert(report[0] == std::byte{0x11});

  const std::byte seed{0xa2};
  uint32_t crc = ds4::crc32_update(0u, std::span<const std::byte>(&seed, 1));
  crc = ds4::crc32_update(crc, std::span<const std::byte>(report.data(), 74));

  const uint32_t embedded =
      static_cast<uint32_t>(static_cast<uint8_t>(report[74])) |
      (static_cast<uint32_t>(static_cast<uint8_t>(report[75])) << 8u) |
      (static_cast<uint32_t>(static_cast<uint8_t>(report[76])) << 16u) |
      (static_cast<uint32_t>(static_cast<uint8_t>(report[77])) << 24u);

  assert(crc == embedded);
  assert(static_cast<uint8_t>(report[10]) == 200u);  // lightbar_b at byte 10
}

// Section 2: L2/R2 digital bit fix (new — was previously a bug)

TEST(usb_parse_l2_digital_bit) {
  // Bit 2 of buttons[1] (byte 6) = L2 digital press.
  // Must be round-tripped through encode/parse.
  ds4::Ds4State s = ds4::ds4_neutral();
  s.l2_digital = true;
  auto report = ds4::encode_usb_input_report(s);
  assert((static_cast<uint8_t>(report[6]) & 0x04u) != 0u);  // bit 2 set
  assert((static_cast<uint8_t>(report[6]) & 0x08u) == 0u);  // bit 3 clear
  auto result = ds4::parse_usb_input_report(report);
  assert(result.has_value());
  assert(result->l2_digital == true);
  assert(result->r2_digital == false);
}

TEST(usb_parse_r2_digital_bit) {
  ds4::Ds4State s = ds4::ds4_neutral();
  s.r2_digital = true;
  auto report = ds4::encode_usb_input_report(s);
  assert((static_cast<uint8_t>(report[6]) & 0x08u) != 0u);  // bit 3 set
  assert((static_cast<uint8_t>(report[6]) & 0x04u) == 0u);  // bit 2 clear
  auto result = ds4::parse_usb_input_report(report);
  assert(result.has_value());
  assert(result->r2_digital == true);
  assert(result->l2_digital == false);
}

TEST(usb_parse_l2_r2_digital_both) {
  ds4::Ds4State s = ds4::ds4_neutral();
  s.l2_digital = true;
  s.r2_digital = true;
  auto report = ds4::encode_usb_input_report(s);
  assert((static_cast<uint8_t>(report[6]) & 0x0cu) == 0x0cu);  // bits 2+3 set
  auto result = ds4::parse_usb_input_report(report);
  assert(result.has_value());
  assert(result->l2_digital == true);
  assert(result->r2_digital == true);
}

TEST(usb_parse_l2_digital_does_not_bleed) {
  // Setting l2_digital must not affect l1 (bit 0), r1 (bit 1), or any
  // bit in buttons[0] or buttons[2].
  ds4::Ds4State s = ds4::ds4_neutral();
  s.l2_digital = true;
  auto report = ds4::encode_usb_input_report(s);
  // buttons[0] (byte 5): only dpad neutral bits
  assert(static_cast<uint8_t>(report[5]) == 0x08u);
  // buttons[1] (byte 6): only bit 2 set (l2_digital)
  assert(static_cast<uint8_t>(report[6]) == 0x04u);
  // buttons[2] (byte 7): only counter=0 (zero)
  assert(static_cast<uint8_t>(report[7]) == 0x00u);
}

TEST(neutral_l2_r2_digital_false) {
  // In neutral state, l2_digital and r2_digital must be false.
  ds4::Ds4State neutral = ds4::ds4_neutral();
  assert(neutral.l2_digital == false);
  assert(neutral.r2_digital == false);
  // Encoded report byte 6 must have bits 2+3 clear.
  auto report = ds4::encode_usb_input_report(neutral);
  assert((static_cast<uint8_t>(report[6]) & 0x0cu) == 0u);
}

// Section 3: All individual buttons round-trip

TEST(usb_parse_all_face_buttons) {
  struct {
    bool ds4::Ds4State::* field;
    const char* name;
  } cases[] = {
      {&ds4::Ds4State::square, "square"},
      {&ds4::Ds4State::cross, "cross"},
      {&ds4::Ds4State::circle, "circle"},
      {&ds4::Ds4State::triangle, "triangle"},
  };
  for (const auto& tc : cases) {
    ds4::Ds4State s = ds4::ds4_neutral();
    s.*tc.field = true;
    auto report = ds4::encode_usb_input_report(s);
    auto result = ds4::parse_usb_input_report(report);
    assert(result.has_value());
    assert(result.value().*tc.field == true);
    // Other face buttons must remain false.
    for (const auto& other : cases) {
      if (other.field != tc.field) assert(result.value().*other.field == false);
    }
    (void)tc.name;
  }
}

TEST(usb_parse_all_shoulder_buttons) {
  struct {
    bool ds4::Ds4State::* field;
  } cases[] = {
      {&ds4::Ds4State::l1},         {&ds4::Ds4State::r1},
      {&ds4::Ds4State::l2_digital}, {&ds4::Ds4State::r2_digital},
      {&ds4::Ds4State::share},      {&ds4::Ds4State::options},
      {&ds4::Ds4State::l3},         {&ds4::Ds4State::r3},
      {&ds4::Ds4State::ps},         {&ds4::Ds4State::touchpad_click},
  };
  for (const auto& tc : cases) {
    ds4::Ds4State s = ds4::ds4_neutral();
    s.*tc.field = true;
    auto report = ds4::encode_usb_input_report(s);
    auto result = ds4::parse_usb_input_report(report);
    assert(result.has_value());
    assert(result.value().*tc.field == true);
  }
}

TEST(usb_parse_all_buttons_simultaneously) {
  // All buttons pressed at once must survive encode→parse.
  ds4::Ds4State s = ds4::ds4_neutral();
  s.square = s.cross = s.circle = s.triangle = true;
  s.l1 = s.r1 = s.l2_digital = s.r2_digital = true;
  s.share = s.options = s.l3 = s.r3 = s.ps = s.touchpad_click = true;
  auto report = ds4::encode_usb_input_report(s);
  auto result = ds4::parse_usb_input_report(report);
  assert(result.has_value());
  assert(result->square && result->cross && result->circle && result->triangle);
  assert(result->l1 && result->r1 && result->l2_digital && result->r2_digital);
  assert(result->share && result->options && result->l3 && result->r3);
  assert(result->ps && result->touchpad_click);
}

// Section 4: D-pad all values

TEST(usb_parse_all_dpad_values) {
  const std::pair<uint8_t, ds4::Ds4State::Dpad> cases[] = {
      {0, ds4::Ds4State::Dpad::Up},      {1, ds4::Ds4State::Dpad::UpRight},
      {2, ds4::Ds4State::Dpad::Right},   {3, ds4::Ds4State::Dpad::DownRight},
      {4, ds4::Ds4State::Dpad::Down},    {5, ds4::Ds4State::Dpad::DownLeft},
      {6, ds4::Ds4State::Dpad::Left},    {7, ds4::Ds4State::Dpad::UpLeft},
      {8, ds4::Ds4State::Dpad::Neutral},
  };
  for (const auto& [raw_val, expected] : cases) {
    ds4::Ds4State s = ds4::ds4_neutral();
    s.dpad = expected;
    auto report = ds4::encode_usb_input_report(s);
    // Verify raw bit pattern in buttons[0] lower nibble.
    assert((static_cast<uint8_t>(report[5]) & 0x0fu) == raw_val);
    // Verify parse-back.
    auto result = ds4::parse_usb_input_report(report);
    assert(result.has_value());
    assert(result->dpad == expected);
  }
}

TEST(usb_parse_dpad_does_not_affect_face_buttons) {
  // Setting only the dpad must leave all face buttons false.
  for (uint8_t v = 0; v <= 8; ++v) {
    ds4::Ds4State s = ds4::ds4_neutral();
    s.dpad = static_cast<ds4::Ds4State::Dpad>(v);
    auto report = ds4::encode_usb_input_report(s);
    auto result = ds4::parse_usb_input_report(report);
    assert(result.has_value());
    assert(!result->square && !result->cross && !result->circle &&
           !result->triangle);
  }
}

// Section 5: Analog axes and triggers

TEST(usb_parse_all_axis_extremes) {
  const uint8_t vals[] = {0, 1, 127, 128, 129, 254, 255};
  for (uint8_t v : vals) {
    ds4::Ds4State s = ds4::ds4_neutral();
    s.lx = v;
    s.ly = static_cast<uint8_t>(255 - v);
    s.rx = static_cast<uint8_t>((v + 64) % 256);
    s.ry = static_cast<uint8_t>((v + 128) % 256);
    s.l2 = v;
    s.r2 = static_cast<uint8_t>(255 - v);
    auto report = ds4::encode_usb_input_report(s);
    auto result = ds4::parse_usb_input_report(report);
    assert(result.has_value());
    assert(result->lx == v);
    assert(result->ly == static_cast<uint8_t>(255 - v));
    assert(result->rx == static_cast<uint8_t>((v + 64) % 256));
    assert(result->ry == static_cast<uint8_t>((v + 128) % 256));
    assert(result->l2 == v);
    assert(result->r2 == static_cast<uint8_t>(255 - v));
  }
}

// Section 6: IMU fields

TEST(usb_parse_imu_extremes) {
  ds4::Ds4State s = ds4::ds4_neutral();
  s.gyro_x = INT16_MAX;  //  32767
  s.gyro_y = INT16_MIN;  // -32768
  s.gyro_z = -1;
  s.accel_x = 0;
  s.accel_y = 1;
  s.accel_z = -32767;
  auto report = ds4::encode_usb_input_report(s);
  auto result = ds4::parse_usb_input_report(report);
  assert(result.has_value());
  assert(result->gyro_x == INT16_MAX);
  assert(result->gyro_y == INT16_MIN);
  assert(result->gyro_z == -1);
  assert(result->accel_x == 0);
  assert(result->accel_y == 1);
  assert(result->accel_z == -32767);
}

TEST(usb_parse_imu_little_endian) {
  // Verify gyro_x = 0x0102 is stored LE at bytes 13-14 of the report.
  ds4::Ds4State s = ds4::ds4_neutral();
  s.gyro_x = 0x0102;
  auto report = ds4::encode_usb_input_report(s);
  assert(static_cast<uint8_t>(report[13]) == 0x02u);  // lo byte
  assert(static_cast<uint8_t>(report[14]) == 0x01u);  // hi byte
  auto result = ds4::parse_usb_input_report(report);
  assert(result.has_value());
  assert(result->gyro_x == 0x0102);
}

// Section 7: Sensor timestamp and counter

TEST(usb_parse_sensor_timestamp) {
  ds4::Ds4State s = ds4::ds4_neutral();
  s.sensor_timestamp = 0xABCD;
  auto report = ds4::encode_usb_input_report(s);
  // Little-endian: lo at byte 10, hi at byte 11.
  assert(static_cast<uint8_t>(report[10]) == 0xCDu);
  assert(static_cast<uint8_t>(report[11]) == 0xABu);
  auto result = ds4::parse_usb_input_report(report);
  assert(result.has_value());
  assert(result->sensor_timestamp == 0xABCDu);
}

TEST(usb_parse_sensor_timestamp_zero_and_max) {
  for (uint16_t ts : {uint16_t{0}, uint16_t{0xFFFFu}}) {
    ds4::Ds4State s = ds4::ds4_neutral();
    s.sensor_timestamp = ts;
    auto report = ds4::encode_usb_input_report(s);
    auto result = ds4::parse_usb_input_report(report);
    assert(result.has_value());
    assert(result->sensor_timestamp == ts);
  }
}

TEST(usb_parse_counter_all_values) {
  // counter is bits 7:2 of buttons[2] (byte 7); range 0–63.
  for (uint8_t count = 0; count < 64u; ++count) {
    ds4::Ds4State s = ds4::ds4_neutral();
    s.counter = count;
    auto report = ds4::encode_usb_input_report(s);
    // The bits 7:2 of byte 7 should equal the counter.
    assert((static_cast<uint8_t>(report[7]) >> 2u) == count);
    auto result = ds4::parse_usb_input_report(report);
    assert(result.has_value());
    assert(result->counter == count);
  }
}

TEST(usb_parse_counter_does_not_bleed_into_ps_tpad) {
  // A non-zero counter must not set ps or touchpad_click.
  ds4::Ds4State s = ds4::ds4_neutral();
  s.counter = 63;
  auto report = ds4::encode_usb_input_report(s);
  auto result = ds4::parse_usb_input_report(report);
  assert(result.has_value());
  assert(result->counter == 63u);
  assert(result->ps == false);
  assert(result->touchpad_click == false);
}

// Section 8: Status byte

TEST(usb_parse_status_byte) {
  ds4::Ds4State s = ds4::ds4_neutral();
  // battery level 7 (bits 3:0), USB connected (bit 4), headphone (bit 5)
  s.status = 0x37u;  // 0b0011_0111 = battery=7, usb=1, headphone=1
  auto report = ds4::encode_usb_input_report(s);
  assert(static_cast<uint8_t>(report[30]) == 0x37u);
  auto result = ds4::parse_usb_input_report(report);
  assert(result.has_value());
  assert(result->battery_level() == 7u);
  assert(result->usb_connected() == true);
  assert(result->headphone_connected() == true);
}

TEST(usb_parse_status_battery_only) {
  ds4::Ds4State s = ds4::ds4_neutral();
  s.status = 0x0Au;  // battery = 10, no USB, no headphone
  auto report = ds4::encode_usb_input_report(s);
  auto result = ds4::parse_usb_input_report(report);
  assert(result.has_value());
  assert(result->battery_level() == 10u);
  assert(result->usb_connected() == false);
  assert(result->headphone_connected() == false);
}

// Section 9: Touchpad 12-bit coordinate encoding

TEST(usb_parse_touchpad_12bit_boundary) {
  // Touchpad: X range [0, 1919], Y range [0, 942].
  const struct {
    uint16_t x;
    uint16_t y;
  } cases[] = {
      {0, 0},     {1919, 0},   {0, 942}, {1919, 942},  // both at maximum
      {960, 471},                                      // midpoint
      {1, 1},     {1918, 941},
  };
  for (const auto& c : cases) {
    ds4::Ds4State s = ds4::ds4_neutral();
    s.touchpad.finger[0].active = true;
    s.touchpad.finger[0].id = 3;
    s.touchpad.finger[0].x = c.x;
    s.touchpad.finger[0].y = c.y;
    auto report = ds4::encode_usb_input_report(s);
    auto result = ds4::parse_usb_input_report(report);
    assert(result.has_value());
    assert(result->touchpad.finger[0].x == c.x);
    assert(result->touchpad.finger[0].y == c.y);
  }
}

TEST(usb_parse_touchpad_x_max_encoding) {
  // X=1919 = 0x77F: lo=0x7F, hi_bits=0x7.
  ds4::Ds4State s = ds4::ds4_neutral();
  s.touchpad.finger[0].active = true;
  s.touchpad.finger[0].x = 1919;
  s.touchpad.finger[0].y = 0;
  auto report = ds4::encode_usb_input_report(s);
  // finger[0] base offset = 35; x_lo at 36, packed at 37, y_hi at 38.
  assert(static_cast<uint8_t>(report[36]) == 0x7Fu);           // X lo byte
  assert((static_cast<uint8_t>(report[37]) & 0x0Fu) == 0x7u);  // X hi nibble
  auto result = ds4::parse_usb_input_report(report);
  assert(result.has_value());
  assert(result->touchpad.finger[0].x == 1919u);
}

TEST(usb_parse_touchpad_two_fingers) {
  ds4::Ds4State s = ds4::ds4_neutral();
  s.touchpad.finger[0].active = true;
  s.touchpad.finger[0].id = 1;
  s.touchpad.finger[0].x = 100;
  s.touchpad.finger[0].y = 200;
  s.touchpad.finger[1].active = true;
  s.touchpad.finger[1].id = 2;
  s.touchpad.finger[1].x = 1800;
  s.touchpad.finger[1].y = 900;
  auto report = ds4::encode_usb_input_report(s);
  auto result = ds4::parse_usb_input_report(report);
  assert(result.has_value());
  assert(result->touchpad.finger[0].x == 100u);
  assert(result->touchpad.finger[0].y == 200u);
  assert(result->touchpad.finger[1].x == 1800u);
  assert(result->touchpad.finger[1].y == 900u);
}

TEST(usb_parse_touchpad_inactive_id_preserved) {
  // An inactive finger should have its id preserved and active=false.
  ds4::Ds4State s = ds4::ds4_neutral();
  s.touchpad.finger[0].active = false;
  s.touchpad.finger[0].id = 5;
  auto report = ds4::encode_usb_input_report(s);
  auto result = ds4::parse_usb_input_report(report);
  assert(result.has_value());
  assert(result->touchpad.finger[0].active == false);
  assert(result->touchpad.finger[0].id == 5u);
}

// Section 10: Round-trip symmetry and determinism

TEST(round_trip_neutral_deterministic) {
  ds4::Ds4State neutral = ds4::ds4_neutral();
  auto r1 = ds4::encode_usb_input_report(neutral);
  auto r2 = ds4::encode_usb_input_report(neutral);
  assert(r1 == r2);
}

TEST(round_trip_l2_r2_digital_survives) {
  ds4::Ds4State s = ds4::ds4_neutral();
  s.l2 = 128;
  s.r2 = 200;
  s.l2_digital = true;
  s.r2_digital = false;
  auto report = ds4::encode_usb_input_report(s);
  auto result = ds4::parse_usb_input_report(report);
  assert(result.has_value());
  assert(result->l2 == 128u);
  assert(result->r2 == 200u);
  assert(result->l2_digital == true);
  assert(result->r2_digital == false);
}

TEST(round_trip_touchpad_frame_counter) {
  ds4::Ds4State s = ds4::ds4_neutral();
  s.touchpad.frame_counter = 255;
  auto report = ds4::encode_usb_input_report(s);
  auto result = ds4::parse_usb_input_report(report);
  assert(result.has_value());
  assert(result->touchpad.frame_counter == 255u);
}

TEST(usb_parse_exactly_minimum_size) {
  // Exactly 64 bytes with correct ID must succeed.
  std::array<std::byte, 64> buf{};
  buf[0] = std::byte{0x01u};
  buf[1] = std::byte{128};     // LX
  buf[2] = std::byte{128};     // LY
  buf[3] = std::byte{128};     // RX
  buf[4] = std::byte{128};     // RY
  buf[5] = std::byte{0x08u};   // dpad neutral
  buf[35] = std::byte{0x80u};  // finger0 inactive
  buf[39] = std::byte{0x80u};  // finger1 inactive
  auto result = ds4::parse_usb_input_report(buf);
  assert(result.has_value());
}

// Section 11: BT full input report (0x11)

TEST(bt_parse_short_0x01_report) {
  // A BT short-form report (ID=0x01, same as USB) must be accepted.
  ds4::Ds4State s = ds4::ds4_neutral();
  s.cross = true;
  auto usb_report = ds4::encode_usb_input_report(s);
  // Pass the 64-byte USB-shaped buffer directly to the BT parser.
  auto result = ds4::parse_bt_input_report(usb_report);
  assert(result.has_value());
  assert(result->cross == true);
}

TEST(bt_parse_neutral_0x11) {
  auto buf = make_neutral_bt_report();
  auto result = ds4::parse_bt_input_report(buf);
  assert(result.has_value());
  assert(result->lx == 128u);
  assert(result->ly == 128u);
  assert(result->rx == 128u);
  assert(result->ry == 128u);
  assert(result->dpad == ds4::Ds4State::Dpad::Neutral);
  assert(result->cross == false);
  assert(result->l2 == 0u);
}

TEST(bt_parse_crc_failure) {
  auto buf = make_neutral_bt_report();
  buf[74] = buf[74] ^ std::byte{0xFFu};  // corrupt first CRC byte
  auto result = ds4::parse_bt_input_report(buf);
  assert(!result.has_value());
}

TEST(bt_parse_crc_failure_last_byte) {
  auto buf = make_neutral_bt_report();
  buf[77] = buf[77] ^ std::byte{0x01u};  // corrupt last CRC byte
  auto result = ds4::parse_bt_input_report(buf);
  assert(!result.has_value());
}

TEST(bt_parse_wrong_report_id) {
  auto buf = make_neutral_bt_report();
  buf[0] = std::byte{0x10u};  // wrong ID (not 0x01 or 0x11)
  auto result = ds4::parse_bt_input_report(buf);
  assert(!result.has_value());
}

TEST(bt_parse_too_short) {
  // A 77-byte buffer with ID=0x11 must be rejected (needs 78).
  auto full = make_neutral_bt_report();
  auto result =
      ds4::parse_bt_input_report(std::span<const std::byte>{full.data(), 77});
  assert(!result.has_value());
}

TEST(bt_parse_empty) {
  auto result = ds4::parse_bt_input_report(std::span<const std::byte>{});
  assert(!result.has_value());
}

TEST(bt_parse_cross_button_in_0x11) {
  // cross is bit 5 of buttons[0].
  // In BT 0x11: buttons[0] is at byte[7] (= USB byte[5] after remapping).
  auto buf = make_neutral_bt_report();
  buf[7] = std::byte{0x08u | 0x20u};  // dpad neutral (8) | cross (bit5)
  stamp_bt_crc(buf);
  auto result = ds4::parse_bt_input_report(buf);
  assert(result.has_value());
  assert(result->cross == true);
  assert(result->square == false);
}

TEST(bt_parse_all_dpad_in_0x11) {
  const std::pair<uint8_t, ds4::Ds4State::Dpad> cases[] = {
      {0, ds4::Ds4State::Dpad::Up},      {2, ds4::Ds4State::Dpad::Right},
      {4, ds4::Ds4State::Dpad::Down},    {6, ds4::Ds4State::Dpad::Left},
      {8, ds4::Ds4State::Dpad::Neutral},
  };
  for (const auto& [raw, expected] : cases) {
    auto buf = make_neutral_bt_report();
    buf[7] = std::byte{raw};  // set dpad value in buttons[0]
    stamp_bt_crc(buf);
    auto result = ds4::parse_bt_input_report(buf);
    assert(result.has_value());
    assert(result->dpad == expected);
  }
}

TEST(bt_parse_l1_r1_in_0x11) {
  // L1=bit0, R1=bit1 of buttons[1]. In BT: byte[8].
  auto buf = make_neutral_bt_report();
  buf[8] = std::byte{0x03u};  // L1 | R1
  stamp_bt_crc(buf);
  auto result = ds4::parse_bt_input_report(buf);
  assert(result.has_value());
  assert(result->l1 == true);
  assert(result->r1 == true);
}

TEST(bt_parse_l2_r2_digital_in_0x11) {
  // L2dig=bit2, R2dig=bit3 of buttons[1]. In BT: byte[8].
  auto buf = make_neutral_bt_report();
  buf[8] = std::byte{0x0cu};  // L2dig | R2dig
  stamp_bt_crc(buf);
  auto result = ds4::parse_bt_input_report(buf);
  assert(result.has_value());
  assert(result->l2_digital == true);
  assert(result->r2_digital == true);
}

TEST(bt_parse_l2_analog_in_0x11) {
  // L2 analog is at BT byte[10] (= USB byte[8] = l2 analog).
  auto buf = make_neutral_bt_report();
  buf[10] = std::byte{0xC0u};
  stamp_bt_crc(buf);
  auto result = ds4::parse_bt_input_report(buf);
  assert(result.has_value());
  assert(result->l2 == 0xC0u);
}

TEST(bt_parse_axes_in_0x11) {
  // LX at byte[3], LY at byte[4], RX at byte[5], RY at byte[6].
  auto buf = make_neutral_bt_report();
  buf[3] = std::byte{10};
  buf[4] = std::byte{20};
  buf[5] = std::byte{30};
  buf[6] = std::byte{40};
  stamp_bt_crc(buf);
  auto result = ds4::parse_bt_input_report(buf);
  assert(result.has_value());
  assert(result->lx == 10u);
  assert(result->ly == 20u);
  assert(result->rx == 30u);
  assert(result->ry == 40u);
}

TEST(bt_parse_imu_in_0x11) {
  // In BT full report, IMU fields start at byte[13] (same as USB:
  // bytes[13..24]). BT byte[13] = USB byte[13 - 3 + 3] = ... wait: BT
  // bytes[3..73] → USB bytes[1..71] So USB byte[13] is at BT byte[13 + 3 - 1] =
  // byte[15]. BT byte offset = USB offset - 1 + 3 = USB offset + 2. USB
  // byte[13] = BT byte[15] (gyro_x lo)
  auto buf = make_neutral_bt_report();
  // gyro_x at BT bytes 15-16 (USB bytes 13-14)
  buf[15] = std::byte{0x34u};  // gyro_x lo
  buf[16] = std::byte{0x12u};  // gyro_x hi → gyro_x = 0x1234 = 4660
  stamp_bt_crc(buf);
  auto result = ds4::parse_bt_input_report(buf);
  assert(result.has_value());
  assert(result->gyro_x == 0x1234);
}

// Section 12: USB output report

TEST(usb_output_wrong_id) {
  std::array<std::byte, 32> buf{};
  buf[0] = std::byte{0x04u};  // wrong ID (not 0x05)
  auto result = ds4::parse_usb_output_report(buf);
  assert(!result.has_value());
}

TEST(usb_output_too_short) {
  // parse_usb_output_report requires at least 11 bytes.
  std::array<std::byte, 10> buf{};
  buf[0] = std::byte{0x05u};  // correct ID but too short
  auto result = ds4::parse_usb_output_report(
      std::span<const std::byte>{buf.data(), buf.size()});
  assert(!result.has_value());
}

TEST(usb_output_valid_flags_byte1) {
  // valid_flag0 is at byte[1]; check it is captured in Ds4Output::valid_flags.
  std::array<std::byte, 32> buf{};
  buf[0] = std::byte{0x05u};
  buf[1] = std::byte{0x07u};  // rumble | lightbar | blink
  auto result = ds4::parse_usb_output_report(buf);
  assert(result.has_value());
  assert(result->valid_flags == 0x07u);
}

TEST(usb_output_valid_flags_rumble_only) {
  // Rumble-only report: byte[1] = 0x01, lightbar bytes remain zero.
  std::array<std::byte, 32> buf{};
  buf[0] = std::byte{0x05u};
  buf[1] = std::byte{0x01u};  // rumble flag only
  buf[4] = std::byte{0x10u};  // rumble_right
  buf[5] = std::byte{0x20u};  // rumble_left
  auto result = ds4::parse_usb_output_report(buf);
  assert(result.has_value());
  assert(result->valid_flags == 0x01u);
  assert(result->rumble_right == 0x10u);
  assert(result->rumble_left == 0x20u);
  // lightbar bytes are zero but valid_flags says they are not valid
  assert(result->lightbar_r == 0u);
  assert(result->lightbar_g == 0u);
  assert(result->lightbar_b == 0u);
}

TEST(usb_output_all_zero_fields) {
  // All-zero output report (except ID) must parse correctly.
  std::array<std::byte, 32> buf{};
  buf[0] = std::byte{0x05u};
  auto result = ds4::parse_usb_output_report(buf);
  assert(result.has_value());
  assert(result->valid_flags == 0u);
  assert(result->rumble_right == 0u);
  assert(result->rumble_left == 0u);
  assert(result->lightbar_r == 0u);
  assert(result->lightbar_g == 0u);
  assert(result->lightbar_b == 0u);
  assert(result->flash_on == 0u);
  assert(result->flash_off == 0u);
}

TEST(usb_output_max_fields) {
  std::array<std::byte, 32> buf{};
  buf[0] = std::byte{0x05u};
  buf[4] = std::byte{0xFFu};   // rumble_right
  buf[5] = std::byte{0xFFu};   // rumble_left
  buf[6] = std::byte{0xFFu};   // lightbar_r
  buf[7] = std::byte{0xFFu};   // lightbar_g
  buf[8] = std::byte{0xFFu};   // lightbar_b
  buf[9] = std::byte{0xFFu};   // flash_on
  buf[10] = std::byte{0xFFu};  // flash_off
  auto result = ds4::parse_usb_output_report(buf);
  assert(result.has_value());
  assert(result->rumble_right == 0xFFu);
  assert(result->rumble_left == 0xFFu);
  assert(result->lightbar_r == 0xFFu);
  assert(result->lightbar_g == 0xFFu);
  assert(result->lightbar_b == 0xFFu);
  assert(result->flash_on == 0xFFu);
  assert(result->flash_off == 0xFFu);
}

TEST(usb_output_exactly_11_bytes) {
  // Exactly minimum size should succeed.
  std::array<std::byte, 11> buf{};
  buf[0] = std::byte{0x05u};
  buf[4] = std::byte{0x42u};
  auto result = ds4::parse_usb_output_report(
      std::span<const std::byte>{buf.data(), buf.size()});
  assert(result.has_value());
  assert(result->rumble_right == 0x42u);
}

// Section 13: BT output report field positions and CRC

TEST(bt_output_field_positions) {
  ds4::Ds4Output out{};
  out.rumble_right = 0x12u;
  out.rumble_left = 0x34u;
  out.lightbar_r = 0x56u;
  out.lightbar_g = 0x78u;
  out.lightbar_b = 0x9Au;
  out.flash_on = 0xBCu;
  out.flash_off = 0xDEu;
  auto report = ds4::encode_bt_output_report(out);

  assert(report.size() == 78u);
  assert(static_cast<uint8_t>(report[0]) == 0x11u);  // report ID
  assert(static_cast<uint8_t>(report[1]) == 0xC0u);  // hw_control
  assert(static_cast<uint8_t>(report[2]) == 0x00u);  // audio
  assert(static_cast<uint8_t>(report[3]) == 0x07u);  // valid_flag0
  assert(static_cast<uint8_t>(report[6]) ==
         0x12u);  // motor_right (rumble_right)
  assert(static_cast<uint8_t>(report[7]) == 0x34u);  // motor_left (rumble_left)
  assert(static_cast<uint8_t>(report[8]) == 0x56u);  // lightbar_r
  assert(static_cast<uint8_t>(report[9]) == 0x78u);  // lightbar_g
  assert(static_cast<uint8_t>(report[10]) == 0x9Au);  // lightbar_b
  assert(static_cast<uint8_t>(report[11]) == 0xBCu);  // flash_on
  assert(static_cast<uint8_t>(report[12]) == 0xDEu);  // flash_off
}

TEST(bt_output_always_78_bytes) {
  ds4::Ds4Output out{};
  auto r1 = ds4::encode_bt_output_report(out);
  out.rumble_right = 255;
  out.lightbar_r = 255;
  out.lightbar_g = 255;
  out.lightbar_b = 255;
  auto r2 = ds4::encode_bt_output_report(out);
  assert(r1.size() == 78u);
  assert(r2.size() == 78u);
}

TEST(bt_output_all_zero_crc_valid) {
  // Even an all-zero payload must have a valid CRC.
  ds4::Ds4Output out{};
  auto report = ds4::encode_bt_output_report(out);
  const std::byte seed{0xa2u};
  uint32_t crc = ds4::crc32_update(0u, std::span<const std::byte>(&seed, 1));
  crc = ds4::crc32_update(crc, std::span<const std::byte>(report.data(), 74));
  const uint32_t embedded =
      static_cast<uint32_t>(static_cast<uint8_t>(report[74])) |
      (static_cast<uint32_t>(static_cast<uint8_t>(report[75])) << 8u) |
      (static_cast<uint32_t>(static_cast<uint8_t>(report[76])) << 16u) |
      (static_cast<uint32_t>(static_cast<uint8_t>(report[77])) << 24u);
  assert(crc == embedded);
}

TEST(bt_output_lightbar_fields_independent) {
  // Each lightbar channel must be in its own byte, independent of others.
  for (int ch = 0; ch < 3; ++ch) {
    ds4::Ds4Output out{};
    if (ch == 0) out.lightbar_r = 0xA5u;
    if (ch == 1) out.lightbar_g = 0xA5u;
    if (ch == 2) out.lightbar_b = 0xA5u;
    auto report = ds4::encode_bt_output_report(out);
    assert(static_cast<uint8_t>(report[8]) == (ch == 0 ? 0xA5u : 0u));
    assert(static_cast<uint8_t>(report[9]) == (ch == 1 ? 0xA5u : 0u));
    assert(static_cast<uint8_t>(report[10]) == (ch == 2 ? 0xA5u : 0u));
  }
}

// Section 14: CRC32 properties

TEST(crc32_empty_span) {
  // crc32_update(0, {}) = ~(~0) = 0.
  auto result = ds4::crc32(std::span<const std::byte>{});
  assert(result == 0x00000000u);
}

TEST(crc32_single_null_byte) {
  // CRC32 of a single 0x00 byte (standard IEEE 802.3 value).
  const uint8_t b = 0x00u;
  auto span =
      std::span<const std::byte>(reinterpret_cast<const std::byte*>(&b), 1);
  assert(ds4::crc32(span) == 0xD202EF8Du);
}

TEST(crc32_incremental_equals_combined) {
  // crc32_update(crc32(A), B) == crc32(A + B).
  const char* a = "hello";
  const char* b = " world";
  const char* ab = "hello world";
  auto sa =
      std::span<const std::byte>(reinterpret_cast<const std::byte*>(a), 5);
  auto sb =
      std::span<const std::byte>(reinterpret_cast<const std::byte*>(b), 6);
  auto sab =
      std::span<const std::byte>(reinterpret_cast<const std::byte*>(ab), 11);
  assert(ds4::crc32_update(ds4::crc32(sa), sb) == ds4::crc32(sab));
}

TEST(crc32_bt_seed_incremental_matches) {
  // The BT CRC is crc32({0xA1, report[0..73]}).
  // Verify incremental update matches the one-shot combined result.
  auto buf = make_neutral_bt_report();
  const std::byte seed{0xa1u};

  // One-shot: build a combined buffer.
  std::vector<std::byte> combined;
  combined.push_back(seed);
  combined.insert(combined.end(), buf.begin(), buf.begin() + 74);
  uint32_t crc_combined =
      ds4::crc32(std::span<const std::byte>(combined.data(), combined.size()));

  // Incremental: seed first, then payload.
  uint32_t crc_inc =
      ds4::crc32_update(0u, std::span<const std::byte>(&seed, 1));
  crc_inc =
      ds4::crc32_update(crc_inc, std::span<const std::byte>(buf.data(), 74));

  assert(crc_combined == crc_inc);

  // Both must match the embedded CRC in the report.
  const uint32_t embedded =
      static_cast<uint32_t>(static_cast<uint8_t>(buf[74])) |
      (static_cast<uint32_t>(static_cast<uint8_t>(buf[75])) << 8u) |
      (static_cast<uint32_t>(static_cast<uint8_t>(buf[76])) << 16u) |
      (static_cast<uint32_t>(static_cast<uint8_t>(buf[77])) << 24u);
  assert(crc_inc == embedded);
}

// Section 15: Edge cases

TEST(bt_input_corrupted_crc_rejected) {
  auto buf = make_neutral_bt_report();
  // Flip one byte of the CRC.
  buf[74] = static_cast<std::byte>(static_cast<uint8_t>(buf[74]) ^ 0xffu);
  auto result = ds4::parse_bt_input_report(buf);
  assert(!result.has_value());
}

TEST(bt_input_all_max_analog_axes) {
  auto buf = make_neutral_bt_report();
  buf[3] = std::byte{0xff};   // LX
  buf[4] = std::byte{0xff};   // LY
  buf[5] = std::byte{0xff};   // RX
  buf[6] = std::byte{0xff};   // RY
  buf[10] = std::byte{0xff};  // L2
  buf[11] = std::byte{0xff};  // R2
  stamp_bt_crc(buf);
  auto result = ds4::parse_bt_input_report(buf);
  assert(result.has_value());
  assert(result->lx == 255);
  assert(result->ly == 255);
  assert(result->rx == 255);
  assert(result->ry == 255);
  assert(result->l2 == 255);
  assert(result->r2 == 255);
}

TEST(bt_input_all_14_buttons_pressed) {
  auto buf = make_neutral_bt_report();
  // buttons[0]: face buttons + dpad. Set face bits + dpad neutral (0x08).
  // Square=4, Cross=5, Circle=6, Triangle=7 → upper nibble = 0xF0; dpad neutral
  // = 0x08 → 0xF8
  buf[7] = std::byte{0xF8u};
  // buttons[1]: L1=0, R1=1, L2=2, R2=3, Share=4, Options=5, L3=6, R3=7 → 0xFF
  buf[8] = std::byte{0xFFu};
  // buttons[2]: PS=0, TouchClick=1, counter upper bits → just set PS+touch =
  // 0x03
  buf[9] = std::byte{0x03u};
  stamp_bt_crc(buf);
  auto result = ds4::parse_bt_input_report(buf);
  assert(result.has_value());
  assert(result->square);
  assert(result->cross);
  assert(result->circle);
  assert(result->triangle);
  assert(result->l1);
  assert(result->r1);
  assert(result->l2_digital);
  assert(result->r2_digital);
  assert(result->share);
  assert(result->options);
  assert(result->l3);
  assert(result->r3);
  assert(result->ps);
  assert(result->touchpad_click);
}

TEST(bt_input_dual_simultaneous_touch_contacts) {
  auto buf = make_neutral_bt_report();
  // In BT full report: BT offset = USB offset + 2.
  // USB: finger[0].contact at 35, finger[1].contact at 39.
  // BT:  finger[0].contact at 37, finger[1].contact at 41.
  // contact byte: bit7=inactive(0=active), bits6:0=id.
  buf[37] = std::byte{0x00u};  // finger[0]: active, id=0
  buf[41] = std::byte{0x01u};  // finger[1]: active, id=1
  stamp_bt_crc(buf);
  auto result = ds4::parse_bt_input_report(buf);
  assert(result.has_value());
  assert(result->touchpad.finger[0].active);
  assert(result->touchpad.finger[0].id == 0);
  assert(result->touchpad.finger[1].active);
  assert(result->touchpad.finger[1].id == 1);
}

// Section 16: Ds4Output equality semantics

TEST(ds4_output_equality_ignores_valid_flags) {
  // operator== intentionally excludes valid_flags so that two outputs
  // carrying the same state but different flag masks compare equal.
  ds4::Ds4Output a{};
  a.valid_flags = 0x01u;
  a.lightbar_r = 100;

  ds4::Ds4Output b{};
  b.valid_flags = 0x07u;  // different flags
  b.lightbar_r = 100;

  assert(a == b);
}

TEST(ds4_output_equality_checks_state_fields) {
  // Each state field must participate in equality.
  ds4::Ds4Output base{};
  base.rumble_right = 10;
  base.rumble_left = 20;
  base.lightbar_r = 30;
  base.lightbar_g = 40;
  base.lightbar_b = 50;
  base.flash_on = 60;
  base.flash_off = 70;

  // Mutating each field individually must break equality.
  {
    auto x = base;
    x.rumble_right = 11;
    assert(!(base == x));
  }
  {
    auto x = base;
    x.rumble_left = 21;
    assert(!(base == x));
  }
  {
    auto x = base;
    x.lightbar_r = 31;
    assert(!(base == x));
  }
  {
    auto x = base;
    x.lightbar_g = 41;
    assert(!(base == x));
  }
  {
    auto x = base;
    x.lightbar_b = 51;
    assert(!(base == x));
  }
  {
    auto x = base;
    x.flash_on = 61;
    assert(!(base == x));
  }
  {
    auto x = base;
    x.flash_off = 71;
    assert(!(base == x));
  }

  // Identical copies must be equal.
  assert(base == base);
}

TEST(ds4_output_neutral_equals_reset) {
  // Both helpers produce the same zero state; they must compare equal.
  const auto neutral = ds4::ds4_output_neutral();
  const auto reset = ds4::ds4_output_reset();
  assert(neutral == reset);
}

// Entry point

int main() {
  // --- Section 1: regression ---
  RUN(neutral_encode_round_trip);
  RUN(usb_parse_report_id_check);
  RUN(usb_parse_short_buffer);
  RUN(usb_parse_cross_button);
  RUN(usb_parse_dpad_up);
  RUN(usb_parse_touchpad);
  RUN(crc32_known_value);
  RUN(usb_output_parse);
  RUN(bt_output_crc);

  // --- Section 2: L2/R2 digital bits ---
  RUN(usb_parse_l2_digital_bit);
  RUN(usb_parse_r2_digital_bit);
  RUN(usb_parse_l2_r2_digital_both);
  RUN(usb_parse_l2_digital_does_not_bleed);
  RUN(neutral_l2_r2_digital_false);

  // --- Section 3: all individual buttons ---
  RUN(usb_parse_all_face_buttons);
  RUN(usb_parse_all_shoulder_buttons);
  RUN(usb_parse_all_buttons_simultaneously);

  // --- Section 4: dpad ---
  RUN(usb_parse_all_dpad_values);
  RUN(usb_parse_dpad_does_not_affect_face_buttons);

  // --- Section 5: analog axes ---
  RUN(usb_parse_all_axis_extremes);

  // --- Section 6: IMU ---
  RUN(usb_parse_imu_extremes);
  RUN(usb_parse_imu_little_endian);

  // --- Section 7: sensor timestamp and counter ---
  RUN(usb_parse_sensor_timestamp);
  RUN(usb_parse_sensor_timestamp_zero_and_max);
  RUN(usb_parse_counter_all_values);
  RUN(usb_parse_counter_does_not_bleed_into_ps_tpad);

  // --- Section 8: status byte ---
  RUN(usb_parse_status_byte);
  RUN(usb_parse_status_battery_only);

  // --- Section 9: touchpad 12-bit encoding ---
  RUN(usb_parse_touchpad_12bit_boundary);
  RUN(usb_parse_touchpad_x_max_encoding);
  RUN(usb_parse_touchpad_two_fingers);
  RUN(usb_parse_touchpad_inactive_id_preserved);

  // --- Section 10: round-trip ---
  RUN(round_trip_neutral_deterministic);
  RUN(round_trip_l2_r2_digital_survives);
  RUN(round_trip_touchpad_frame_counter);
  RUN(usb_parse_exactly_minimum_size);

  // --- Section 11: BT full 0x11 report ---
  RUN(bt_parse_short_0x01_report);
  RUN(bt_parse_neutral_0x11);
  RUN(bt_parse_crc_failure);
  RUN(bt_parse_crc_failure_last_byte);
  RUN(bt_parse_wrong_report_id);
  RUN(bt_parse_too_short);
  RUN(bt_parse_empty);
  RUN(bt_parse_cross_button_in_0x11);
  RUN(bt_parse_all_dpad_in_0x11);
  RUN(bt_parse_l1_r1_in_0x11);
  RUN(bt_parse_l2_r2_digital_in_0x11);
  RUN(bt_parse_l2_analog_in_0x11);
  RUN(bt_parse_axes_in_0x11);
  RUN(bt_parse_imu_in_0x11);

  // --- Section 12: USB output ---
  RUN(usb_output_wrong_id);
  RUN(usb_output_too_short);
  RUN(usb_output_valid_flags_byte1);
  RUN(usb_output_valid_flags_rumble_only);
  RUN(usb_output_all_zero_fields);
  RUN(usb_output_max_fields);
  RUN(usb_output_exactly_11_bytes);

  // --- Section 13: BT output ---
  RUN(bt_output_field_positions);
  RUN(bt_output_always_78_bytes);
  RUN(bt_output_all_zero_crc_valid);
  RUN(bt_output_lightbar_fields_independent);

  // --- Section 14: CRC32 ---
  RUN(crc32_empty_span);
  RUN(crc32_single_null_byte);
  RUN(crc32_incremental_equals_combined);
  RUN(crc32_bt_seed_incremental_matches);

  // --- Section 15: Edge cases ---
  RUN(bt_input_corrupted_crc_rejected);
  RUN(bt_input_all_max_analog_axes);
  RUN(bt_input_all_14_buttons_pressed);
  RUN(bt_input_dual_simultaneous_touch_contacts);

  // --- Section 16: Ds4Output equality ---
  RUN(ds4_output_equality_ignores_valid_flags);
  RUN(ds4_output_equality_checks_state_fields);
  RUN(ds4_output_neutral_equals_reset);

  std::printf("\nAll %d tests passed.\n", 72);
  return 0;
}
