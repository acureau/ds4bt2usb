// Loads required kernel modules via fork+execvp(modprobe); no shell involved.
#include "linux/modules.hpp"

#include <sys/wait.h>
#include <unistd.h>

#include <filesystem>
#include <string_view>

#include "app/logging.hpp"

namespace linux {

namespace {

bool module_loaded(std::string_view name) noexcept {
  std::error_code ec;
  return std::filesystem::exists(std::filesystem::path("/sys/module") / name,
                                 ec) &&
         !ec;
}

void modprobe(const char* name) noexcept {
  if (module_loaded(name)) {
    LOG_DEBUG(std::string("module already loaded: ") + name);
    return;
  }
  pid_t pid = ::fork();
  if (pid < 0) {
    LOG_WARN(std::string("fork failed for modprobe ") + name);
    return;
  }
  if (pid == 0) {
    const char* argv[] = {"modprobe", name, nullptr};
    ::execvp("modprobe", const_cast<char* const*>(argv));
    ::_exit(127);
  }
  int status = 0;
  ::waitpid(pid, &status, 0);
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
    LOG_WARN(std::string("modprobe ") + name + " returned non-zero");
  else
    LOG_INFO(std::string("modprobe ") + name + " OK");
}

}  // namespace

void load_required_modules() noexcept {
  modprobe("libcomposite");
  modprobe("dummy_hcd");
  modprobe("usb_f_hid");
}

}  // namespace linux
