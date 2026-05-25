#pragma once
// RAII wrapper for epoll.
// Provides a simple event loop helper.

#include <sys/epoll.h>

#include <cstdint>
#include <functional>
#include <unordered_map>

#include "linux/fd.hpp"

namespace linux {

class Epoll {
 public:
  // Callback invoked with the epoll_event flags when the fd is ready.
  using Callback = std::function<void(uint32_t events)>;

  Epoll();

  Epoll(const Epoll&) = delete;
  Epoll& operator=(const Epoll&) = delete;
  Epoll(Epoll&&) = default;
  Epoll& operator=(Epoll&&) = default;

  // Add fd with given events mask (e.g. EPOLLIN | EPOLLET).
  // cb is invoked from run() when the fd is ready.
  void add(int fd, uint32_t events, Callback cb);

  // Remove fd from the epoll set.
  void remove(int fd);

  // Wait for events. Calls callbacks inline. Returns false if shutdown_fd
  // becomes readable (or if a fatal error occurs). Timeout in milliseconds;
  // -1 = wait indefinitely.
  bool wait(int timeout_ms = -1);

  [[nodiscard]] int fd() const noexcept { return epoll_fd_.get(); }

 private:
  UniqueFd epoll_fd_;
  std::unordered_map<int, Callback> callbacks_;
};

}  // namespace linux
