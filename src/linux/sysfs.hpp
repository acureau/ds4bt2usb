#pragma once
// Helpers for reading sysfs attributes.

#include <filesystem>
#include <optional>
#include <string>

namespace linux {

// Read a sysfs text attribute, trimming trailing whitespace.
// Returns nullopt if the path does not exist.
std::optional<std::string> sysfs_read(
    const std::filesystem::path& path) noexcept;

// Read a sysfs hexadecimal attribute (e.g. "054c\n") as an integer.
// Returns nullopt if the path does not exist or cannot be parsed.
std::optional<unsigned> sysfs_read_hex(
    const std::filesystem::path& path) noexcept;

}  // namespace linux
