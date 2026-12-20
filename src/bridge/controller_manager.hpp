#pragma once
// Manages the pool of BridgeThreads, one per live DS4 controller.

#include <memory>
#include <mutex>
#include <vector>

#include "bridge/bridge.hpp"
#include "bridge/bridge_thread.hpp"
#include "linux/fd.hpp"

namespace bridge {

class ControllerManager {
 public:
  [[nodiscard]] bool run(const BridgeConfig& cfg,
                         const linux::UniqueFd& signal_fd);

 private:
  unsigned next_index();
  void start_thread(unsigned index, const std::string& hidraw_path,
                    const std::string& udc, std::function<void()> on_ready);
  [[nodiscard]] bool cleanup_finished_threads();
  [[nodiscard]] bool has_thread_for_path(const std::string& hidraw_path);
  [[nodiscard]] bool stop_thread_for_path(const std::string& hidraw_path);
  void stop_all_threads();

  std::mutex mutex_;
  std::vector<std::unique_ptr<BridgeThread>> threads_;
};

}  // namespace bridge
