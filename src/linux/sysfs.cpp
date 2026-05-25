// Reads sysfs text attributes, trimming trailing whitespace.
#include "linux/sysfs.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace linux {

std::optional<std::string> sysfs_read(
    const std::filesystem::path& path) noexcept {
  std::ifstream f(path);
  if (!f) return std::nullopt;
  std::ostringstream ss;
  ss << f.rdbuf();
  std::string s = ss.str();
  // Trim trailing whitespace.
  while (!s.empty() &&
         (s.back() == '\n' || s.back() == '\r' || s.back() == ' '))
    s.pop_back();
  return s;
}

std::optional<unsigned> sysfs_read_hex(
    const std::filesystem::path& path) noexcept {
  auto s = sysfs_read(path);
  if (!s) return std::nullopt;
  try {
    return static_cast<unsigned>(std::stoul(*s, nullptr, 16));
  } catch (...) {
    return std::nullopt;
  }
}

}  // namespace linux
