// RAII epoll event loop implementation.
#include "linux/epoll.hpp"

#include <unistd.h>

#include <cerrno>
#include <stdexcept>
#include <system_error>

namespace linux {

Epoll::Epoll() {
  int fd = ::epoll_create1(EPOLL_CLOEXEC);
  if (fd < 0)
    throw std::system_error(errno, std::generic_category(), "epoll_create1");
  epoll_fd_.reset(fd);
}

void Epoll::add(int fd, uint32_t events, Callback cb) {
  epoll_event ev{};
  ev.events = events;
  ev.data.fd = fd;
  if (::epoll_ctl(epoll_fd_.get(), EPOLL_CTL_ADD, fd, &ev) < 0) {
    throw std::system_error(errno, std::generic_category(), "epoll_ctl(ADD)");
  }
  callbacks_[fd] = std::move(cb);
}

void Epoll::remove(int fd) {
  ::epoll_ctl(epoll_fd_.get(), EPOLL_CTL_DEL, fd, nullptr);
  callbacks_.erase(fd);
}

bool Epoll::wait(int timeout_ms) {
  constexpr int kMaxEvents = 16;
  epoll_event events[kMaxEvents];

  int n = ::epoll_wait(epoll_fd_.get(), events, kMaxEvents, timeout_ms);
  if (n < 0) {
    if (errno == EINTR) return true;  // Interrupted by signal; keep going.
    throw std::system_error(errno, std::generic_category(), "epoll_wait");
  }

  for (int i = 0; i < n; ++i) {
    int fd = events[i].data.fd;
    auto it = callbacks_.find(fd);
    if (it != callbacks_.end()) {
      it->second(events[i].events);
    }
  }
  return true;
}

}  // namespace linux
