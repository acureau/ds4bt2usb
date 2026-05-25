// Blocks SIGINT/SIGTERM/SIGHUP/SIGPIPE via sigprocmask and exposes the first
// three as a signalfd for epoll integration. SIGPIPE is blocked-only.
#include "app/shutdown.hpp"

#include <signal.h>
#include <sys/signalfd.h>

#include <atomic>
#include <cerrno>
#include <cstring>
#include <stdexcept>
#include <string>

#include "app/logging.hpp"

namespace app {

namespace {
std::atomic<bool> g_shutdown_requested{false};
}

linux::UniqueFd install_shutdown_handler() {
  sigset_t mask{};
  sigemptyset(&mask);
  sigaddset(&mask, SIGINT);
  sigaddset(&mask, SIGTERM);
  sigaddset(&mask, SIGHUP);
  sigaddset(&mask, SIGPIPE);

  if (sigprocmask(SIG_BLOCK, &mask, nullptr) < 0)
    throw std::runtime_error(std::string("sigprocmask: ") + strerror(errno));

  sigset_t sfd_mask{};
  sigemptyset(&sfd_mask);
  sigaddset(&sfd_mask, SIGINT);
  sigaddset(&sfd_mask, SIGTERM);
  sigaddset(&sfd_mask, SIGHUP);

  int sfd = signalfd(-1, &sfd_mask, SFD_NONBLOCK | SFD_CLOEXEC);
  if (sfd < 0)
    throw std::runtime_error(std::string("signalfd: ") + strerror(errno));

  LOG_DEBUG(
      "Signal handler installed (SIGINT, SIGTERM, SIGHUP via signalfd; SIGPIPE "
      "blocked)");
  return linux::UniqueFd{sfd};
}

bool shutdown_requested() noexcept {
  return g_shutdown_requested.load(std::memory_order_acquire);
}

void signal_shutdown() noexcept {
  g_shutdown_requested.store(true, std::memory_order_release);
}

}  // namespace app
