#pragma once
// Helpers for filesystem and sysfs/configfs file operations.
// All writes are synchronous. Removal helpers are idempotent.

#include <sys/types.h>

#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace linux {

using WriteFunction = ssize_t (*)(int fd, const void* buf, size_t count);

enum class ReportWriteResult {
  complete,
  would_block,
  unavailable,
};

// Write the full byte span to an already-open fd.
// Retries on EINTR and loops until all bytes are written.
// Throws on hard error or zero-byte progress.
void write_all(int fd, std::span<const std::byte> data,
               std::string_view context, WriteFunction writer = nullptr);

// Write one report to an already-open fd in a single successful write() call.
// Retries on EINTR. When allowed, reports EAGAIN as would_block and reports
// transient gadget endpoint teardown as unavailable.
// Throws on any other error or if write() reports only a partial report.
ReportWriteResult write_report_once(int fd, std::span<const std::byte> report,
                                    std::string_view context,
                                    bool allow_would_block = false,
                                    WriteFunction writer = nullptr);

// Write a text value (e.g. "0x054c\n") to a sysfs/configfs attribute.
// Throws std::system_error on failure.
void write_text_file(const std::filesystem::path& path, std::string_view text);

// Write raw bytes to a configfs binary attribute (e.g. report_desc).
// Throws std::system_error on failure.
void write_binary_file(const std::filesystem::path& path,
                       std::span<const std::byte> data);

// Read entire file contents as a string.
// Throws std::system_error on failure.
std::string read_text_file(const std::filesystem::path& path);

// Create directory; throw on failure unless it already exists.
void mkdir_checked(const std::filesystem::path& path);

// Remove directory if it exists; no-op if absent.
void rmdir_if_exists(const std::filesystem::path& path);

// Remove regular file or symlink if it exists; no-op if absent.
void unlink_if_exists(const std::filesystem::path& path);

// Create a symlink target -> link_path; throw on failure.
void symlink_checked(const std::filesystem::path& target,
                     const std::filesystem::path& link_path);

// Return true if path exists (does not throw).
bool path_exists(const std::filesystem::path& path) noexcept;

}  // namespace linux
