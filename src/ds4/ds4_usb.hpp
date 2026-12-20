#pragma once
// USB (fake wired DS4) side of the bridge.
// Wraps UsbHidGadget with DS4-typed I/O.

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "ds4/ds4_reports.hpp"
#include "ds4/ds4_state.hpp"
#include "gadget/gadget_config.hpp"
#include "gadget/usb_hid_gadget.hpp"

namespace ds4 {

inline constexpr std::string_view kDs4ProfileAuto = "auto";
inline constexpr std::string_view kDs4ProfileHidGeneric = "hid-generic";
inline constexpr std::string_view kDs4ProfileV1 = "ds4-v1";
inline constexpr std::string_view kDs4ProfileV2 = "ds4-v2";

[[nodiscard]] bool is_ds4_usb_profile(std::string_view profile) noexcept;
[[nodiscard]] std::string ds4_usb_profile_for_product_id(unsigned product_id);
[[nodiscard]] std::string resolve_ds4_usb_profile(
    std::string_view requested_profile, unsigned product_id);

[[nodiscard]] gadget::GadgetConfig make_ds4_gadget_config(
    unsigned instance_index = 0, std::string_view profile = kDs4ProfileV2,
    std::string_view udc = {});

class VirtualDs4Usb {
 public:
  // Build and bind a DS4-shaped USB HID gadget.
  // instance_index selects the UDC and gadget name (ds4bt2usbds4-{index}).
  // bt_firmware: raw 0xa3 firmware report from the real BT DS4 (49 bytes).
  //              If empty or invalid, a synthetic fallback is used.
  // bt_calibration: raw 0x05 calibration report from the real BT DS4 (41
  // bytes).
  //                 If empty or invalid, a synthetic fallback is used.
  // Throws on failure.
  static VirtualDs4Usb create(unsigned instance_index = 0,
                              std::string_view profile = kDs4ProfileV2,
                              std::string_view udc = {},
                              std::string_view real_physical = {},
                              std::string_view real_unique = {},
                              std::span<const std::byte> bt_firmware = {},
                              std::span<const std::byte> bt_calibration = {},
                              bool dump_reports = false);

  VirtualDs4Usb(const VirtualDs4Usb&) = delete;
  VirtualDs4Usb& operator=(const VirtualDs4Usb&) = delete;

  VirtualDs4Usb(VirtualDs4Usb&&) noexcept = default;
  VirtualDs4Usb& operator=(VirtualDs4Usb&&) noexcept = default;

  [[nodiscard]] int fd() const noexcept { return gadget_.hidg_fd(); }

  // Write a Ds4State as a wired USB input report.
  void send_state(const Ds4State& state);

  // Non-blocking read of a host output report.
  // Returns parsed output on success, nullopt on EAGAIN or parse failure.
  [[nodiscard]] std::optional<Ds4Output> read_output();

  // Service a pending host GET_REPORT request, if the HID gadget kernel
  // exposes one through EPOLLPRI/ioctl.
  void service_pending_get_report();

 private:
  VirtualDs4Usb() = default;

  gadget::UsbHidGadget gadget_;
  std::array<std::byte, kUsbOutputReportTotalLen> out_buf_{};
  bool dump_reports_ = false;
  bool get_report_supported_ = false;
  // Persisted feature report payloads; empty when the profile doesn't use them.
  std::vector<std::byte> feature_report_12_;  // pairing / serial  (report 0x12)
  std::vector<std::byte> feature_report_a3_;  // firmware info     (report 0xa3)
  std::vector<std::byte> feature_report_02_;  // calibration data  (report 0x02)
  std::vector<std::byte> feature_report_81_;  // DS4 BT addr       (report 0x81)
};

}  // namespace ds4
