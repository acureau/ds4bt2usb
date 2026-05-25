#pragma once
// File logger writing timestamped lines to /var/log/ds4bt2usb/. Macros filter
// at a global atomic level to avoid lock contention on the hot path.

#include <filesystem>
#include <string_view>

namespace app {

enum class LogLevel : int {
  debug = 0,
  info = 1,
  warn = 2,
  error = 3,
};

// Open log_file for appending (creates directories as needed).
// Default level is debug. Falls back to stderr if the file cannot be opened.
void log_init(LogLevel level, const std::filesystem::path& log_file) noexcept;

// Delete log files in log_dir older than max_age_days. Call after log_init.
void log_rotate(const std::filesystem::path& log_dir,
                int max_age_days = 7) noexcept;

LogLevel log_level() noexcept;

void log_write(LogLevel level, const char* file, int line,
               std::string_view msg) noexcept;

}  // namespace app

#define LOG_DEBUG(msg)                                                 \
  do {                                                                 \
    if (app::log_level() <= app::LogLevel::debug)                      \
      app::log_write(app::LogLevel::debug, __FILE__, __LINE__, (msg)); \
  } while (false)

#define LOG_INFO(msg)                                                 \
  do {                                                                \
    if (app::log_level() <= app::LogLevel::info)                      \
      app::log_write(app::LogLevel::info, __FILE__, __LINE__, (msg)); \
  } while (false)

#define LOG_WARN(msg)                                                 \
  do {                                                                \
    if (app::log_level() <= app::LogLevel::warn)                      \
      app::log_write(app::LogLevel::warn, __FILE__, __LINE__, (msg)); \
  } while (false)

#define LOG_ERROR(msg)                                               \
  do {                                                               \
    app::log_write(app::LogLevel::error, __FILE__, __LINE__, (msg)); \
  } while (false)
