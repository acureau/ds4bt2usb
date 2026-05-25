#pragma once
// Loads required kernel modules (libcomposite, dummy_hcd, usb_f_hid)
// via fork+execvp(modprobe). No shell involved.

namespace linux {

// Load kernel modules required for the USB gadget bridge.
// Uses fork+execvp(modprobe) — no shell injection risk.
// Each module is skipped if already loaded. Failures are logged as warnings.
void load_required_modules() noexcept;

}  // namespace linux
