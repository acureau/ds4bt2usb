#pragma once
// Testable configfs gadget cleanup helpers.

#include <filesystem>
#include <functional>
#include <string_view>

namespace gadget {

struct ConfigfsCleanupOps {
  std::function<void(const std::filesystem::path&, std::string_view)>
      write_text;
  std::function<void(const std::filesystem::path&)> unlink;
  std::function<void(const std::filesystem::path&)> rmdir;
  std::function<void(std::string_view, const std::filesystem::path&,
                     std::string_view)>
      warn;
};

[[nodiscard]] ConfigfsCleanupOps real_configfs_cleanup_ops();

void destroy_configfs_gadget_tree(const std::filesystem::path& root, bool bound,
                                  const ConfigfsCleanupOps& ops) noexcept;

void destroy_configfs_gadget_tree(const std::filesystem::path& root,
                                  bool bound) noexcept;

}  // namespace gadget
