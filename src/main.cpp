// Daemon entry point. Initializes logging, loads kernel modules, verifies a
// BT DS4 is present, then delegates to run_bridge for the process lifetime.
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <format>
#include <stdexcept>

#include "app/logging.hpp"
#include "app/run_state.hpp"
#include "app/shutdown.hpp"
#include "bridge/bridge.hpp"
#include "gadget/usb_hid_gadget.hpp"
#include "linux/modules.hpp"
#include "linux/udev.hpp"

static std::filesystem::path log_file_path() {
  const std::filesystem::path log_dir = "/var/log/ds4bt2usb";
  std::time_t t = std::time(nullptr);
  struct tm tm_buf{};
  gmtime_r(&t, &tm_buf);
  char stamp[32];
  std::strftime(stamp, sizeof(stamp), "%Y-%m-%d-%H%M%S", &tm_buf);
  return log_dir / std::format("ds4bt2usb-{}.log", stamp);
}

// atexit handler: idempotent gadget cleanup so SIGKILL survivors are recovered.
static void atexit_cleanup() noexcept { gadget::UsbHidGadget::cleanup_owned(); }

static void fatal(const std::filesystem::path& log_path) {
  std::fprintf(stderr, "fatal: see log at %s\n", log_path.c_str());
}

int main() {
  const auto log_path = log_file_path();
  app::log_init(app::LogLevel::debug, log_path);
  app::log_rotate(log_path.parent_path());

  linux::load_required_modules();

  auto devices = linux::udev::find_ds4_bluetooth();
  if (devices.empty()) {
    LOG_ERROR(
        "no DualShock 4 Bluetooth controller found — pair the controller "
        "first");
    fatal(log_path);
    return 1;
  }

  LOG_INFO("ds4bt2usb starting");

  std::atexit(atexit_cleanup);

  linux::UniqueFd signal_fd;
  try {
    signal_fd = app::install_shutdown_handler();
  } catch (const std::exception& e) {
    LOG_ERROR(std::string("install_shutdown_handler: ") + e.what());
    fatal(log_path);
    return 1;
  }

  // Recover stale run state from a previous crash.
  {
    auto stale = app::read_stale_run_state();
    if (!stale.pid.empty()) {
      LOG_INFO(std::format(
          "Stale run state found (pid {}); running gadget cleanup", stale.pid));
      gadget::UsbHidGadget::cleanup_owned();
      app::clear_run_state();
    }
  }

  bridge::BridgeConfig cfg;

  int result = 0;
  try {
    result = bridge::run_bridge(cfg, signal_fd);
  } catch (const std::exception& e) {
    LOG_ERROR(std::string("bridge fatal: ") + e.what());
    fatal(log_path);
    result = 1;
  }

  LOG_INFO(std::format("ds4bt2usb exiting (result={})", result));
  return result;
}
