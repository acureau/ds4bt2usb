// File logger implementation. Single global mutex and FILE* protect concurrent
// writes; the atomic log level enables lockless level filtering on the hot
// path.
#include "app/logging.hpp"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <stdexcept>

namespace app {

namespace {

std::atomic<int> g_log_level{static_cast<int>(LogLevel::debug)};
std::mutex g_log_mutex;
FILE* g_log_file = nullptr;     // null → discard messages until log_init()
bool g_log_file_owned = false;  // false when g_log_file aliases stderr

const char* level_str(LogLevel l) noexcept {
  switch (l) {
    case LogLevel::debug:
      return "DEBUG";
    case LogLevel::info:
      return "INFO ";
    case LogLevel::warn:
      return "WARN ";
    case LogLevel::error:
      return "ERROR";
  }
  return "?????";
}

}  // namespace

void log_init(LogLevel level, const std::filesystem::path& log_file) noexcept {
  g_log_level.store(static_cast<int>(level), std::memory_order_relaxed);

  std::error_code ec;
  std::filesystem::create_directories(log_file.parent_path(), ec);

  FILE* f = std::fopen(log_file.c_str(), "ae");  // append, O_CLOEXEC
  if (f) std::setvbuf(f, nullptr, _IOLBF, 0);    // line-buffered

  std::lock_guard lock{g_log_mutex};
  if (g_log_file && g_log_file_owned) std::fclose(g_log_file);
  if (f) {
    g_log_file = f;
    g_log_file_owned = true;
  } else {
    // Fall back to stderr so fatal startup errors remain visible.
    g_log_file = stderr;
    g_log_file_owned = false;
  }
}

void log_rotate(const std::filesystem::path& log_dir,
                int max_age_days) noexcept {
  std::error_code ec;
  if (!std::filesystem::exists(log_dir, ec)) return;

  const auto cutoff = std::filesystem::file_time_type::clock::now() -
                      std::chrono::hours(24 * max_age_days);

  for (const auto& entry : std::filesystem::directory_iterator(log_dir, ec)) {
    if (!entry.is_regular_file(ec)) continue;
    if (entry.path().extension() != ".log") continue;
    auto mtime = entry.last_write_time(ec);
    if (ec) continue;
    if (mtime < cutoff) std::filesystem::remove(entry.path(), ec);
  }
}

LogLevel log_level() noexcept {
  return static_cast<LogLevel>(g_log_level.load(std::memory_order_relaxed));
}

void log_write(LogLevel level, const char* file, int line,
               std::string_view msg) noexcept {
  struct timespec ts{};
  clock_gettime(CLOCK_REALTIME, &ts);

  struct tm tm_buf{};
  gmtime_r(&ts.tv_sec, &tm_buf);
  char time_str[32];
  strftime(time_str, sizeof(time_str), "%Y-%m-%dT%H:%M:%S", &tm_buf);

  std::lock_guard lock{g_log_mutex};
  FILE* out = g_log_file;
  if (!out) return;  // log_init() has not been called yet; discard
  std::fprintf(out, "%s.%03ldZ %s %s:%d %.*s\n", time_str,
               ts.tv_nsec / 1'000'000, level_str(level), file, line,
               static_cast<int>(msg.size()), msg.data());
}

}  // namespace app
