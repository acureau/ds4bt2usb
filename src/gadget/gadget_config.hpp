#pragma once
// Configuration for a USB HID gadget instance.
// Separate from lifecycle so tests can construct configs without touching
// sysfs.

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace gadget {

struct GadgetConfig {
  // USB device descriptor values.
  uint16_t id_vendor = 0x054c;   // Sony
  uint16_t id_product = 0x05c4;  // DS4 v1 (use 0x09cc for v2)
  uint16_t bcd_device = 0x0100;

  // String descriptors.
  std::string manufacturer = "Sony Computer Entertainment";
  std::string product = "Wireless Controller";
  std::string serial;            // Leave empty for auto-generated value.
  std::string locale = "0x409";  // English

  // HID function attributes.
  uint8_t hid_protocol = 0;  // HID_PROTOCOL_NONE (0) for custom reports
  uint8_t hid_subclass = 0;
  uint16_t report_length = 64;  // wired DS4 input report size

  // Interrupt IN endpoint polling interval in frames.
  // Full-speed USB: 1 frame = 1ms, poll_interval=1 -> 1000 Hz host polling.
  // High-speed USB: 1 frame = 125us, poll_interval=1 -> 8000 Hz.
  // Kernel configfs attribute name: 'interval' (added ~5.10).
  // Lower = less time between our write and the host reading the report.
  uint8_t poll_interval = 1;

  // When true, configure f_hid without an interrupt OUT endpoint
  // (no_out_endpoint=1). Required for Wine HidD_SetFeature: f_hid stalls
  // SET_REPORT when an OUT endpoint exists.
  bool no_out_endpoint = true;

  // HID report descriptor bytes.
  // Must be set to the real wired DS4 report descriptor before use.
  std::vector<std::byte> report_descriptor;

  // Name used to identify the config entry (c.1).
  std::string config_name = "ds4bt2usbds4 configuration";

  // Explicit UDC name to bind, e.g. dummy_udc.0. Empty means auto-select.
  std::string udc;

  // Per-controller instance index used to select the UDC and gadget name.
  // Instance 0 → gadget ds4bt2usbds4-0 + dummy_udc.0
  // Instance 1 → gadget ds4bt2usbds4-1 + dummy_udc.1, etc.
  unsigned instance_index = 0;

  // If true, attempt to create USB Audio Class stub functions before the HID
  // function so the HID interface appears at interface number 3 (MI_03),
  // matching the real DS4's composite USB topology.
  // Requires the usb_f_uac1_legacy or usb_f_uac2 kernel module to be loaded.
  // Falls back gracefully to MI_00 if no audio function module is available.
  bool composite_audio = true;
};

}  // namespace gadget
