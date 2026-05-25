// Opens a hidraw node and queries all device metadata via ioctls.
#include "linux/hidraw.hpp"

#include <fcntl.h>
#include <linux/hidraw.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <format>
#include <stdexcept>
#include <system_error>

#include "app/logging.hpp"
#include "linux/file.hpp"

namespace linux {

HidrawDevice HidrawDevice::open(const std::filesystem::path& path) {
  int fd = ::open(path.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) {
    throw std::system_error(errno, std::generic_category(),
                            "open(" + path.string() + ")");
  }

  HidrawDevice dev;
  dev.fd_ = UniqueFd{fd};
  dev.path_ = path;

  // Query bus/vendor/product.
  hidraw_devinfo raw_info{};
  if (::ioctl(fd, HIDIOCGRAWINFO, &raw_info) < 0) {
    throw std::system_error(errno, std::generic_category(),
                            "HIDIOCGRAWINFO on " + path.string());
  }
  dev.info_.bus_type = static_cast<unsigned>(raw_info.bustype);
  dev.info_.vendor = static_cast<unsigned>(raw_info.vendor);
  dev.info_.product = static_cast<unsigned>(raw_info.product);

  char name_buf[256]{};
  if (::ioctl(fd, HIDIOCGRAWNAME(sizeof(name_buf)), name_buf) >= 0)
    dev.info_.name = name_buf;

  char phys_buf[256]{};
  if (::ioctl(fd, HIDIOCGRAWPHYS(sizeof(phys_buf)), phys_buf) >= 0)
    dev.info_.physical = phys_buf;

  char uniq_buf[256]{};
  if (::ioctl(fd, HIDIOCGRAWUNIQ(sizeof(uniq_buf)), uniq_buf) >= 0)
    dev.info_.unique = uniq_buf;

  int desc_size = 0;
  if (::ioctl(fd, HIDIOCGRDESCSIZE, &desc_size) < 0) {
    throw std::system_error(errno, std::generic_category(),
                            "HIDIOCGRDESCSIZE on " + path.string());
  }
  hidraw_report_descriptor rdesc{};
  rdesc.size = static_cast<__u32>(desc_size);
  if (::ioctl(fd, HIDIOCGRDESC, &rdesc) < 0) {
    throw std::system_error(errno, std::generic_category(),
                            "HIDIOCGRDESC on " + path.string());
  }
  dev.info_.report_descriptor.resize(static_cast<std::size_t>(desc_size));
  std::memcpy(dev.info_.report_descriptor.data(), rdesc.value,
              static_cast<std::size_t>(desc_size));

  LOG_DEBUG(std::format(
      "Opened hidraw {} fd={} bus={} vid={:04x} pid={:04x} "
      "name='{}' physical='{}' report_descriptor={} bytes",
      path.string(), fd, dev.info_.bus_type, dev.info_.vendor,
      dev.info_.product, dev.info_.name.empty() ? "(unknown)" : dev.info_.name,
      dev.info_.physical.empty() ? "(unknown)" : dev.info_.physical,
      dev.info_.report_descriptor.size()));

  return dev;
}

ssize_t HidrawDevice::read_report(std::span<std::byte> buf) {
  ssize_t n = ::read(fd_.get(), buf.data(), buf.size());
  if (n < 0) {
    if (errno == EAGAIN || errno == EWOULDBLOCK) return 0;
    throw std::system_error(errno, std::generic_category(),
                            "read hidraw " + path_.string());
  }
  return n;
}

void HidrawDevice::write_report(std::span<const std::byte> report) {
  write_report_once(fd_.get(), report, path_.string());
}

std::vector<std::byte> HidrawDevice::get_feature_report(std::byte report_id,
                                                        std::size_t max_size) {
  std::vector<std::byte> buf(max_size + 1);
  buf[0] = report_id;
  int rc = ::ioctl(fd_.get(), HIDIOCGFEATURE(buf.size()), buf.data());
  if (rc < 0) {
    throw std::system_error(errno, std::generic_category(),
                            "HIDIOCGFEATURE on " + path_.string());
  }
  buf.resize(static_cast<std::size_t>(rc));
  return buf;
}

void HidrawDevice::set_feature_report(std::span<const std::byte> report) {
  int rc = ::ioctl(fd_.get(), HIDIOCSFEATURE(report.size()),
                   const_cast<std::byte*>(report.data()));
  if (rc < 0) {
    throw std::system_error(errno, std::generic_category(),
                            "HIDIOCSFEATURE on " + path_.string());
  }
}

}  // namespace linux
