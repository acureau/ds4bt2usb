#pragma once
// RAII exclusive grab of an evdev event node.
// Prevents other processes from receiving events from the device.

#include <filesystem>

#include "linux/fd.hpp"

namespace linux {

class EvdevGrab {
 public:
  // Open path and issue EVIOCGRAB.
  // Throws std::system_error on failure.
  explicit EvdevGrab(const std::filesystem::path& path);

  // Release grab and close fd.
  ~EvdevGrab();

  EvdevGrab(const EvdevGrab&) = delete;
  EvdevGrab& operator=(const EvdevGrab&) = delete;

  EvdevGrab(EvdevGrab&&) noexcept;
  EvdevGrab& operator=(EvdevGrab&&) noexcept;

  [[nodiscard]] int fd() const noexcept { return fd_.get(); }
  [[nodiscard]] const std::filesystem::path& path() const noexcept {
    return path_;
  }

 private:
  UniqueFd fd_;
  std::filesystem::path path_;
  bool grabbed_ = false;
};

}  // namespace linux
