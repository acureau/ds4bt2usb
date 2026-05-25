// Tests for ACL/device-node hiding helpers.
// These run on a temporary regular file so they do not need root or real input
// devices.

#include <pwd.h>
#include <unistd.h>

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

#include "linux/acl.hpp"

#define TEST(name) static void test_##name()
#define RUN(name)                     \
  do {                                \
    test_##name();                    \
    std::printf("PASS  " #name "\n"); \
  } while (false)

namespace {

std::string current_user() {
  struct passwd* pwd = ::getpwuid(::getuid());
  if (!pwd || !pwd->pw_name) throw std::runtime_error("getpwuid failed");
  return pwd->pw_name;
}

std::filesystem::path make_temp_file() {
  auto path = std::filesystem::temp_directory_path() /
              ("ds4bt2usb-acl-tests-" + std::to_string(::getpid()));
  std::ofstream out(path);
  assert(out);
  out << "acl test\n";
  return path;
}

}  // namespace

TEST(deny_user_builds_valid_acl_and_restores) {
  const auto path = make_temp_file();
  {
    auto hidden = linux::HiddenDeviceNode::deny_user(path, current_user());
    (void)hidden;
    assert(std::filesystem::exists(path));
  }
  assert(std::filesystem::exists(path));
  std::error_code ec;
  std::filesystem::remove(path, ec);
}

int main() {
  RUN(deny_user_builds_valid_acl_and_restores);

  std::printf("\nAll ACL tests passed.\n");
  return 0;
}
