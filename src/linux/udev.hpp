#pragma once
// udev-based enumeration helpers for finding real DS4 hidraw nodes.

#include <filesystem>
#include <string>
#include <vector>

namespace linux::udev {

struct HidDevice {
  std::filesystem::path hidraw_path;  // e.g. /dev/hidraw0
  std::string name;
  unsigned vendor = 0;
  unsigned product = 0;
  unsigned bus = 0;     // BUS_USB=3, BUS_BLUETOOTH=5
  std::string syspath;  // /sys/class/hidraw/hidrawN
};

// Enumerate all hidraw devices currently present.
// Throws std::runtime_error if libudev fails.
std::vector<HidDevice> enumerate_hidraw();

// Find DS4 devices (VID 054c, PID 05c4 or 09cc) over Bluetooth.
// Returns all matching entries from enumerate_hidraw().
std::vector<HidDevice> find_ds4_bluetooth();

// Find companion input nodes for a given hidraw sysfs path.
// These are sibling /dev/input/eventN and /dev/input/jsN nodes.
std::vector<std::filesystem::path> find_sibling_event_nodes(
    const std::string& hidraw_syspath);

}  // namespace linux::udev
