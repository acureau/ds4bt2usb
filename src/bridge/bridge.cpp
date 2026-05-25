// Thin entry point; delegates entirely to ControllerManager.
#include "bridge/bridge.hpp"

#include "bridge/controller_manager.hpp"

namespace bridge {

int run_bridge(const BridgeConfig& cfg, const linux::UniqueFd& signal_fd) {
  ControllerManager mgr;
  return mgr.run(cfg, signal_fd) ? 0 : 1;
}

}  // namespace bridge
