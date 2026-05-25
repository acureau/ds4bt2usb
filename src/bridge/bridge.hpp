#pragma once
// Top-level bridge entry point. Delegates to ControllerManager.

#include <functional>
#include <string>

#include "linux/fd.hpp"

namespace bridge {

struct BridgeConfig {
  std::string udc;                 // empty = auto-select
  std::function<void()> on_ready;  // called once when first controller is live
};

// Run the full bridge until a shutdown signal is received.
// Returns 0 on clean shutdown, non-zero on fatal error.
int run_bridge(const BridgeConfig& cfg, const linux::UniqueFd& signal_fd);

}  // namespace bridge
