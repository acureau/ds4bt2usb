#pragma once
// Signal-based shutdown token.
// Installs handlers for SIGINT and SIGTERM; exposes a signalfd for epoll.

#include "linux/fd.hpp"

namespace app {

// Install signal handlers and open a signalfd.
// Call once at startup, before any threads are spawned.
// Returns an UniqueFd wrapping the signalfd, or throws on error.
linux::UniqueFd install_shutdown_handler();

// Mark that a shutdown signal has been received.
// Thread-safe. Call from the signalfd-readable callback.
void signal_shutdown() noexcept;

// Returns true if a shutdown signal has been received.
// Thread-safe; usable without epoll for simple polling loops.
bool shutdown_requested() noexcept;

}  // namespace app
