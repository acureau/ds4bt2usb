// Run-state file I/O. DS4BT2USB_RUN_STATE_DIR overrides the directory so tests
// can redirect writes without root.
#include "app/run_state.hpp"

#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>

namespace app {

namespace {

std::filesystem::path run_state_dir() {
  const char* override_dir = std::getenv("DS4BT2USB_RUN_STATE_DIR");
  if (override_dir && override_dir[0] != '\0') return override_dir;
  return std::filesystem::path(kRunStateDir);
}

std::filesystem::path run_state_path(std::string_view filename) {
  return run_state_dir() / filename;
}

void ensure_run_dir() noexcept {
  try {
    std::error_code ec;
    std::filesystem::create_directories(run_state_dir(), ec);
  } catch (...) {
  }
}

std::string read_file_noexcept(const std::filesystem::path& path) noexcept {
  std::ifstream f(path);
  if (!f) return {};
  std::ostringstream ss;
  ss << f.rdbuf();
  std::string s = ss.str();
  // Strip trailing newline added by write().
  if (!s.empty() && s.back() == '\n') s.pop_back();
  return s;
}

}  // namespace

RunStateGuard RunStateGuard::write(std::string_view filename,
                                   std::string_view text) noexcept {
  RunStateGuard g;
  if (text.empty()) return g;

  ensure_run_dir();
  g.path_ = run_state_path(filename);

  std::ofstream f(g.path_);
  if (!f) return g;
  f << text << '\n';
  if (f) g.active_ = true;
  return g;
}

RunStateGuard::~RunStateGuard() noexcept {
  if (!active_) return;
  // Only remove if the current PID still owns this state.
  const auto pid_path = run_state_path("pid");
  const std::string recorded = read_file_noexcept(pid_path);
  const std::string mine = std::to_string(::getpid());
  if (path_ == pid_path || recorded == mine) {
    ::unlink(path_.c_str());
  }
}

RunStateGuard::RunStateGuard(RunStateGuard&& other) noexcept
    : path_(std::move(other.path_)),
      active_(std::exchange(other.active_, false)) {}

RunStateGuard& RunStateGuard::operator=(RunStateGuard&& other) noexcept {
  if (this != &other) {
    if (active_) {
      const auto pid_path = run_state_path("pid");
      const std::string recorded = read_file_noexcept(pid_path);
      const std::string mine = std::to_string(::getpid());
      if (path_ == pid_path || recorded == mine) {
        ::unlink(path_.c_str());
      }
    }
    path_ = std::move(other.path_);
    active_ = std::exchange(other.active_, false);
  }
  return *this;
}

RunStateBundle write_run_state(std::string_view gadget_path_str,
                               std::string_view udc_str,
                               std::string_view hidg_path_str,
                               std::string_view real_hidraw_str) noexcept {
  RunStateBundle b;
  b.pid = RunStateGuard::write("pid", std::to_string(::getpid()));
  b.gadget_path = RunStateGuard::write("gadget-path", gadget_path_str);
  b.udc = RunStateGuard::write("udc", udc_str);
  b.hidg_path = RunStateGuard::write("hidg-path", hidg_path_str);
  b.real_hidraw = RunStateGuard::write("real-hidraw", real_hidraw_str);
  return b;
}

StaleRunState read_stale_run_state() noexcept {
  StaleRunState s;
  s.pid = read_file_noexcept(run_state_path("pid"));
  s.gadget_path = read_file_noexcept(run_state_path("gadget-path"));
  s.udc = read_file_noexcept(run_state_path("udc"));
  s.hidg_path = read_file_noexcept(run_state_path("hidg-path"));
  s.real_hidraw = read_file_noexcept(run_state_path("real-hidraw"));
  return s;
}

void clear_run_state() noexcept {
  std::filesystem::path dir;
  try {
    dir = run_state_dir();
  } catch (...) {
    return;
  }

  for (const char* name :
       {"pid", "gadget-path", "udc", "hidg-path", "real-hidraw"}) {
    ::unlink((dir / name).c_str());
  }
  ::rmdir(dir.c_str());  // best-effort; ignores ENOTEMPTY
}

}  // namespace app
