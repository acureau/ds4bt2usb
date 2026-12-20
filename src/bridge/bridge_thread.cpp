// Per-controller bridge thread. Suppresses the real BT DS4 from the desktop
// (EVIOCGRAB + ACL deny), creates a virtual USB DS4 gadget, and runs an epoll
// hot-loop forwarding reports between BT and USB at SCHED_FIFO priority.
// Output reports accumulate state across valid-bit-selected fields so a
// rumble-only update doesn't zero the lightbar.
#include "bridge/bridge_thread.hpp"

#include <pthread.h>
#include <sched.h>
#include <sys/eventfd.h>
#include <sys/timerfd.h>
#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <format>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

#include "app/logging.hpp"
#include "ds4/ds4_bt.hpp"
#include "ds4/ds4_state.hpp"
#include "ds4/ds4_usb.hpp"
#include "linux/acl.hpp"
#include "linux/epoll.hpp"
#include "linux/evdev_grab.hpp"
#include "linux/udev.hpp"

namespace bridge {

namespace {

std::string resolve_hidden_user(const std::string& preferred_user) {
  if (!preferred_user.empty()) return preferred_user;
  if (const char* sudo_user = std::getenv("SUDO_USER")) return sudo_user;
  if (const char* user = std::getenv("USER")) return user;
  return {};
}

bool is_disconnect_error(int err) noexcept {
  return err == ENODEV || err == ENOTCONN || err == EIO || err == ESHUTDOWN ||
         err == EPIPE;
}

}  // namespace

BridgeThread::BridgeThread(unsigned index, std::string hidraw_path,
                           std::string udc, std::function<void()> on_ready)
    : index_(index),
      hidraw_path_(std::move(hidraw_path)),
      udc_(std::move(udc)),
      on_ready_(std::move(on_ready)) {
  int fd = ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
  if (fd < 0)
    throw std::system_error(errno, std::generic_category(), "eventfd");
  stop_fd_.reset(fd);
}

BridgeThread::~BridgeThread() {
  request_stop();
  if (thread_.joinable()) thread_.join();
}

void BridgeThread::start() {
  thread_ = std::thread([this] { run(); });
}

void BridgeThread::request_stop() noexcept {
  if (!stop_fd_) return;
  const uint64_t val = 1;
  ::write(stop_fd_.get(), &val, sizeof(val));
}

void BridgeThread::join() {
  if (thread_.joinable()) thread_.join();
}

std::string BridgeThread::fatal_error() const {
  std::lock_guard lock{status_mutex_};
  return fatal_error_;
}

void BridgeThread::record_fatal_error(std::string message) noexcept {
  try {
    std::lock_guard lock{status_mutex_};
    if (fatal_error_.empty()) fatal_error_ = std::move(message);
  } catch (...) {
  }
}

void BridgeThread::run() noexcept {
  const std::string tag = std::format("[BridgeThread {}]", index_);
  LOG_INFO(tag + " starting — hidraw: " + hidraw_path_);

  // Elevate to SCHED_FIFO priority 1 for minimal epoll wake latency.
  {
    struct sched_param rt{};
    rt.sched_priority = 1;
    const int rc = ::pthread_setschedparam(::pthread_self(), SCHED_FIFO, &rt);
    if (rc != 0) {
      LOG_WARN(
          tag +
          std::format(" SCHED_FIFO unavailable ({}); expect scheduler jitter",
                      std::strerror(rc)));
    } else {
      LOG_DEBUG(tag + " SCHED_FIFO priority 1 set");
    }
  }

  try {
    ds4::RealDs4Bt real_ds4 =
        ds4::RealDs4Bt::open(hidraw_path_, /*dump_reports=*/false);

    // Suppress the real BT device from the desktop.
    std::vector<linux::EvdevGrab> evdev_grabs;
    std::vector<linux::HiddenDeviceNode> hidden_nodes;

    const std::string hidden_user = resolve_hidden_user({});
    if (hidden_user.empty()) {
      LOG_WARN(tag + " could not determine desktop user for ACL hide");
    }

    auto devices = linux::udev::find_ds4_bluetooth();
    for (const auto& d : devices) {
      if (d.hidraw_path.string() != hidraw_path_) continue;

      auto input_nodes = linux::udev::find_sibling_event_nodes(d.syspath);
      for (const auto& node : input_nodes) {
        const std::string filename = node.filename().string();
        if (filename.starts_with("event")) {
          try {
            evdev_grabs.emplace_back(node);
            LOG_INFO(tag + " grabbed: " + node.string());
          } catch (const std::exception& e) {
            LOG_WARN(tag + " could not grab " + node.string() + ": " +
                     e.what());
          }
        }
        if (!hidden_user.empty()) {
          try {
            hidden_nodes.push_back(
                linux::HiddenDeviceNode::deny_user(node, hidden_user));
            LOG_INFO(std::format("{} ACL deny {} for {}", tag, node.string(),
                                 hidden_user));
          } catch (const std::exception& e) {
            LOG_WARN(tag + " ACL deny failed on " + node.string() + ": " +
                     e.what());
          }
        }
      }
    }
    if (!hidden_user.empty()) {
      try {
        hidden_nodes.push_back(
            linux::HiddenDeviceNode::deny_user(hidraw_path_, hidden_user));
        LOG_INFO(std::format("{} ACL deny {} for {}", tag, hidraw_path_,
                             hidden_user));
      } catch (const std::exception& e) {
        LOG_WARN(tag + " ACL deny failed on hidraw: " + e.what());
      }
    }

    // DS4 v2 USB identity — best game compatibility.
    const std::string usb_profile = ds4::resolve_ds4_usb_profile(
        ds4::kDs4ProfileAuto, real_ds4.product_id());
    LOG_INFO(std::format("{} USB profile {} for real DS4 PID {:04x}", tag,
                         usb_profile, real_ds4.product_id()));

    ds4::VirtualDs4Usb virtual_ds4 = ds4::VirtualDs4Usb::create(
        index_, usb_profile, udc_, real_ds4.physical(), real_ds4.unique(),
        real_ds4.firmware_report(), real_ds4.bt_calibration_report(),
        /*dump_reports=*/false);

    linux::Epoll ep;
    bool done = false;
    ds4::Ds4State latest_state = ds4::ds4_neutral();
    uint64_t bt_states_seen = 0;
    uint64_t usb_outputs_seen = 0;
    ds4::Ds4Output accumulated_output{};  // merged state to send to real DS4
    std::optional<ds4::Ds4Output> last_output;  // last value actually sent
    std::once_flag ready_flag;

    ep.add(stop_fd_.get(), EPOLLIN, [&](uint32_t) {
      LOG_INFO(tag + " stop requested");
      done = true;
    });

    ep.add(real_ds4.fd(), EPOLLIN, [&](uint32_t events) {
      if (events & (EPOLLERR | EPOLLHUP)) {
        LOG_INFO(tag + " controller disconnected");
        done = true;
        return;
      }
      std::optional<ds4::Ds4State> state;
      try {
        state = real_ds4.read_state();
      } catch (const std::system_error& e) {
        if (is_disconnect_error(e.code().value())) {
          LOG_INFO(tag + " controller disconnected: " + e.what());
          done = true;
          return;
        }
        throw;
      }
      if (!state) return;
      latest_state = *state;
      ++bt_states_seen;
      try {
        virtual_ds4.send_state(latest_state);
        if (bt_states_seen == 1 && on_ready_) {
          std::call_once(ready_flag, [this] {
            LOG_INFO(std::format("[BridgeThread {}] controller live", index_));
            on_ready_();
          });
        }
      } catch (const std::exception& e) {
        const std::string message =
            std::string("send_state failed: ") + e.what();
        record_fatal_error(message);
        LOG_ERROR(tag + " " + message);
        done = true;
      }
    });

    ep.add(virtual_ds4.fd(), EPOLLIN | EPOLLPRI, [&](uint32_t events) {
      if (events & EPOLLPRI) {
        try {
          virtual_ds4.service_pending_get_report();
        } catch (const std::exception& e) {
          LOG_WARN(tag + " GET_REPORT service failed: " + e.what());
        }
      }
      if (events & EPOLLIN) {
        auto out = virtual_ds4.read_output();
        if (!out) return;
        ++usb_outputs_seen;
        // Merge only fields the host declared valid via valid_flag0 bits.
        constexpr uint8_t kRumble = 0x01;
        constexpr uint8_t kLightbar = 0x02;
        constexpr uint8_t kBlink = 0x04;
        if (out->valid_flags & kRumble) {
          accumulated_output.rumble_right = out->rumble_right;
          accumulated_output.rumble_left = out->rumble_left;
        }
        if (out->valid_flags & kLightbar) {
          accumulated_output.lightbar_r = out->lightbar_r;
          accumulated_output.lightbar_g = out->lightbar_g;
          accumulated_output.lightbar_b = out->lightbar_b;
        }
        if (out->valid_flags & kBlink) {
          accumulated_output.flash_on = out->flash_on;
          accumulated_output.flash_off = out->flash_off;
        }
        if (out->valid_flags == 0) return;  // nothing valid in this report
        if (last_output && accumulated_output == *last_output)
          return;  // no change
        try {
          real_ds4.send_output(accumulated_output);
          last_output = accumulated_output;
        } catch (const std::exception& e) {
          LOG_WARN(tag + " send_output failed: " + e.what());
        }
      }
    });

    // Resend at ~62.5 Hz so the host sees live reports even when the controller
    // is idle.
    const int tfd =
        ::timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
    if (tfd < 0)
      throw std::system_error(errno, std::generic_category(), "timerfd_create");
    linux::UniqueFd timer_fd{tfd};

    struct itimerspec spec{};
    spec.it_value.tv_nsec = 16'000'000;
    spec.it_interval.tv_nsec = 16'000'000;
    ::timerfd_settime(tfd, 0, &spec, nullptr);

    ep.add(tfd, EPOLLIN, [&](uint32_t) {
      uint64_t count = 0;
      ::read(tfd, &count, sizeof(count));
      try {
        virtual_ds4.send_state(latest_state);
      } catch (const std::exception& e) {
        LOG_WARN(tag + " periodic send_state: " + e.what());
      }
    });

    LOG_INFO(tag + " bridge loop running");

    while (!done) ep.wait(/*timeout_ms=*/100);

    LOG_INFO(std::format("{} bridge loop exited (bt_states={} usb_outputs={})",
                         tag, bt_states_seen, usb_outputs_seen));

  } catch (const std::exception& e) {
    record_fatal_error(e.what());
    LOG_ERROR(tag + " fatal error: " + e.what());
  }

  done_.store(true, std::memory_order_release);
}

}  // namespace bridge
