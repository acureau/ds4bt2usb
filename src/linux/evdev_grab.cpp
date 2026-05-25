// RAII EVIOCGRAB: opens the evdev node, grabs it exclusively, releases on
// destruction.
#include "linux/evdev_grab.hpp"

#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>

#include <cerrno>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace linux {

EvdevGrab::EvdevGrab(const std::filesystem::path& path) : path_(path) {
  int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) {
    throw std::system_error(errno, std::generic_category(),
                            "open(" + path.string() + ")");
  }
  fd_.reset(fd);

  if (::ioctl(fd, EVIOCGRAB, 1) < 0) {
    throw std::system_error(errno, std::generic_category(),
                            "EVIOCGRAB(" + path.string() + ")");
  }
  grabbed_ = true;
}

EvdevGrab::~EvdevGrab() {
  if (grabbed_ && fd_) {
    ::ioctl(fd_.get(), EVIOCGRAB, 0);
    grabbed_ = false;
  }
}

EvdevGrab::EvdevGrab(EvdevGrab&& other) noexcept
    : fd_(std::move(other.fd_)),
      path_(std::move(other.path_)),
      grabbed_(std::exchange(other.grabbed_, false)) {}

EvdevGrab& EvdevGrab::operator=(EvdevGrab&& other) noexcept {
  if (this != &other) {
    if (grabbed_ && fd_) ::ioctl(fd_.get(), EVIOCGRAB, 0);
    fd_ = std::move(other.fd_);
    path_ = std::move(other.path_);
    grabbed_ = std::exchange(other.grabbed_, false);
  }
  return *this;
}

}  // namespace linux
