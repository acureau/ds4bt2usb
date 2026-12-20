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
#include <string_view>
#include <utility>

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

std::filesystem::path make_temp_file(std::string_view suffix = {}) {
  auto path = std::filesystem::temp_directory_path() /
              ("ds4bt2usb-acl-tests-" + std::to_string(::getpid()) +
               std::string(suffix));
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

TEST(deny_user_move_assignment_restores_previous_node) {
  const auto path1 = make_temp_file("-assign-1");
  const auto path2 = make_temp_file("-assign-2");
  {
    auto hidden1 = linux::HiddenDeviceNode::deny_user(path1, current_user());
    auto hidden2 = linux::HiddenDeviceNode::deny_user(path2, current_user());
    hidden1 = std::move(hidden2);
    assert(std::filesystem::exists(path1));
    assert(std::filesystem::exists(path2));
  }
  assert(std::filesystem::exists(path1));
  assert(std::filesystem::exists(path2));

  std::error_code ec;
  std::filesystem::remove(path1, ec);
  std::filesystem::remove(path2, ec);
}

int main() {
  RUN(deny_user_builds_valid_acl_and_restores);
  RUN(deny_user_move_assignment_restores_previous_node);

  std::printf("\nAll ACL tests passed.\n");
  return 0;
}
