#pragma once
// Manages the full configfs USB HID gadget lifecycle:
//   create → bind → discover hidgX → [use] → close → unbind → destroy
//
// RAII: the destructor unbinds and removes the gadget tree.
// Gadget names are indexed: ds4bt2usbds4-{cfg.instance_index}
// UDC selection: prefers dummy_udc.{index}, falls back to Nth sorted UDC.

#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <span>
#include <string>

#include "gadget/gadget_config.hpp"
#include "linux/fd.hpp"
#include "linux/file.hpp"

namespace gadget {

class UsbHidGadget {
 public:
  // Create and bind the gadget.  Throws on any failure.
  // Requires root privileges (configfs writes require root).
  static UsbHidGadget create(const GadgetConfig& cfg);

  // Unbind and destroy on destruction.
  ~UsbHidGadget();

  UsbHidGadget(const UsbHidGadget&) = delete;
  UsbHidGadget& operator=(const UsbHidGadget&) = delete;

  UsbHidGadget(UsbHidGadget&&) noexcept;
  UsbHidGadget& operator=(UsbHidGadget&&) noexcept;

  // The /dev/hidgX node opened R/W after a successful create().
  [[nodiscard]] int hidg_fd() const noexcept { return hidg_fd_.get(); }

  // Write one input report (gadget → host).
  // Drops the report if the non-blocking hidg fd is not ready, and throws on
  // hard errors or partial writes.
  void write_input_report(std::span<const std::byte> report);

  // Read one output report (host → gadget).  Returns 0 on EAGAIN; throws on
  // error.
  ssize_t read_output_report(std::span<std::byte> buf);

  // Preload or answer one HID GET_REPORT response on kernels that support
  // the HID gadget GET_REPORT ioctls.
  void write_get_report_response(std::span<const std::byte> report,
                                 bool userspace_request);

  // Return the most recent pending GET_REPORT ID, if the kernel supports it.
  [[nodiscard]] std::optional<uint8_t> pending_get_report_id() const;

  // Idempotent: unbind and remove all ds4bt2usbds4-* gadgets owned by this
  // daemon. Safe to call even if no gadget was created.
  static void cleanup_owned();

  UsbHidGadget() = default;

 private:
  void destroy() noexcept;

  // Snapshot /dev/hidg* before binding so we can detect which new node appears.
  static std::set<std::filesystem::path> enumerate_hidg();

  linux::UniqueFd hidg_fd_;
  std::filesystem::path gadget_root_;
  std::string udc_name_;
  std::string hidg_path_;
  std::string audio_func_name_;  // e.g. "uac1_legacy.usb0" or "uac2.usb0";
                                 // empty if not created
  bool bound_ = false;
  linux::ReportWriteResult last_write_result_ =
      linux::ReportWriteResult::complete;
  uint64_t reports_written_ = 0;
  uint64_t would_block_drops_ = 0;
  uint64_t unavailable_drops_ = 0;
};

}  // namespace gadget
