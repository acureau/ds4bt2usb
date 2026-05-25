#pragma once
// RAII wrapper for a hidraw device node.
// Provides raw HID report I/O and device metadata.

#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

#include "linux/fd.hpp"

namespace linux {

struct HidrawInfo {
  unsigned bus_type = 0;  // BUS_BLUETOOTH = 5, BUS_USB = 3
  unsigned vendor = 0;
  unsigned product = 0;
  std::string name;
  std::string physical;  // HIDIOCGRAWPHYS — host BT adapter MAC for BT devices
  std::string unique;    // HIDIOCGRAWUNIQ — DS4's own BT MAC for BT DS4 devices
  std::vector<std::byte> report_descriptor;
};

class HidrawDevice {
 public:
  // Open the hidraw node and query all metadata.
  // Throws std::system_error on failure.
  static HidrawDevice open(const std::filesystem::path& path);

  HidrawDevice(const HidrawDevice&) = delete;
  HidrawDevice& operator=(const HidrawDevice&) = delete;

  HidrawDevice(HidrawDevice&&) noexcept = default;
  HidrawDevice& operator=(HidrawDevice&&) noexcept = default;

  [[nodiscard]] int fd() const noexcept { return fd_.get(); }
  [[nodiscard]] const HidrawInfo& info() const noexcept { return info_; }
  [[nodiscard]] const std::filesystem::path& path() const noexcept {
    return path_;
  }

  HidrawDevice() = default;

  // Non-blocking read of one input report.
  // Returns the number of bytes read (0 = EAGAIN), or throws on hard error.
  ssize_t read_report(std::span<std::byte> buf);

  // Write an output/feature report.
  // Throws on error or partial write.
  void write_report(std::span<const std::byte> report);

  // Send a GET_FEATURE_REPORT ioctl.
  // buf[0] must be set to the report ID before calling.
  // Throws on error.
  std::vector<std::byte> get_feature_report(std::byte report_id,
                                            std::size_t max_size);

  // Send a SET_FEATURE_REPORT ioctl.
  // report[0] must be the report ID.
  // Throws on error.
  void set_feature_report(std::span<const std::byte> report);

 private:
  UniqueFd fd_;
  std::filesystem::path path_;
  HidrawInfo info_;
};

}  // namespace linux
