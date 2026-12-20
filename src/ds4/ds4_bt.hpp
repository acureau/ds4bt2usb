#pragma once
// Bluetooth DS4 protocol specifics.
// Provides the BT-side device abstraction over HidrawDevice.

#include <array>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "ds4/ds4_reports.hpp"
#include "ds4/ds4_state.hpp"
#include "linux/hidraw.hpp"

namespace ds4 {

// Represents an open real DS4 connected over Bluetooth.
// Wraps HidrawDevice with DS4-specific initialization and I/O.
class RealDs4Bt {
 public:
  // Open the hidraw node and confirm it is a DS4 over Bluetooth.
  // Throws if the device is not a known DS4, or if initialization fails.
  static RealDs4Bt open(const std::filesystem::path& hidraw_path,
                        bool dump_reports = false);

  RealDs4Bt(const RealDs4Bt&) = delete;
  RealDs4Bt& operator=(const RealDs4Bt&) = delete;

  RealDs4Bt(RealDs4Bt&&) noexcept = default;
  RealDs4Bt& operator=(RealDs4Bt&&) noexcept = default;

  [[nodiscard]] int fd() const noexcept { return dev_.fd(); }
  [[nodiscard]] unsigned product_id() const noexcept {
    return dev_.info().product;
  }
  [[nodiscard]] const std::string& physical() const noexcept {
    return dev_.info().physical;
  }
  [[nodiscard]] const std::string& unique() const noexcept {
    return dev_.info().unique;
  }

  // Non-blocking read of one input report.
  // Returns parsed state on success, nullopt on EAGAIN or parse failure.
  [[nodiscard]] std::optional<Ds4State> read_state();

  // Send an output report to the real DS4 (rumble, lightbar, etc.).
  void send_output(const Ds4Output& output);

  // Request calibration feature report (0x05, 41 bytes) from the BT DS4.
  // This also prompts the controller to switch to full 0x11 input reports.
  // The raw response is stored in bt_calibration_report() for later use.
  // Non-fatal: any failure is logged and the stored report remains empty.
  void request_calibration();

  // Fetch firmware info feature report (0xa3, 49 bytes) from the BT DS4.
  // The raw response is stored in firmware_report() for later use.
  // Non-fatal: any failure is logged and the stored report remains empty.
  void fetch_firmware();

  // Returns the raw BT firmware report (report 0xa3, up to 49 bytes).
  // Empty when fetch_firmware() was not called or failed.
  [[nodiscard]] const std::vector<std::byte>& firmware_report() const noexcept {
    return firmware_report_;
  }

  // Returns the raw BT calibration report (report 0x05, up to 41 bytes).
  // Empty when request_calibration() was not called or failed.
  [[nodiscard]] const std::vector<std::byte>& bt_calibration_report()
      const noexcept {
    return bt_calibration_report_;
  }

 private:
  RealDs4Bt() = default;

  linux::HidrawDevice dev_;
  std::array<std::byte, 128> read_buf_{};
  bool dump_reports_ = false;
  std::vector<std::byte> firmware_report_;        // BT 0xa3 (49 bytes) or empty
  std::vector<std::byte> bt_calibration_report_;  // BT 0x05 (41 bytes) or empty
};

}  // namespace ds4
