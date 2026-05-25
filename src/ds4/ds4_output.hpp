#pragma once
// DS4 output report structures and helpers.
// Kept separate so output handling can evolve independently of input parsing.

#include "ds4/ds4_reports.hpp"

namespace ds4 {

// Return a neutral (no rumble, white lightbar off) output.
[[nodiscard]] inline Ds4Output ds4_output_neutral() noexcept {
  return Ds4Output{};
}

// Return an output that turns off the lightbar and stops rumble.
[[nodiscard]] inline Ds4Output ds4_output_reset() noexcept {
  return Ds4Output{
      .rumble_right = 0,
      .rumble_left = 0,
      .lightbar_r = 0,
      .lightbar_g = 0,
      .lightbar_b = 0,
      .flash_on = 0,
      .flash_off = 0,
  };
}

// Return a solid colour lightbar output.
[[nodiscard]] inline Ds4Output ds4_output_lightbar(uint8_t r, uint8_t g,
                                                   uint8_t b) noexcept {
  return Ds4Output{
      .lightbar_r = r,
      .lightbar_g = g,
      .lightbar_b = b,
  };
}

}  // namespace ds4
