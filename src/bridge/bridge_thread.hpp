#pragma once
// Per-controller bridge thread owning the BT↔USB epoll hot-loop.

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

#include "linux/fd.hpp"

namespace bridge {

class BridgeThread {
 public:
  BridgeThread(unsigned index, std::string hidraw_path, std::string udc,
               std::function<void()> on_ready = {});
  ~BridgeThread();

  BridgeThread(const BridgeThread&) = delete;
  BridgeThread& operator=(const BridgeThread&) = delete;
  BridgeThread(BridgeThread&&) = delete;
  BridgeThread& operator=(BridgeThread&&) = delete;

  void start();
  void request_stop() noexcept;
  void join();

  [[nodiscard]] bool done() const noexcept {
    return done_.load(std::memory_order_acquire);
  }
  [[nodiscard]] unsigned index() const noexcept { return index_; }
  [[nodiscard]] const std::string& hidraw_path() const noexcept {
    return hidraw_path_;
  }
  [[nodiscard]] std::string fatal_error() const;

 private:
  void run() noexcept;
  void record_fatal_error(std::string message) noexcept;

  unsigned index_;
  std::string hidraw_path_;
  std::string udc_;
  std::function<void()> on_ready_;
  linux::UniqueFd stop_fd_;
  std::thread thread_;
  std::atomic<bool> done_{false};
  mutable std::mutex status_mutex_;
  std::string fatal_error_;
};

}  // namespace bridge
