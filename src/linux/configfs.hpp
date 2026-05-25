#pragma once
// configfs path constants and helpers for the USB gadget tree.
// Actual gadget lifecycle management is in gadget/usb_hid_gadget.hpp.

#include <filesystem>
#include <string_view>
#include <vector>

namespace linux::configfs {

// Default configfs mount point.
inline constexpr std::string_view kConfigfsMount = "/sys/kernel/config";

// Gadget name prefix for instances owned by this daemon.
inline constexpr std::string_view kGadgetNamePrefix = "ds4bt2usbds4-";

// Returns the root path for a specific USB gadget instance.
inline std::filesystem::path gadget_root(unsigned index = 0) {
  return std::filesystem::path(kConfigfsMount) / "usb_gadget" /
         (std::string(kGadgetNamePrefix) + std::to_string(index));
}

// Returns the name of the UDC to use for a given instance index.
// Prefers dummy_udc.{index}; falls back to the Nth entry in /sys/class/udc.
// Throws if no suitable UDC is found.
std::filesystem::path find_udc(unsigned index = 0);

// Return all visible UDC names in sorted order.
std::vector<std::filesystem::path> list_udcs();

// Return true when configfs is actually mounted at kConfigfsMount.
bool is_mounted() noexcept;

// Ensure configfs is mounted at kConfigfsMount; throw if not mountable.
void ensure_mounted();

}  // namespace linux::configfs
