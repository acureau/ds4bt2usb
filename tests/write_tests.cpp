// Focused tests for checked write helpers used by configfs/hidraw/hidg paths.

#include <array>
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <vector>

#include "linux/file.hpp"

#define TEST(name) static void test_##name()
#define RUN(name)                     \
  do {                                \
    test_##name();                    \
    std::printf("PASS  " #name "\n"); \
  } while (false)

namespace {

struct WriteStep {
  ssize_t result = 0;
  int err = 0;
};

std::vector<WriteStep> g_steps;
size_t g_step_index = 0;
std::vector<size_t> g_counts;
std::vector<std::vector<std::byte>> g_chunks;

void reset_script(std::initializer_list<WriteStep> steps) {
  g_steps.assign(steps.begin(), steps.end());
  g_step_index = 0;
  g_counts.clear();
  g_chunks.clear();
  errno = 0;
}

ssize_t scripted_write(int, const void* buf, size_t count) {
  g_counts.push_back(count);
  const auto* bytes = static_cast<const std::byte*>(buf);
  g_chunks.emplace_back(bytes, bytes + count);

  assert(g_step_index < g_steps.size());
  const WriteStep step = g_steps[g_step_index++];
  errno = step.err;
  return step.result;
}

TEST(write_all_retries_partial_progress) {
  const std::array<std::byte, 4> data{std::byte{0x10}, std::byte{0x20},
                                      std::byte{0x30}, std::byte{0x40}};

  reset_script({
      WriteStep{1, 0},
      WriteStep{2, 0},
      WriteStep{1, 0},
  });

  linux::write_all(123, data, "scripted", &scripted_write);

  assert((g_counts == std::vector<size_t>{4, 3, 1}));
  assert(g_chunks.size() == 3u);
  assert(g_chunks[0][0] == std::byte{0x10});
  assert(g_chunks[1][0] == std::byte{0x20});
  assert(g_chunks[1][1] == std::byte{0x30});
  assert(g_chunks[2][0] == std::byte{0x40});
}

TEST(write_all_retries_eintr) {
  const std::array<std::byte, 2> data{std::byte{0xaa}, std::byte{0xbb}};

  reset_script({
      WriteStep{-1, EINTR},
      WriteStep{2, 0},
  });

  linux::write_all(123, data, "scripted", &scripted_write);

  assert((g_counts == std::vector<size_t>{2, 2}));
  assert(g_chunks.size() == 2u);
  assert(g_chunks[1][0] == std::byte{0xaa});
  assert(g_chunks[1][1] == std::byte{0xbb});
}

TEST(write_report_once_rejects_partial) {
  const std::array<std::byte, 5> data{std::byte{0x01}, std::byte{0x02},
                                      std::byte{0x03}, std::byte{0x04},
                                      std::byte{0x05}};

  reset_script({WriteStep{4, 0}});

  bool threw = false;
  try {
    (void)linux::write_report_once(123, data, "hidg0", false, &scripted_write);
  } catch (const std::runtime_error& e) {
    threw = std::string(e.what()).find("partial write") != std::string::npos;
  }

  assert(threw);
  assert((g_counts == std::vector<size_t>{5}));
}

TEST(write_report_once_allows_would_block) {
  const std::array<std::byte, 3> data{std::byte{0x11}, std::byte{0x22},
                                      std::byte{0x33}};

  reset_script({WriteStep{-1, EAGAIN}});

  const auto result =
      linux::write_report_once(123, data, "hidg0", true, &scripted_write);
  assert(result == linux::ReportWriteResult::would_block);
  assert((g_counts == std::vector<size_t>{3}));
}

TEST(write_report_once_allows_endpoint_unavailable) {
  const std::array<std::byte, 3> data{std::byte{0x11}, std::byte{0x22},
                                      std::byte{0x33}};

  reset_script({WriteStep{-1, ESHUTDOWN}});

  const auto result =
      linux::write_report_once(123, data, "hidg0", true, &scripted_write);
  assert(result == linux::ReportWriteResult::unavailable);
  assert((g_counts == std::vector<size_t>{3}));
}

TEST(write_report_once_throws_on_would_block_when_disallowed) {
  const std::array<std::byte, 3> data{std::byte{0x11}, std::byte{0x22},
                                      std::byte{0x33}};

  reset_script({WriteStep{-1, EAGAIN}});

  bool threw = false;
  try {
    (void)linux::write_report_once(123, data, "hidraw0", false,
                                   &scripted_write);
  } catch (const std::system_error& e) {
    threw = e.code().value() == EAGAIN;
  }

  assert(threw);
  assert((g_counts == std::vector<size_t>{3}));
}

TEST(write_all_throws_on_hard_errno) {
  // A non-EINTR errno from write() must propagate as std::system_error.
  const std::array<std::byte, 2> data{std::byte{0x01}, std::byte{0x02}};

  reset_script({WriteStep{-1, EIO}});

  bool threw = false;
  try {
    linux::write_all(123, data, "test", &scripted_write);
  } catch (const std::system_error& e) {
    threw = e.code().value() == EIO;
  }

  assert(threw);
  assert(g_counts.size() == 1u);
}

TEST(write_all_throws_on_zero_bytes_written) {
  // write() returning 0 (no progress) must throw std::runtime_error.
  const std::array<std::byte, 2> data{std::byte{0x01}, std::byte{0x02}};

  reset_script({WriteStep{0, 0}});

  bool threw = false;
  try {
    linux::write_all(123, data, "test", &scripted_write);
  } catch (const std::runtime_error&) {
    threw = true;
  }

  assert(threw);
}

TEST(write_report_once_allows_ewouldblock) {
  // EWOULDBLOCK is a synonym for EAGAIN and must also return would_block.
  const std::array<std::byte, 2> data{std::byte{0xAA}, std::byte{0xBB}};

  reset_script({WriteStep{-1, EWOULDBLOCK}});

  const auto result =
      linux::write_report_once(123, data, "hidg0", true, &scripted_write);
  assert(result == linux::ReportWriteResult::would_block);
}

TEST(write_report_once_allows_enodev) {
  // ENODEV (gadget pulled) must return unavailable when allow_would_block is
  // set.
  const std::array<std::byte, 2> data{std::byte{0x01}, std::byte{0x02}};

  reset_script({WriteStep{-1, ENODEV}});

  const auto result =
      linux::write_report_once(123, data, "hidg0", true, &scripted_write);
  assert(result == linux::ReportWriteResult::unavailable);
}

TEST(write_report_once_allows_epipe) {
  // EPIPE (broken pipe / endpoint gone) must return unavailable.
  const std::array<std::byte, 2> data{std::byte{0x01}, std::byte{0x02}};

  reset_script({WriteStep{-1, EPIPE}});

  const auto result =
      linux::write_report_once(123, data, "hidg0", true, &scripted_write);
  assert(result == linux::ReportWriteResult::unavailable);
}

TEST(write_report_once_eintr_then_success) {
  // EINTR must be retried transparently; only the successful write is counted.
  const std::array<std::byte, 3> data{std::byte{0x01}, std::byte{0x02},
                                      std::byte{0x03}};

  reset_script({
      WriteStep{-1, EINTR},
      WriteStep{-1, EINTR},
      WriteStep{3, 0},
  });

  const auto result =
      linux::write_report_once(123, data, "hidg0", false, &scripted_write);
  assert(result == linux::ReportWriteResult::complete);
  assert(g_counts.size() == 3u);
  // All three calls must have attempted the full 3-byte report.
  assert(g_counts[0] == 3u);
  assert(g_counts[1] == 3u);
  assert(g_counts[2] == 3u);
}

TEST(write_report_once_empty_report_is_noop) {
  // An empty span must return complete without ever calling write().
  reset_script({});  // no steps scripted; any call would assert-fail

  const auto result = linux::write_report_once(
      123, std::span<const std::byte>{}, "hidg0", false, &scripted_write);
  assert(result == linux::ReportWriteResult::complete);
  assert(g_counts.empty());
}

}  // namespace

int main() {
  RUN(write_all_retries_partial_progress);
  RUN(write_all_retries_eintr);
  RUN(write_all_throws_on_hard_errno);
  RUN(write_all_throws_on_zero_bytes_written);
  RUN(write_report_once_rejects_partial);
  RUN(write_report_once_allows_would_block);
  RUN(write_report_once_allows_ewouldblock);
  RUN(write_report_once_allows_endpoint_unavailable);
  RUN(write_report_once_allows_enodev);
  RUN(write_report_once_allows_epipe);
  RUN(write_report_once_eintr_then_success);
  RUN(write_report_once_empty_report_is_noop);
  RUN(write_report_once_throws_on_would_block_when_disallowed);

  std::printf("\nAll write helper tests passed.\n");
  return 0;
}
