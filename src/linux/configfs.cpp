// configfs mount helpers and UDC selection. Prefers dummy_udc.{index};
// falls back to the Nth entry in /sys/class/udc.
#include "linux/configfs.hpp"

#include <sys/mount.h>
#include <sys/vfs.h>

#include <algorithm>
#include <cerrno>
#include <format>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

#include "app/logging.hpp"
#include "linux/file.hpp"

namespace linux::configfs {

namespace {

constexpr unsigned long kConfigfsMagic = 0x62656570UL;

std::string path_list_text(const std::vector<std::filesystem::path>& paths) {
  if (paths.empty()) return "(none)";

  std::string out;
  for (const auto& path : paths) {
    if (!out.empty()) out += ", ";
    out += path.string();
  }
  return out;
}

}  // namespace

std::vector<std::filesystem::path> list_udcs() {
  const std::filesystem::path udc_dir{"/sys/class/udc"};

  std::vector<std::filesystem::path> udcs;
  std::error_code ec;
  if (!std::filesystem::exists(udc_dir, ec) || ec) return udcs;

  for (auto it = std::filesystem::directory_iterator(udc_dir, ec);
       !ec && it != std::filesystem::directory_iterator(); it.increment(ec)) {
    udcs.push_back(it->path().filename());
  }
  std::sort(udcs.begin(), udcs.end());
  return udcs;
}

bool is_mounted() noexcept {
  struct statfs st{};
  const std::filesystem::path mountpoint{kConfigfsMount};
  if (::statfs(mountpoint.c_str(), &st) < 0) return false;
  return static_cast<unsigned long>(st.f_type) == kConfigfsMagic;
}

std::filesystem::path find_udc(unsigned index) {
  const std::filesystem::path udc_dir{"/sys/class/udc"};
  if (!std::filesystem::exists(udc_dir)) {
    throw std::runtime_error("UDC directory not found: " + udc_dir.string() +
                             " — is dummy_hcd loaded?");
  }

  // Prefer the canonical dummy_udc name for this index.
  const std::string preferred = "dummy_udc." + std::to_string(index);
  if (std::filesystem::exists(udc_dir / preferred)) {
    LOG_DEBUG(std::format("UDC auto-select index {}: preferred {}", index,
                          preferred));
    return preferred;
  }

  // Fall back to the Nth entry in sorted order.
  auto udcs = list_udcs();
  LOG_DEBUG(std::format(
      "UDC auto-select index {}: preferred {} missing, available=[{}]", index,
      preferred, path_list_text(udcs)));

  if (index < udcs.size()) {
    return udcs[index];
  }

  throw std::runtime_error(
      "No UDC found for index " + std::to_string(index) + " in " +
      udc_dir.string() +
      " — is dummy_hcd loaded with num=" + std::to_string(index + 1) + "?");
}

void ensure_mounted() {
  const std::filesystem::path mountpoint{kConfigfsMount};
  if (is_mounted()) {
    LOG_DEBUG("configfs already mounted at " + mountpoint.string());
    return;
  }
  if (!std::filesystem::exists(mountpoint)) {
    throw std::runtime_error("configfs mount point missing: " +
                             mountpoint.string());
  }

  int rc = ::mount("none", mountpoint.c_str(), "configfs", 0, nullptr);
  if (rc < 0) {
    throw std::system_error(errno, std::generic_category(),
                            "mount configfs at " + mountpoint.string());
  }
  LOG_INFO("Mounted configfs at " + mountpoint.string());
}

}  // namespace linux::configfs
