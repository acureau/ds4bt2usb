// Tests for configfs gadget teardown behavior.
//
// These cover the kernel-shaped cleanup cases that are hard to exercise safely
// against real /sys/kernel/config: EPERM from kernel-owned groups, partial
// gadget trees left after failed creation, and the exact removal scope.

#include <unistd.h>

#include <algorithm>
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "gadget/configfs_cleanup.hpp"
#include "linux/file.hpp"

#define TEST(name) static void test_##name()
#define RUN(name)                     \
  do {                                \
    test_##name();                    \
    std::printf("PASS  " #name "\n"); \
  } while (false)

namespace {

struct ScriptedCleanup {
  explicit ScriptedCleanup(std::filesystem::path root_path)
      : root(std::move(root_path)) {}

  std::filesystem::path root;
  std::vector<std::string> calls;
  std::vector<std::string> warnings;
  std::map<std::string, int> errno_failures;
  std::set<std::string> unknown_failures;

  [[nodiscard]] std::string rel(const std::filesystem::path& path) const {
    if (path == root) return ".";
    return path.lexically_relative(root).generic_string();
  }

  [[nodiscard]] std::string key(std::string_view action,
                                const std::filesystem::path& path) const {
    return std::string(action) + " " + rel(path);
  }

  void fail_errno(std::string_view action, const std::filesystem::path& path,
                  int err) {
    errno_failures[key(action, path)] = err;
  }

  void fail_unknown(std::string_view action,
                    const std::filesystem::path& path) {
    unknown_failures.insert(key(action, path));
  }

  void maybe_fail(std::string_view action,
                  const std::filesystem::path& path) const {
    const auto op_key = key(action, path);
    if (unknown_failures.contains(op_key)) throw 7;

    const auto it = errno_failures.find(op_key);
    if (it != errno_failures.end()) {
      throw std::system_error(it->second, std::generic_category(), op_key);
    }
  }

  [[nodiscard]] gadget::ConfigfsCleanupOps ops() {
    gadget::ConfigfsCleanupOps cleanup_ops;
    cleanup_ops.write_text = [this](const std::filesystem::path& path,
                                    std::string_view text) {
      calls.push_back("write " + rel(path) + "=" + std::string(text));
      maybe_fail("write", path);
    };
    cleanup_ops.unlink = [this](const std::filesystem::path& path) {
      calls.push_back("unlink " + rel(path));
      maybe_fail("unlink", path);
    };
    cleanup_ops.rmdir = [this](const std::filesystem::path& path) {
      calls.push_back("rmdir " + rel(path));
      maybe_fail("rmdir", path);
    };
    cleanup_ops.warn = [this](std::string_view action,
                              const std::filesystem::path& path,
                              std::string_view message) {
      warnings.push_back(std::string(action) + " " + rel(path) + ": " +
                         std::string(message));
    };
    return cleanup_ops;
  }
};

[[nodiscard]] std::filesystem::path make_temp_dir(std::string_view name) {
  auto dir = std::filesystem::temp_directory_path() /
             (std::string("ds4bt2usb-") + std::string(name) + "-" +
              std::to_string(::getpid()));
  std::error_code ec;
  std::filesystem::remove_all(dir, ec);
  std::filesystem::create_directories(dir, ec);
  assert(!ec);
  return dir;
}

TEST(bound_cleanup_unbinds_then_removes_only_created_items) {
  ScriptedCleanup scripted{"/fake/config/usb_gadget/ds4bt2usbds4-0"};

  gadget::destroy_configfs_gadget_tree(scripted.root, true, scripted.ops());

  const std::vector<std::string> expected = {
      "write UDC=",
      "unlink configs/c.1/hid.usb0",
      "rmdir functions/hid.usb0",
      "rmdir configs/c.1/strings/0x409",
      "rmdir configs/c.1",
      "rmdir strings/0x409",
      "rmdir .",
  };
  assert(scripted.calls == expected);
  assert(scripted.warnings.empty());

  const auto mentions_kernel_parent = [](const std::string& call) {
    return call == "rmdir configs/c.1/strings" || call == "rmdir configs" ||
           call == "rmdir functions" || call == "rmdir strings";
  };
  assert(std::none_of(scripted.calls.begin(), scripted.calls.end(),
                      mentions_kernel_parent));
}

TEST(unbound_cleanup_skips_udc_write) {
  ScriptedCleanup scripted{"/fake/config/usb_gadget/ds4bt2usbds4-0"};

  gadget::destroy_configfs_gadget_tree(scripted.root, false, scripted.ops());

  assert(!scripted.calls.empty());
  assert(scripted.calls.front() == "unlink configs/c.1/hid.usb0");
  assert(std::none_of(
      scripted.calls.begin(), scripted.calls.end(),
      [](const std::string& call) { return call.starts_with("write "); }));
}

TEST(cleanup_continues_after_eperm_and_ebusy) {
  ScriptedCleanup scripted{"/fake/config/usb_gadget/ds4bt2usbds4-0"};
  scripted.fail_errno("rmdir", scripted.root / "functions" / "hid.usb0", EPERM);
  scripted.fail_errno("rmdir", scripted.root / "configs" / "c.1", EBUSY);

  gadget::destroy_configfs_gadget_tree(scripted.root, true, scripted.ops());

  assert(scripted.warnings.size() == 2u);
  assert(scripted.warnings[0].find("functions/hid.usb0") != std::string::npos);
  assert(scripted.warnings[1].find("configs/c.1") != std::string::npos);

  assert(std::find(scripted.calls.begin(), scripted.calls.end(),
                   "rmdir strings/0x409") != scripted.calls.end());
  assert(scripted.calls.back() == "rmdir .");
}

TEST(cleanup_catches_unknown_exceptions) {
  ScriptedCleanup scripted{"/fake/config/usb_gadget/ds4bt2usbds4-0"};
  scripted.fail_unknown("unlink",
                        scripted.root / "configs" / "c.1" / "hid.usb0");

  gadget::destroy_configfs_gadget_tree(scripted.root, false, scripted.ops());

  assert(scripted.warnings.size() == 1u);
  assert(scripted.warnings[0].find("unknown error") != std::string::npos);
  assert(scripted.calls.back() == "rmdir .");
}

TEST(empty_root_is_noop) {
  ScriptedCleanup scripted{"/fake/config/usb_gadget/ds4bt2usbds4-0"};

  gadget::destroy_configfs_gadget_tree({}, true, scripted.ops());

  assert(scripted.calls.empty());
  assert(scripted.warnings.empty());
}

TEST(real_ops_remove_created_children_from_fake_tree_without_throwing) {
  const auto temp = make_temp_dir("configfs-cleanup-real-ops");
  const auto root = temp / "ds4bt2usbds4-0";

  std::filesystem::create_directories(root / "functions" / "hid.usb0");
  std::filesystem::create_directories(root / "configs" / "c.1" / "strings" /
                                      "0x409");
  std::filesystem::create_directories(root / "strings" / "0x409");
  {
    std::ofstream(root / "UDC") << "dummy_udc.0";
  }

  std::error_code ec;
  std::filesystem::create_directory_symlink(
      root / "functions" / "hid.usb0", root / "configs" / "c.1" / "hid.usb0",
      ec);
  assert(!ec);

  gadget::destroy_configfs_gadget_tree(root, true);

  assert(!linux::path_exists(root / "configs" / "c.1" / "hid.usb0"));
  assert(!linux::path_exists(root / "functions" / "hid.usb0"));
  assert(!linux::path_exists(root / "configs" / "c.1" / "strings" / "0x409"));
  assert(!linux::path_exists(root / "strings" / "0x409"));

  // On a normal filesystem these kernel-owned parent groups still make the
  // root non-empty. Real configfs handles those groups specially.
  assert(linux::path_exists(root / "configs" / "c.1" / "strings"));
  assert(linux::path_exists(root / "configs"));
  assert(linux::path_exists(root / "functions"));
  assert(linux::path_exists(root / "strings"));
  assert(linux::path_exists(root));

  std::filesystem::remove_all(temp, ec);
}

}  // namespace

int main() {
  RUN(bound_cleanup_unbinds_then_removes_only_created_items);
  RUN(unbound_cleanup_skips_udc_write);
  RUN(cleanup_continues_after_eperm_and_ebusy);
  RUN(cleanup_catches_unknown_exceptions);
  RUN(empty_root_is_noop);
  RUN(real_ops_remove_created_children_from_fake_tree_without_throwing);

  std::printf("\nAll configfs cleanup tests passed.\n");
  return 0;
}
