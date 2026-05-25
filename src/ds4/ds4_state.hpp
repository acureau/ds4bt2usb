#pragma once
// Normalized DS4 controller state.
// This is the canonical representation used between the BT parser and USB
// encoder. No Linux APIs, no allocations, no I/O.

#include <cstdint>

namespace ds4 {

// One finger contact on the capacitive touchpad.
// X in [0, 1919], Y in [0, 942].
// Wire format: contact byte bit 7 = 1 means NOT touching (inverted inactive
// flag).
struct Ds4TouchFinger {
  bool active = false;  // true when finger is touching the pad
  uint8_t id = 0;       // contact ID 0–127
  uint16_t x = 0;       // horizontal 0 (left) – 1919 (right)
  uint16_t y = 0;       // vertical   0 (top)  –  942 (bottom)
};

// One touchpad report frame (controller sends up to 3 frames per HID report).
struct Ds4Touchpad {
  uint8_t frame_counter = 0;  // increments with each touch frame
  Ds4TouchFinger finger[2];   // two simultaneous contacts supported
};

struct Ds4State {
  // ---- Analog axes (0–255, centre = 128) ----
  uint8_t lx = 128;
  uint8_t ly = 128;
  uint8_t rx = 128;
  uint8_t ry = 128;
  uint8_t l2 = 0;
  uint8_t r2 = 0;

  // ---- L2/R2 digital press bits (buttons[1] bits 2 and 3) ----
  // Set by the hardware when the trigger exceeds the digital threshold.
  // Must be preserved in BT→USB translation and set correctly in the
  // encoded USB report, otherwise BTN_TL2/BTN_TR2 evdev events are wrong.
  bool l2_digital = false;
  bool r2_digital = false;

  // ---- D-pad hat switch (matches USB HID hat switch encoding) ----
  enum class Dpad : uint8_t {
    Up = 0,
    UpRight = 1,
    Right = 2,
    DownRight = 3,
    Down = 4,
    DownLeft = 5,
    Left = 6,
    UpLeft = 7,
    Neutral = 8,
  } dpad = Dpad::Neutral;

  // ---- Face buttons ----
  bool square = false;
  bool cross = false;
  bool circle = false;
  bool triangle = false;

  // ---- Shoulder / trigger buttons ----
  bool l1 = false;
  bool r1 = false;

  // ---- Stick clicks ----
  bool l3 = false;
  bool r3 = false;

  // ---- Control buttons ----
  bool share = false;
  bool options = false;
  bool ps = false;
  bool touchpad_click = false;

  // ---- Motion sensors (raw; calibration out of scope for skeleton) ----
  int16_t gyro_x = 0;
  int16_t gyro_y = 0;
  int16_t gyro_z = 0;
  int16_t accel_x = 0;
  int16_t accel_y = 0;
  int16_t accel_z = 0;

  // ---- Sensor metadata ----
  // sensor_timestamp increments ~188 per ms at 1 kHz polling rate.
  uint16_t sensor_timestamp = 0;
  uint8_t sensor_temp = 0;  // raw temperature (not calibrated)

  // ---- Status byte (wire byte 30) ----
  // bits 3:0 = battery level (0=empty…10=full, 11=charging, 14/15=error)
  // bit  4   = USB cable connected
  // bit  5   = headphone jack detected
  uint8_t status = 0;

  [[nodiscard]] uint8_t battery_level() const noexcept {
    return status & 0x0Fu;
  }
  [[nodiscard]] bool usb_connected() const noexcept {
    return (status & 0x10u) != 0u;
  }
  [[nodiscard]] bool headphone_connected() const noexcept {
    return (status & 0x20u) != 0u;
  }

  // ---- Touchpad ----
  Ds4Touchpad touchpad;  // first (most recent) touch frame

  // ---- Report sequence counter (0–63, wraps) ----
  uint8_t counter = 0;
};

// Return a Ds4State with all axes at centre and no buttons pressed.
[[nodiscard]] inline Ds4State ds4_neutral() noexcept { return Ds4State{}; }

}  // namespace ds4
