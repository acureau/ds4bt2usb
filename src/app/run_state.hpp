#pragma once
// Runtime state files for crash-safe cleanup.
//
// While the bridge is running the daemon writes key paths into:
//   /run/ds4bt2usbds4/{pid,gadget-path,udc,hidg-path,real-hidraw}
//
// On clean exit the RAII destructor removes these files.
// The cleanup command reads the same directory to find and remove any stale
// gadget or ACL state left by a previous crashed run.

#include <filesystem>
#include <string>
#include <string_view>

namespace app {

inline constexpr std::string_view kRunStateDir = "/run/ds4bt2usbds4";

// RAII helper that writes a single runtime state file and removes it on
// destruction (only if the recorded PID still matches the current process).
class RunStateGuard {
 public:
  // Write text to kRunStateDir/<filename>.
  // Does not throw: failures are silently ignored so they cannot mask bridge
  // errors.
  static RunStateGuard write(std::string_view filename,
                             std::string_view text) noexcept;

  ~RunStateGuard() noexcept;

  RunStateGuard(const RunStateGuard&) = delete;
  RunStateGuard& operator=(const RunStateGuard&) = delete;

  RunStateGuard(RunStateGuard&&) noexcept;
  RunStateGuard& operator=(RunStateGuard&&) noexcept;

  RunStateGuard() = default;  // creates an inactive guard (no file written)

  std::filesystem::path path_;
  bool active_ = false;
};

// Write all standard run-state files for a bridge instance.
// Returns the guards in the order: pid, gadget-path, udc, hidg-path,
// real-hidraw. Pass an empty string_view for any field that is not yet known;
// you can construct separate guards later with RunStateGuard::write.
struct RunStateBundle {
  RunStateGuard pid;
  RunStateGuard gadget_path;
  RunStateGuard udc;
  RunStateGuard hidg_path;
  RunStateGuard real_hidraw;
};

RunStateBundle write_run_state(std::string_view gadget_path_str,
                               std::string_view udc_str,
                               std::string_view hidg_path_str,
                               std::string_view real_hidraw_str) noexcept;

// Read all run-state files from kRunStateDir. Returns empty strings for any
// file that does not exist or cannot be read. Called by cmd_cleanup.
struct StaleRunState {
  std::string pid;
  std::string gadget_path;
  std::string udc;
  std::string hidg_path;
  std::string real_hidraw;
};

StaleRunState read_stale_run_state() noexcept;

// Remove all run-state files regardless of PID. Called by cmd_cleanup.
void clear_run_state() noexcept;

}  // namespace app
