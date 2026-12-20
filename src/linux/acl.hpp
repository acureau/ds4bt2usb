#pragma once
// ACL-based device node hiding.
// Denies access to a real DS4 device node for the desktop user so Steam/SDL
// cannot open the real Bluetooth device while the bridge is running.
//
// Falls back to chmod if libacl is not available (less precise).

#include <filesystem>
#include <string>
#include <vector>

namespace linux {

// RAII object representing a suppressed device node.
// On destruction, restores the original ACL (or permissions).
class HiddenDeviceNode {
 public:
  // Apply an ACL deny entry for username on path.
  // Throws std::system_error or std::runtime_error on failure.
  static HiddenDeviceNode deny_user(const std::filesystem::path& path,
                                    const std::string& username);

  ~HiddenDeviceNode() noexcept;

  HiddenDeviceNode(const HiddenDeviceNode&) = delete;
  HiddenDeviceNode& operator=(const HiddenDeviceNode&) = delete;

  HiddenDeviceNode(HiddenDeviceNode&&) noexcept;
  HiddenDeviceNode& operator=(HiddenDeviceNode&&) noexcept;

 private:
  HiddenDeviceNode() = default;
  void restore() noexcept;

  std::filesystem::path path_;
  std::string saved_acl_text_;  // empty if ACL not available
  mode_t saved_mode_ = 0;
  bool active_ = false;
};

// Suppress a list of device nodes for a user.
// Returns one HiddenDeviceNode per path.
std::vector<HiddenDeviceNode> hide_device_nodes(
    const std::vector<std::filesystem::path>& paths,
    const std::string& username);

}  // namespace linux
