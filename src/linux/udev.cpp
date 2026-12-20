// libudev-based enumeration of hidraw devices and sibling input nodes.
#include "linux/udev.hpp"

#include <libudev.h>

#include <cstdio>
#include <format>
#include <stdexcept>
#include <utility>

#include "app/logging.hpp"

namespace linux::udev {

namespace {

// RAII wrappers for libudev objects.
struct UdevCtx {
  ::udev* ctx = nullptr;
  UdevCtx() : ctx(::udev_new()) {
    if (!ctx) throw std::runtime_error("udev_new() failed");
  }
  ~UdevCtx() {
    if (ctx) ::udev_unref(ctx);
  }
};

struct UdevEnum {
  ::udev_enumerate* e = nullptr;
  explicit UdevEnum(::udev* ctx) : e(::udev_enumerate_new(ctx)) {
    if (!e) throw std::runtime_error("udev_enumerate_new() failed");
  }
  ~UdevEnum() {
    if (e) ::udev_enumerate_unref(e);
  }
};

std::string hid_device_text(const HidDevice& hid) {
  return std::format(
      "{} bus={} vid={:04x} pid={:04x} name='{}' syspath='{}'",
      hid.hidraw_path.empty() ? "(no-devnode)" : hid.hidraw_path.string(),
      hid.bus, hid.vendor, hid.product,
      hid.name.empty() ? "(unknown)" : hid.name,
      hid.syspath.empty() ? "(unknown)" : hid.syspath);
}

}  // namespace

std::vector<HidDevice> enumerate_hidraw() {
  UdevCtx u;
  UdevEnum en(u.ctx);

  ::udev_enumerate_add_match_subsystem(en.e, "hidraw");
  ::udev_enumerate_scan_devices(en.e);

  std::vector<HidDevice> result;

  ::udev_list_entry* entry = nullptr;
  udev_list_entry_foreach(entry, ::udev_enumerate_get_list_entry(en.e)) {
    const char* syspath = ::udev_list_entry_get_name(entry);
    if (!syspath) continue;

    ::udev_device* dev = ::udev_device_new_from_syspath(u.ctx, syspath);
    if (!dev) continue;

    HidDevice hid;
    hid.syspath = syspath;

    const char* node = ::udev_device_get_devnode(dev);
    if (node) hid.hidraw_path = node;

    // Walk up to the HID parent for vid/pid/name.
    ::udev_device* hid_parent =
        ::udev_device_get_parent_with_subsystem_devtype(dev, "hid", nullptr);
    if (hid_parent) {
      const char* id = ::udev_device_get_property_value(hid_parent, "HID_ID");
      // HID_ID format: "BUSTYPE:VENDOR:PRODUCT" in hex.
      if (id) {
        unsigned bus = 0, vid = 0, pid = 0;
        if (std::sscanf(id, "%X:%X:%X", &bus, &vid, &pid) == 3) {
          hid.bus = bus;
          hid.vendor = vid;
          hid.product = pid;
        }
      }
      const char* name =
          ::udev_device_get_property_value(hid_parent, "HID_NAME");
      if (name) hid.name = name;
    }

    ::udev_device_unref(dev);
    LOG_DEBUG("udev enumerate hidraw: " + hid_device_text(hid));
    result.push_back(std::move(hid));
  }

  LOG_DEBUG(std::format("udev enumerate hidraw complete: {} device(s)",
                        result.size()));
  return result;
}

std::vector<HidDevice> find_ds4_bluetooth() {
  constexpr unsigned kSonyVid = 0x054c;
  constexpr unsigned kDs4V1Pid = 0x05c4;
  constexpr unsigned kDs4V2Pid = 0x09cc;
  constexpr unsigned kBusBT = 5;

  std::vector<HidDevice> all = enumerate_hidraw();
  std::vector<HidDevice> matches;
  for (auto& d : all) {
    if (d.vendor == kSonyVid &&
        (d.product == kDs4V1Pid || d.product == kDs4V2Pid) && d.bus == kBusBT) {
      matches.push_back(std::move(d));
    }
  }
  LOG_DEBUG(std::format("udev DS4 Bluetooth matches: {} of {} hidraw device(s)",
                        matches.size(), all.size()));
  return matches;
}

std::vector<std::filesystem::path> find_sibling_event_nodes(
    const std::string& hidraw_syspath) {
  // hidraw sysfs path is e.g. /sys/class/hidraw/hidraw0
  // Its real path points to /sys/devices/.../hidraw/hidraw0
  // Sibling event nodes are under the same HID device parent.
  UdevCtx u;

  ::udev_device* hidraw_dev =
      ::udev_device_new_from_syspath(u.ctx, hidraw_syspath.c_str());
  if (!hidraw_dev) return {};

  ::udev_device* hid_parent = ::udev_device_get_parent_with_subsystem_devtype(
      hidraw_dev, "hid", nullptr);
  if (!hid_parent) {
    ::udev_device_unref(hidraw_dev);
    return {};
  }

  UdevEnum en(u.ctx);
  ::udev_enumerate_add_match_subsystem(en.e, "input");
  ::udev_enumerate_add_match_parent(en.e, hid_parent);
  ::udev_enumerate_scan_devices(en.e);

  std::vector<std::filesystem::path> result;
  ::udev_list_entry* entry = nullptr;
  udev_list_entry_foreach(entry, ::udev_enumerate_get_list_entry(en.e)) {
    const char* syspath = ::udev_list_entry_get_name(entry);
    if (!syspath) continue;
    ::udev_device* ev_dev = ::udev_device_new_from_syspath(u.ctx, syspath);
    if (!ev_dev) continue;
    const char* node = ::udev_device_get_devnode(ev_dev);
    if (node) {
      std::filesystem::path path{node};
      const std::string name = path.filename().string();
      if (name.starts_with("event") || name.starts_with("js")) {
        result.push_back(std::move(path));
      }
    }
    ::udev_device_unref(ev_dev);
  }

  ::udev_device_unref(hidraw_dev);
  LOG_DEBUG(std::format("udev sibling input nodes for {}: {}", hidraw_syspath,
                        result.size()));
  return result;
}

}  // namespace linux::udev
