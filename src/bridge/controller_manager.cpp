// Manages the pool of BridgeThreads, one per live DS4. Enumerates existing
// controllers at start, then handles udev hotplug add/remove events.
#include "bridge/controller_manager.hpp"

#include <libudev.h>
#include <sys/signalfd.h>

#include <algorithm>
#include <format>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>

#include "app/logging.hpp"
#include "app/shutdown.hpp"
#include "bridge/bridge_thread.hpp"
#include "linux/epoll.hpp"
#include "linux/udev.hpp"

namespace bridge {

namespace {

bool is_sony_ds4_bt(const char* vendor, const char* product,
                    const char* bus) noexcept {
  return vendor && product && bus && std::string_view(vendor) == "054c" &&
         (std::string_view(product) == "05c4" ||
          std::string_view(product) == "09cc") &&
         std::string_view(bus) == "bluetooth";
}

}  // namespace

void ControllerManager::start_thread(unsigned index,
                                     const std::string& hidraw_path,
                                     const std::string& udc,
                                     std::function<void()> on_ready) {
  LOG_INFO(std::format("Starting BridgeThread {} for {}", index, hidraw_path));
  auto t = std::make_unique<BridgeThread>(index, hidraw_path, udc,
                                          std::move(on_ready));
  t->start();
  std::lock_guard lock{mutex_};
  threads_.push_back(std::move(t));
}

bool ControllerManager::has_thread_for_path(const std::string& hidraw_path) {
  std::lock_guard lock{mutex_};
  return std::any_of(threads_.begin(), threads_.end(),
                     [&](const std::unique_ptr<BridgeThread>& t) {
                       return t->hidraw_path() == hidraw_path;
                     });
}

bool ControllerManager::stop_thread_for_path(const std::string& hidraw_path) {
  std::lock_guard lock{mutex_};
  auto it = std::find_if(threads_.begin(), threads_.end(),
                         [&](const std::unique_ptr<BridgeThread>& t) {
                           return t->hidraw_path() == hidraw_path;
                         });
  if (it == threads_.end()) return false;

  BridgeThread& thread = **it;
  thread.request_stop();
  thread.join();
  const std::string err = thread.fatal_error();
  if (!err.empty()) {
    LOG_ERROR(std::format("BridgeThread {} fatal: {}", thread.index(), err));
  } else {
    LOG_INFO(std::format("BridgeThread {} stopped after hidraw removal",
                         thread.index()));
  }
  threads_.erase(it);
  return !err.empty();
}

bool ControllerManager::cleanup_finished_threads() {
  std::lock_guard lock{mutex_};
  bool fatal_seen = false;
  threads_.erase(
      std::remove_if(
          threads_.begin(), threads_.end(),
          [&](const std::unique_ptr<BridgeThread>& t) {
            if (!t->done()) return false;
            t->join();
            const std::string err = t->fatal_error();
            if (!err.empty()) {
              fatal_seen = true;
              LOG_ERROR(
                  std::format("BridgeThread {} fatal: {}", t->index(), err));
            } else {
              LOG_INFO(std::format("BridgeThread {} finished", t->index()));
            }
            return true;
          }),
      threads_.end());
  return fatal_seen;
}

void ControllerManager::stop_all_threads() {
  std::lock_guard lock{mutex_};
  for (auto& t : threads_) t->request_stop();
  for (auto& t : threads_) t->join();
  threads_.clear();
}

unsigned ControllerManager::next_index() {
  std::set<unsigned> used;
  for (const auto& t : threads_) used.insert(t->index());
  for (unsigned i = 0;; ++i)
    if (!used.contains(i)) return i;
}

bool ControllerManager::run(const BridgeConfig& cfg,
                            const linux::UniqueFd& signal_fd) {
  // on_ready fires exactly once regardless of how many controllers connect.
  auto ready_once = std::make_shared<std::once_flag>();
  auto make_ready_cb = [&]() -> std::function<void()> {
    if (!cfg.on_ready) return {};
    return
        [ready_once, cb = cfg.on_ready]() { std::call_once(*ready_once, cb); };
  };

  auto devices = linux::udev::find_ds4_bluetooth();
  if (devices.empty())
    LOG_WARN(
        "No DS4 Bluetooth device found at startup. Waiting for hotplug...");

  for (const auto& dev : devices) {
    start_thread(next_index(), dev.hidraw_path.string(), cfg.udc,
                 make_ready_cb());
  }

  struct udev* udev_ctx = udev_new();
  struct udev_monitor* monitor = nullptr;
  linux::UniqueFd monitor_fd;

  if (udev_ctx) {
    monitor = udev_monitor_new_from_netlink(udev_ctx, "udev");
    if (monitor) {
      udev_monitor_filter_add_match_subsystem_devtype(monitor, "hidraw",
                                                      nullptr);
      udev_monitor_enable_receiving(monitor);
      const int monitor_fd_num = udev_monitor_get_fd(monitor);
      if (monitor_fd_num >= 0) {
        monitor_fd.reset(::dup(monitor_fd_num));
        if (!monitor_fd)
          LOG_WARN("udev monitor fd dup failed; hotplug unavailable");
      } else {
        LOG_WARN("udev monitor fd unavailable; hotplug unavailable");
      }
    } else {
      LOG_WARN("udev monitor creation failed; hotplug unavailable");
    }
  } else {
    LOG_WARN("udev context creation failed; hotplug unavailable");
  }

  linux::Epoll ep;
  bool done = false;
  bool ok = true;

  ep.add(signal_fd.get(), EPOLLIN, [&](uint32_t) {
    LOG_INFO("ControllerManager: shutdown signal received");
    app::signal_shutdown();
    done = true;
  });

  if (monitor_fd) {
    ep.add(monitor_fd.get(), EPOLLIN, [&](uint32_t) {
      struct udev_device* dev = udev_monitor_receive_device(monitor);
      if (!dev) return;

      const char* action = udev_device_get_action(dev);
      const char* devnode = udev_device_get_devnode(dev);
      const char* subsystem = udev_device_get_subsystem(dev);

      if (!action || !devnode || !subsystem ||
          std::string_view(subsystem) != "hidraw") {
        udev_device_unref(dev);
        return;
      }

      const std::string path(devnode);
      const char* vendor = udev_device_get_property_value(dev, "ID_VENDOR_ID");
      const char* product = udev_device_get_property_value(dev, "ID_MODEL_ID");
      const char* bus = udev_device_get_property_value(dev, "ID_BUS");

      if (std::string_view(action) == "add") {
        if (is_sony_ds4_bt(vendor, product, bus)) {
          if (cleanup_finished_threads()) {
            ok = false;
            done = true;
          } else if (has_thread_for_path(path)) {
            LOG_DEBUG("DS4 hidraw already bridged, ignoring hotplug add: " +
                      path);
          } else {
            LOG_INFO("DS4 connected via hotplug: " + path);
            start_thread(next_index(), path, cfg.udc, make_ready_cb());
          }
        }
      } else if (std::string_view(action) == "remove") {
        LOG_INFO("hidraw removed: " + path);
        if (stop_thread_for_path(path)) {
          ok = false;
          done = true;
        }
      }

      udev_device_unref(dev);
    });
  }

  LOG_INFO(std::format("ControllerManager running with {} controller(s)",
                       threads_.size()));

  while (!done) {
    ep.wait(/*timeout_ms=*/500);
    if (cleanup_finished_threads()) {
      ok = false;
      done = true;
    }
  }

  LOG_INFO("ControllerManager stopping all threads...");
  stop_all_threads();

  if (monitor) udev_monitor_unref(monitor);
  if (udev_ctx) udev_unref(udev_ctx);

  LOG_INFO("ControllerManager shut down cleanly");
  return ok;
}

}  // namespace bridge
