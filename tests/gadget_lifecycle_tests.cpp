// Gadget lifecycle test stubs.
// These tests verify configfs path helpers and GadgetConfig construction
// without touching real hardware (they run as a non-root user without
// dummy_hcd loaded).
//
// Full integration tests (bind to dummy_udc.0) should be run manually:
//   sudo ./build/ds4bt2usbds4 gadget-test --auto-setup

#include <cassert>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>

#include "ds4/ds4_usb.hpp"
#include "gadget/ds4_descriptor.hpp"
#include "gadget/gadget_config.hpp"
#include "linux/configfs.hpp"

#define TEST(name) static void test_##name()
#define RUN(name)                     \
  do {                                \
    test_##name();                    \
    std::printf("PASS  " #name "\n"); \
  } while (false)

// Tests

TEST(gadget_config_defaults) {
  gadget::GadgetConfig cfg{};
  assert(cfg.id_vendor == 0x054c);
  assert(cfg.id_product == 0x05c4);
  assert(cfg.hid_protocol == 0);
  assert(cfg.report_length == 64);
  assert(cfg.udc.empty());
  assert(cfg.instance_index == 0);
}

TEST(ds4_descriptor_not_empty) {
  auto desc = gadget::ds4_usb_report_descriptor();
  assert(!desc.empty());
  assert(desc.size() == 507u);
  // First byte must be Usage Page (Generic Desktop) = 0x05.
  assert(static_cast<uint8_t>(desc[0]) == 0x05);
  // Second byte = 0x01 (Generic Desktop).
  assert(static_cast<uint8_t>(desc[1]) == 0x01);
}

TEST(gadget_root_path) {
  // Instance 0 → ds4bt2usbds4-0; instance 1 → ds4bt2usbds4-1, etc.
  auto root0 = linux::configfs::gadget_root(0);
  assert(root0.filename().string() == "ds4bt2usbds4-0");

  auto root1 = linux::configfs::gadget_root(1);
  assert(root1.filename().string() == "ds4bt2usbds4-1");

  // Gadget name prefix is correct.
  assert(root0.filename().string().starts_with(
      std::string(linux::configfs::kGadgetNamePrefix)));
}

TEST(ds4_v1_gadget_config_shape) {
  auto cfg = ds4::make_ds4_gadget_config(2, "ds4-v1", "dummy_udc.2");

  assert(cfg.id_vendor == 0x054c);
  assert(cfg.id_product == 0x05c4);
  assert(cfg.product == "Wireless Controller");
  assert(cfg.report_length == ds4::kUsbInputReportTotalLen);
  assert(cfg.instance_index == 2);
  assert(cfg.udc == "dummy_udc.2");
  assert(!cfg.report_descriptor.empty());
}

TEST(ds4_v2_gadget_config_product_id) {
  auto cfg = ds4::make_ds4_gadget_config(0, "ds4-v2", {});

  assert(cfg.id_vendor == 0x054c);
  assert(cfg.id_product == 0x09cc);
  assert(cfg.udc.empty());
}

TEST(ds4_hid_generic_gadget_config_identity) {
  auto cfg = ds4::make_ds4_gadget_config(1, "hid-generic", {});

  assert(cfg.id_vendor == 0x1209);
  assert(cfg.id_product == 0xd504);
  assert(cfg.manufacturer == "ds4bt2usb");
  assert(cfg.product == "DS4 BT-to-USB Virtual Controller");
  assert(cfg.serial == "ds4bt2usb-1");
  assert(cfg.report_length == ds4::kUsbInputReportTotalLen);
  assert(!cfg.report_descriptor.empty());
}

TEST(ds4_auto_profile_follows_real_product_id) {
  assert(ds4::resolve_ds4_usb_profile("auto", 0x05c4) == "ds4-v1");
  assert(ds4::resolve_ds4_usb_profile("auto", 0x09cc) == "ds4-v2");
  assert(ds4::resolve_ds4_usb_profile("ds4-v1", 0x09cc) == "ds4-v1");
  assert(ds4::resolve_ds4_usb_profile("ds4-v2", 0x05c4) == "ds4-v2");
  assert(ds4::resolve_ds4_usb_profile("hid-generic", 0x09cc) == "hid-generic");
}

TEST(ds4_gadget_config_rejects_unknown_profile) {
  bool threw = false;
  try {
    (void)ds4::make_ds4_gadget_config(0, "ds4-v3", {});
  } catch (const std::invalid_argument&) {
    threw = true;
  }
  assert(threw);
}

TEST(is_ds4_usb_profile_accepts_all_valid_names) {
  assert(ds4::is_ds4_usb_profile("auto"));
  assert(ds4::is_ds4_usb_profile("ds4-v1"));
  assert(ds4::is_ds4_usb_profile("ds4-v2"));
  assert(ds4::is_ds4_usb_profile("hid-generic"));
}

TEST(is_ds4_usb_profile_rejects_unknown) {
  assert(!ds4::is_ds4_usb_profile(""));
  assert(!ds4::is_ds4_usb_profile("ds4-v3"));
  assert(!ds4::is_ds4_usb_profile("DS4-V1"));  // case-sensitive
  assert(!ds4::is_ds4_usb_profile("generic"));
}

TEST(ds4_usb_profile_for_known_pids) {
  assert(ds4::ds4_usb_profile_for_product_id(0x05c4) == "ds4-v1");
  assert(ds4::ds4_usb_profile_for_product_id(0x09cc) == "ds4-v2");
}

TEST(ds4_usb_profile_for_unknown_pid_defaults_to_v2) {
  // Any unrecognised PID should fall back to ds4-v2.
  assert(ds4::ds4_usb_profile_for_product_id(0x0000) == "ds4-v2");
  assert(ds4::ds4_usb_profile_for_product_id(0xFFFF) == "ds4-v2");
}

TEST(ds4_v2_gadget_config_sony_fields) {
  auto cfg = ds4::make_ds4_gadget_config(0, "ds4-v2", {});
  assert(cfg.manufacturer == "Sony Interactive Entertainment");
  assert(cfg.product == "Wireless Controller");
  assert(cfg.id_vendor == 0x054c);
  assert(cfg.id_product == 0x09cc);
}

TEST(ds4_gadget_config_serial_includes_instance_index) {
  // Serial should embed the instance index so multiple gadgets are distinct.
  for (unsigned idx : {0u, 1u, 5u}) {
    auto cfg = ds4::make_ds4_gadget_config(idx, "ds4-v1", {});
    auto serial = cfg.serial;
    assert(serial.find(std::to_string(idx)) != std::string::npos);
    assert(cfg.instance_index == idx);
  }
}

// Entry point
int main() {
  RUN(gadget_config_defaults);
  RUN(ds4_descriptor_not_empty);
  RUN(gadget_root_path);
  RUN(ds4_v1_gadget_config_shape);
  RUN(ds4_v2_gadget_config_product_id);
  RUN(ds4_hid_generic_gadget_config_identity);
  RUN(ds4_auto_profile_follows_real_product_id);
  RUN(ds4_gadget_config_rejects_unknown_profile);
  RUN(is_ds4_usb_profile_accepts_all_valid_names);
  RUN(is_ds4_usb_profile_rejects_unknown);
  RUN(ds4_usb_profile_for_known_pids);
  RUN(ds4_usb_profile_for_unknown_pid_defaults_to_v2);
  RUN(ds4_v2_gadget_config_sony_fields);
  RUN(ds4_gadget_config_serial_includes_instance_index);

  std::printf("\nAll gadget tests passed.\n");
  return 0;
}
