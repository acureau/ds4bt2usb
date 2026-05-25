// Synchronous file I/O helpers for configfs/sysfs and the HID gadget node.
#include "linux/file.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <format>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <system_error>

namespace linux {

namespace {

ssize_t posix_write(int fd, const void* buf, size_t count) noexcept {
  return ::write(fd, buf, count);
}

WriteFunction effective_writer(WriteFunction writer) noexcept {
  return writer ? writer : &posix_write;
}

std::string write_context(std::string_view context) {
  return std::string("write ") + std::string(context);
}

bool endpoint_unavailable_errno(int err) noexcept {
  return err == ESHUTDOWN || err == ENODEV || err == EPIPE;
}

}  // namespace

void write_all(int fd, std::span<const std::byte> data,
               std::string_view context, WriteFunction writer) {
  auto fn = effective_writer(writer);

  size_t offset = 0;
  while (offset < data.size()) {
    const auto* chunk = static_cast<const void*>(data.data() + offset);
    const size_t remaining = data.size() - offset;
    ssize_t written = fn(fd, chunk, remaining);
    if (written < 0) {
      if (errno == EINTR) continue;
      throw std::system_error(errno, std::generic_category(),
                              write_context(context));
    }
    if (written == 0) {
      throw std::runtime_error(
          std::format("short write to {}: wrote {} of {} bytes", context,
                      offset, data.size()));
    }
    offset += static_cast<size_t>(written);
  }
}

ReportWriteResult write_report_once(int fd, std::span<const std::byte> report,
                                    std::string_view context,
                                    bool allow_would_block,
                                    WriteFunction writer) {
  if (report.empty()) return ReportWriteResult::complete;

  auto fn = effective_writer(writer);
  for (;;) {
    ssize_t written =
        fn(fd, static_cast<const void*>(report.data()), report.size());
    if (written < 0) {
      if (errno == EINTR) continue;
      if (allow_would_block && (errno == EAGAIN || errno == EWOULDBLOCK)) {
        return ReportWriteResult::would_block;
      }
      if (allow_would_block && endpoint_unavailable_errno(errno)) {
        return ReportWriteResult::unavailable;
      }
      throw std::system_error(errno, std::generic_category(),
                              write_context(context));
    }
    if (static_cast<size_t>(written) != report.size()) {
      throw std::runtime_error(
          std::format("partial write to {}: wrote {} of {} bytes", context,
                      written, report.size()));
    }
    return ReportWriteResult::complete;
  }
}

void write_text_file(const std::filesystem::path& path, std::string_view text) {
  int fd = ::open(path.c_str(), O_WRONLY | O_CLOEXEC);
  if (fd < 0) {
    throw std::system_error(errno, std::generic_category(),
                            "open(" + path.string() + ")");
  }

  int saved_errno = 0;
  bool close_failed = false;
  try {
    auto bytes = std::as_bytes(std::span<const char>(text.data(), text.size()));
    write_all(fd, bytes, path.string());
  } catch (...) {
    saved_errno = errno;
    close_failed = (::close(fd) < 0);
    if (close_failed && saved_errno == 0) saved_errno = errno;
    errno = saved_errno;
    throw;
  }

  if (::close(fd) < 0) {
    throw std::system_error(errno, std::generic_category(),
                            "close(" + path.string() + ")");
  }
}

void write_binary_file(const std::filesystem::path& path,
                       std::span<const std::byte> data) {
  int fd = ::open(path.c_str(), O_WRONLY | O_CLOEXEC);
  if (fd < 0) {
    throw std::system_error(errno, std::generic_category(),
                            "open(" + path.string() + ")");
  }

  try {
    write_all(fd, data, path.string());
  } catch (...) {
    const int saved_errno = errno;
    ::close(fd);
    errno = saved_errno;
    throw;
  }

  if (::close(fd) < 0) {
    throw std::system_error(errno, std::generic_category(),
                            "close(" + path.string() + ")");
  }
}

std::string read_text_file(const std::filesystem::path& path) {
  std::ifstream f(path);
  if (!f) {
    throw std::system_error(errno, std::generic_category(),
                            "open(" + path.string() + ")");
  }
  std::ostringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

void mkdir_checked(const std::filesystem::path& path) {
  if (::mkdir(path.c_str(), 0755) < 0 && errno != EEXIST) {
    throw std::system_error(errno, std::generic_category(),
                            "mkdir(" + path.string() + ")");
  }
}

void rmdir_if_exists(const std::filesystem::path& path) {
  if (::rmdir(path.c_str()) < 0 && errno != ENOENT) {
    throw std::system_error(errno, std::generic_category(),
                            "rmdir(" + path.string() + ")");
  }
}

void unlink_if_exists(const std::filesystem::path& path) {
  if (::unlink(path.c_str()) < 0 && errno != ENOENT) {
    throw std::system_error(errno, std::generic_category(),
                            "unlink(" + path.string() + ")");
  }
}

void symlink_checked(const std::filesystem::path& target,
                     const std::filesystem::path& link_path) {
  if (::symlink(target.c_str(), link_path.c_str()) < 0) {
    throw std::system_error(
        errno, std::generic_category(),
        "symlink(" + target.string() + " -> " + link_path.string() + ")");
  }
}

bool path_exists(const std::filesystem::path& path) noexcept {
  struct stat st{};
  return ::stat(path.c_str(), &st) == 0;
}

}  // namespace linux
