// Testable configfs gadget tree removal. Operations are injected so tests can
// verify removal order without touching real sysfs.
#include "gadget/configfs_cleanup.hpp"

#include <exception>
#include <format>
#include <string>

#include "app/logging.hpp"
#include "linux/file.hpp"

namespace gadget {

namespace {

void default_warn(std::string_view action, const std::filesystem::path& path,
                  std::string_view message) {
  LOG_WARN(
      std::format("Gadget cleanup: {} {}: {}", action, path.string(), message));
}

template <typename Func>
void cleanup_step(const ConfigfsCleanupOps& ops, std::string_view action,
                  const std::filesystem::path& path, Func&& fn) noexcept {
  try {
    fn();
    LOG_DEBUG(std::format("Gadget cleanup: {} {} OK", action, path.string()));
  } catch (const std::exception& e) {
    try {
      if (ops.warn) ops.warn(action, path, e.what());
    } catch (...) {
    }
  } catch (...) {
    try {
      if (ops.warn) ops.warn(action, path, "unknown error");
    } catch (...) {
    }
  }
}

}  // namespace

ConfigfsCleanupOps real_configfs_cleanup_ops() {
  ConfigfsCleanupOps ops;
  ops.write_text = [](const std::filesystem::path& path,
                      std::string_view text) {
    linux::write_text_file(path, text);
  };
  ops.unlink = [](const std::filesystem::path& path) {
    linux::unlink_if_exists(path);
  };
  ops.rmdir = [](const std::filesystem::path& path) {
    linux::rmdir_if_exists(path);
  };
  ops.warn = &default_warn;
  return ops;
}

void destroy_configfs_gadget_tree(const std::filesystem::path& root, bool bound,
                                  const ConfigfsCleanupOps& ops) noexcept {
  if (root.empty()) return;

  LOG_DEBUG(std::format("Gadget cleanup: begin root={} bound={}", root.string(),
                        bound ? "yes" : "no"));

  if (bound) {
    const auto udc_path = root / "UDC";
    cleanup_step(ops, "unbind", udc_path, [&] {
      if (ops.write_text) ops.write_text(udc_path, "");
    });
  }

  // Remove only configfs items this process created. Parent groups such as
  // "strings", "configs", and "functions" are owned by the gadget subsystem.
  cleanup_step(ops, "unlink", root / "configs" / "c.1" / "hid.usb0", [&] {
    if (ops.unlink) ops.unlink(root / "configs" / "c.1" / "hid.usb0");
  });
  cleanup_step(ops, "rmdir", root / "functions" / "hid.usb0", [&] {
    if (ops.rmdir) ops.rmdir(root / "functions" / "hid.usb0");
  });
  cleanup_step(ops, "rmdir", root / "configs" / "c.1" / "strings" / "0x409",
               [&] {
                 if (ops.rmdir)
                   ops.rmdir(root / "configs" / "c.1" / "strings" / "0x409");
               });
  cleanup_step(ops, "rmdir", root / "configs" / "c.1", [&] {
    if (ops.rmdir) ops.rmdir(root / "configs" / "c.1");
  });
  cleanup_step(ops, "rmdir", root / "strings" / "0x409", [&] {
    if (ops.rmdir) ops.rmdir(root / "strings" / "0x409");
  });
  cleanup_step(ops, "rmdir", root, [&] {
    if (ops.rmdir) ops.rmdir(root);
  });

  LOG_DEBUG("Gadget cleanup: finished root=" + root.string());
}

void destroy_configfs_gadget_tree(const std::filesystem::path& root,
                                  bool bound) noexcept {
  destroy_configfs_gadget_tree(root, bound, real_configfs_cleanup_ops());
}

}  // namespace gadget
