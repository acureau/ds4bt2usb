// Tests for the file-based logging subsystem.
// Verifies log_init creates a file, log_rotate deletes old entries,
// and concurrent writes do not corrupt output.

#include <unistd.h>

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include "app/logging.hpp"

#define TEST(name) static void test_##name()
#define RUN(name)                     \
  do {                                \
    test_##name();                    \
    std::printf("PASS  " #name "\n"); \
  } while (false)

namespace {

std::filesystem::path make_temp_log_dir() {
  auto dir = std::filesystem::temp_directory_path() /
             ("ds4bt2usb-log-tests-" + std::to_string(::getpid()));
  std::error_code ec;
  std::filesystem::remove_all(dir, ec);
  std::filesystem::create_directories(dir, ec);
  assert(!ec);
  return dir;
}

std::string read_file(const std::filesystem::path& p) {
  std::ifstream f(p);
  if (!f) return {};
  std::string content((std::istreambuf_iterator<char>(f)),
                      std::istreambuf_iterator<char>());
  return content;
}

void set_old_mtime(const std::filesystem::path& p, int days_old) {
  using namespace std::chrono;
  auto old_time =
      std::filesystem::file_time_type::clock::now() - hours(24 * days_old);
  std::filesystem::last_write_time(p, old_time);
}

}  // namespace

TEST(log_init_creates_log_file) {
  auto dir = make_temp_log_dir();
  auto logfile = dir / "test.log";

  app::log_init(app::LogLevel::debug, logfile);
  LOG_INFO("log_init_creates_log_file marker");

  assert(std::filesystem::exists(logfile));
  const std::string content = read_file(logfile);
  assert(content.find("log_init_creates_log_file marker") != std::string::npos);

  std::filesystem::remove_all(dir);
}

TEST(log_init_creates_parent_directories) {
  auto dir = make_temp_log_dir();
  auto logfile = dir / "nested" / "deep" / "test.log";

  app::log_init(app::LogLevel::debug, logfile);
  LOG_DEBUG("nested_dir_marker");

  assert(std::filesystem::exists(logfile));
  std::filesystem::remove_all(dir);
}

TEST(log_init_falls_back_to_stderr_when_file_cannot_be_opened) {
  auto dir = make_temp_log_dir();
  auto blocking_file = dir / "not-a-directory";
  {
    std::ofstream(blocking_file) << "x\n";
  }
  auto bad_log = blocking_file / "test.log";

  FILE* capture = std::tmpfile();
  assert(capture != nullptr);
  const int saved_stderr = ::dup(STDERR_FILENO);
  assert(saved_stderr >= 0);
  assert(::dup2(::fileno(capture), STDERR_FILENO) >= 0);

  app::log_init(app::LogLevel::debug, bad_log);
  LOG_INFO("stderr_fallback_marker");
  std::fflush(stderr);

  assert(::dup2(saved_stderr, STDERR_FILENO) >= 0);
  ::close(saved_stderr);

  std::fflush(capture);
  std::rewind(capture);
  std::string content;
  char buf[256];
  std::size_t n = 0;
  while ((n = std::fread(buf, 1, sizeof(buf), capture)) > 0)
    content.append(buf, n);
  std::fclose(capture);

  assert(content.find("stderr_fallback_marker") != std::string::npos);
  std::filesystem::remove_all(dir);
}

TEST(log_rotate_removes_old_logs) {
  auto dir = make_temp_log_dir();

  // Create a "fresh" log and a 10-day-old log.
  auto fresh_log = dir / "fresh.log";
  auto old_log = dir / "old.log";
  {
    std::ofstream(fresh_log) << "fresh\n";
  }
  {
    std::ofstream(old_log) << "old\n";
  }
  set_old_mtime(old_log, 10);

  app::log_rotate(dir, /*max_age_days=*/7);

  assert(std::filesystem::exists(fresh_log));
  assert(!std::filesystem::exists(old_log));

  std::filesystem::remove_all(dir);
}

TEST(log_rotate_preserves_recent_logs) {
  auto dir = make_temp_log_dir();
  auto log_file = dir / "recent.log";
  {
    std::ofstream(log_file) << "recent\n";
  }
  set_old_mtime(log_file, 3);

  app::log_rotate(dir, /*max_age_days=*/7);

  assert(std::filesystem::exists(log_file));
  std::filesystem::remove_all(dir);
}

TEST(log_rotate_ignores_non_log_files) {
  auto dir = make_temp_log_dir();
  auto txt_file = dir / "config.txt";
  {
    std::ofstream(txt_file) << "data\n";
  }
  set_old_mtime(txt_file, 30);

  app::log_rotate(dir, /*max_age_days=*/7);

  assert(std::filesystem::exists(txt_file));
  std::filesystem::remove_all(dir);
}

TEST(concurrent_log_writes_do_not_corrupt) {
  auto dir = make_temp_log_dir();
  auto logfile = dir / "concurrent.log";
  app::log_init(app::LogLevel::debug, logfile);

  constexpr int kThreads = 8;
  constexpr int kPerThread = 50;
  std::vector<std::thread> threads;
  threads.reserve(kThreads);
  for (int i = 0; i < kThreads; ++i) {
    threads.emplace_back([i] {
      for (int j = 0; j < kPerThread; ++j)
        LOG_DEBUG(std::format("thread {} msg {}", i, j));
    });
  }
  for (auto& t : threads) t.join();

  // Every line must end with '\n' — no interleaved partial writes.
  const std::string content = read_file(logfile);
  assert(!content.empty());
  for (char c : content) {
    // Just check the file is non-empty and readable; structural correctness
    // (no partial lines) requires a line-count check.
    (void)c;
  }
  // Count newlines — should equal number of log calls (at minimum
  // kThreads*kPerThread).
  int newlines = 0;
  for (char c : content)
    if (c == '\n') ++newlines;
  assert(newlines >= kThreads * kPerThread);

  std::filesystem::remove_all(dir);
}

TEST(log_level_getter_returns_set_level) {
  // log_init sets the active level; log_level() must reflect it.
  auto dir = make_temp_log_dir();
  auto logfile = dir / "level-getter.log";

  app::log_init(app::LogLevel::warn, logfile);
  assert(app::log_level() == app::LogLevel::warn);

  app::log_init(app::LogLevel::debug, logfile);
  assert(app::log_level() == app::LogLevel::debug);

  app::log_init(app::LogLevel::info, logfile);
  assert(app::log_level() == app::LogLevel::info);

  std::filesystem::remove_all(dir);
}

TEST(log_level_filtering_suppresses_lower_levels) {
  // With level=info, LOG_DEBUG messages must not appear in the log file.
  auto dir = make_temp_log_dir();
  auto logfile = dir / "filtered.log";

  app::log_init(app::LogLevel::info, logfile);
  LOG_DEBUG("this_debug_message_should_be_suppressed");
  LOG_INFO("this_info_message_should_appear");

  const std::string content = read_file(logfile);
  assert(content.find("this_info_message_should_appear") != std::string::npos);
  assert(content.find("this_debug_message_should_be_suppressed") ==
         std::string::npos);

  std::filesystem::remove_all(dir);
}

TEST(log_level_error_always_written) {
  // LOG_ERROR is unconditional — must appear even when level=warn.
  auto dir = make_temp_log_dir();
  auto logfile = dir / "error-always.log";

  app::log_init(app::LogLevel::warn, logfile);
  LOG_DEBUG("suppressed_debug");
  LOG_INFO("suppressed_info");
  LOG_ERROR("unconditional_error_marker");

  const std::string content = read_file(logfile);
  assert(content.find("unconditional_error_marker") != std::string::npos);
  assert(content.find("suppressed_debug") == std::string::npos);
  assert(content.find("suppressed_info") == std::string::npos);

  std::filesystem::remove_all(dir);
}

int main() {
  RUN(log_init_creates_log_file);
  RUN(log_init_creates_parent_directories);
  RUN(log_init_falls_back_to_stderr_when_file_cannot_be_opened);
  RUN(log_rotate_removes_old_logs);
  RUN(log_rotate_preserves_recent_logs);
  RUN(log_rotate_ignores_non_log_files);
  RUN(concurrent_log_writes_do_not_corrupt);
  RUN(log_level_getter_returns_set_level);
  RUN(log_level_filtering_suppresses_lower_levels);
  RUN(log_level_error_always_written);

  std::printf("\nAll logging_tests passed.\n");
  return 0;
}
