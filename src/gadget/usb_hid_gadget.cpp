// Full configfs USB HID gadget lifecycle. Creates the gadget tree, optionally
// links a UAC audio stub for MI_03 composite topology, binds to dummy_udc,
// discovers the resulting /dev/hidgX node, and provides report I/O.
#include "gadget/usb_hid_gadget.hpp"

#include <fcntl.h>
#include <linux/usb/g_hid.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstring>
#include <format>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

#include "app/logging.hpp"
#include "gadget/configfs_cleanup.hpp"
#include "linux/configfs.hpp"
#include "linux/file.hpp"
#include "linux/sysfs.hpp"

namespace gadget {

namespace {

std::string bool_text(bool value) noexcept { return value ? "yes" : "no"; }

std::string path_set_text(const std::set<std::filesystem::path>& paths) {
  if (paths.empty()) return "(none)";

  std::string out;
  for (const auto& path : paths) {
    if (!out.empty()) out += ", ";
    out += path.string();
  }
  return out;
}

std::string path_vector_text(const std::vector<std::filesystem::path>& paths) {
  if (paths.empty()) return "(none)";

  std::string out;
  for (const auto& path : paths) {
    if (!out.empty()) out += ", ";
    out += path.string();
  }
  return out;
}

std::string udc_state_text(std::string_view udc_name) {
  if (udc_name.empty()) return "udc=(none)";

  const std::filesystem::path root =
      std::filesystem::path("/sys/class/udc") / udc_name;
  std::string out = "udc=" + std::string(udc_name);

  const std::pair<const char*, const char*> attrs[] = {
      {"state", "state"},
      {"current_speed", "speed"},
      {"maximum_speed", "max-speed"},
      {"function", "function"},
  };

  for (const auto& [file, label] : attrs) {
    if (auto value = linux::sysfs_read(root / file)) {
      out += std::format(" {}={}", label, *value);
    }
  }

  return out;
}

const char* write_result_text(linux::ReportWriteResult result) noexcept {
  switch (result) {
    case linux::ReportWriteResult::complete:
      return "complete";
    case linux::ReportWriteResult::would_block:
      return "would-block";
    case linux::ReportWriteResult::unavailable:
      return "endpoint-unavailable";
  }
  return "unknown";
}

bool should_log_drop(uint64_t count) noexcept {
  return count == 1 || count % 250 == 0;
}

}  // namespace

std::set<std::filesystem::path> UsbHidGadget::enumerate_hidg() {
  std::set<std::filesystem::path> nodes;
  std::error_code ec;
  for (auto& entry : std::filesystem::directory_iterator("/dev", ec)) {
    const auto name = entry.path().filename().string();
    if (name.starts_with("hidg")) {
      nodes.insert(entry.path());
    }
  }
  return nodes;
}

UsbHidGadget UsbHidGadget::create(const GadgetConfig& cfg) {
  LOG_DEBUG(std::format(
      "Creating HID gadget instance={} vid={:04x} pid={:04x} "
      "bcdDevice={:04x} manufacturer='{}' product='{}' serial={} "
      "hid_protocol={} hid_subclass={} report_length={} "
      "report_descriptor={} bytes requested_udc={}",
      cfg.instance_index, cfg.id_vendor, cfg.id_product, cfg.bcd_device,
      cfg.manufacturer, cfg.product,
      cfg.serial.empty() ? "(empty)" : cfg.serial, cfg.hid_protocol,
      cfg.hid_subclass, cfg.report_length, cfg.report_descriptor.size(),
      cfg.udc.empty() ? "(auto)" : cfg.udc));

  linux::configfs::ensure_mounted();
  LOG_DEBUG(
      std::format("configfs ready at {}", linux::configfs::kConfigfsMount));

  const std::filesystem::path gadget_dir =
      std::filesystem::path(linux::configfs::kConfigfsMount) / "usb_gadget";
  if (!linux::path_exists(gadget_dir)) {
    throw std::runtime_error(
        "USB gadget configfs path missing: " + gadget_dir.string() +
        " - load libcomposite or run with --auto");
  }

  const std::filesystem::path root =
      linux::configfs::gadget_root(cfg.instance_index);
  LOG_DEBUG("Gadget configfs root: " + root.string());

  // Remove any stale gadget with this index from a previous run.
  if (linux::path_exists(root)) {
    const auto stale_udc = linux::sysfs_read(root / "UDC").value_or("");
    LOG_WARN(std::format("Removing stale gadget {} before create (bound={})",
                         root.string(), bool_text(!stale_udc.empty())));
    UsbHidGadget stale;
    stale.gadget_root_ = root;
    auto udc_path = root / "UDC";
    if (linux::path_exists(udc_path)) stale.bound_ = true;
    stale.destroy();
  }

  // Snapshot existing /dev/hidg* nodes before binding.
  const auto hidg_before = enumerate_hidg();
  LOG_DEBUG("hidg nodes before bind: " + path_set_text(hidg_before));

  // Create gadget root.
  linux::mkdir_checked(root);
  LOG_DEBUG("Created gadget root: " + root.string());

  try {
    // Device descriptor attributes.
    linux::write_text_file(root / "idVendor",
                           std::format("0x{:04x}", cfg.id_vendor));
    linux::write_text_file(root / "idProduct",
                           std::format("0x{:04x}", cfg.id_product));
    linux::write_text_file(root / "bcdDevice",
                           std::format("0x{:04x}", cfg.bcd_device));
    linux::write_text_file(root / "bcdUSB", "0x0200");
    LOG_DEBUG(std::format("Wrote device descriptor attrs for {}: {:04x}:{:04x}",
                          root.filename().string(), cfg.id_vendor,
                          cfg.id_product));

    // String descriptors.
    const std::filesystem::path strings_dir = root / "strings" / cfg.locale;
    linux::mkdir_checked(strings_dir);
    linux::write_text_file(strings_dir / "manufacturer", cfg.manufacturer);
    linux::write_text_file(strings_dir / "product", cfg.product);
    if (!cfg.serial.empty())
      linux::write_text_file(strings_dir / "serialnumber", cfg.serial);
    LOG_DEBUG("Wrote string descriptors in " + strings_dir.string());

    // Configuration.
    const std::filesystem::path config_dir = root / "configs" / "c.1";
    linux::mkdir_checked(config_dir);
    const std::filesystem::path config_strings_dir =
        config_dir / "strings" / cfg.locale;
    linux::mkdir_checked(config_strings_dir);
    linux::write_text_file(config_strings_dir / "configuration",
                           cfg.config_name);
    linux::write_text_file(config_dir / "MaxPower", "250");
    LOG_DEBUG("Wrote USB configuration: " + config_dir.string());

    // Optional USB Audio Class stub functions for composite MI_03 topology.
    // Preference order: uac1_legacy (real DS4 protocol), then uac2 as fallback.
    std::string audio_func_name;
    if (cfg.composite_audio) {
      const char* const kAudioCandidates[] = {"uac1_legacy.usb0", "uac2.usb0"};
      for (const char* candidate : kAudioCandidates) {
        const std::filesystem::path func_dir = root / "functions" / candidate;
        std::error_code ec;
        std::filesystem::create_directory(func_dir, ec);
        if (!ec) {
          audio_func_name = candidate;
          LOG_INFO(std::format(
              "Audio stub function {} created for MI_03 topology", candidate));
          linux::symlink_checked(func_dir, config_dir / candidate);
          LOG_DEBUG(std::format("Linked audio function into config: {} -> {}",
                                (config_dir / candidate).string(),
                                func_dir.string()));
          break;
        }
        LOG_DEBUG(std::format("Audio function {} unavailable: {}", candidate,
                              ec.message()));
      }
      if (audio_func_name.empty()) {
        LOG_WARN(
            "No audio gadget function module available (usb_f_uac1_legacy, "
            "usb_f_uac2); HID interface will be MI_00 instead of MI_03. "
            "Load usb_f_uac2 to fix: modprobe usb_f_uac2");
      }
    }

    // HID function.
    const std::filesystem::path function_dir = root / "functions" / "hid.usb0";
    linux::mkdir_checked(function_dir);
    linux::write_text_file(function_dir / "protocol",
                           std::format("{}", cfg.hid_protocol));
    linux::write_text_file(function_dir / "subclass",
                           std::format("{}", cfg.hid_subclass));
    linux::write_text_file(function_dir / "report_length",
                           std::format("{}", cfg.report_length));

    // Set interrupt IN endpoint polling interval (best-effort, added
    // ~kernel 5.10).
    {
      const std::filesystem::path interval_attr = function_dir / "interval";
      std::error_code ec;
      if (std::filesystem::exists(interval_attr, ec)) {
        linux::write_text_file(interval_attr,
                               std::format("{}", cfg.poll_interval));
        LOG_DEBUG(std::format("Set USB interrupt poll interval to {}",
                              cfg.poll_interval));
      } else {
        LOG_DEBUG("configfs 'interval' attr not present; using kernel default");
      }
    }

    // Disable the interrupt OUT endpoint so f_hid accepts SET_REPORT control
    // transfers. Without this, Wine HidD_SetFeature calls fail with EPIPE
    // (Broken pipe). Best-effort: kernels < 5.12 may not expose the
    // no_out_endpoint attribute.
    if (cfg.no_out_endpoint) {
      const std::filesystem::path no_out_attr =
          function_dir / "no_out_endpoint";
      std::error_code ec;
      if (std::filesystem::exists(no_out_attr, ec)) {
        try {
          linux::write_text_file(no_out_attr, "1");
          LOG_INFO(
              "Disabled f_hid interrupt OUT endpoint "
              "(no_out_endpoint=1) — SET_REPORT control "
              "transfers will be accepted");
        } catch (const std::exception& e) {
          LOG_WARN(
              std::format("Failed to set no_out_endpoint=1 on {}: {} — "
                          "Wine SetFeature calls will fail with EPIPE",
                          no_out_attr.string(), e.what()));
        }
      } else {
        LOG_WARN(
            std::format("configfs attribute {} not present (kernel too old?) — "
                        "Wine SetFeature calls may fail with EPIPE",
                        no_out_attr.string()));
      }
    }

    LOG_DEBUG("Configured HID function: " + function_dir.string());

    // Write report descriptor.
    if (cfg.report_descriptor.empty())
      throw std::runtime_error("GadgetConfig: report_descriptor is empty");
    linux::write_binary_file(function_dir / "report_desc",
                             cfg.report_descriptor);
    LOG_DEBUG(std::format("Wrote HID report descriptor: {} bytes",
                          cfg.report_descriptor.size()));

    // Link HID function into configuration.
    linux::symlink_checked(function_dir, config_dir / "hid.usb0");
    LOG_DEBUG(std::format("Linked HID function into config: {} -> {}",
                          (config_dir / "hid.usb0").string(),
                          function_dir.string()));

    // Bind to UDC.
    std::string udc_name;
    const auto available_udcs = linux::configfs::list_udcs();
    LOG_DEBUG("Available UDCs before bind: " +
              path_vector_text(available_udcs));
    if (!cfg.udc.empty()) {
      udc_name = std::filesystem::path(cfg.udc).filename().string();
      const std::filesystem::path udc_path =
          std::filesystem::path("/sys/class/udc") / udc_name;
      if (!linux::path_exists(udc_path)) {
        throw std::runtime_error("Configured UDC not found: " + udc_name +
                                 " - check /sys/class/udc");
      }
    } else {
      udc_name = linux::configfs::find_udc(cfg.instance_index).string();
    }
    LOG_INFO(std::format("Binding gadget {} to UDC {} ({})",
                         root.filename().string(), udc_name,
                         udc_state_text(udc_name)));

    // Try to bind. If binding fails and we added an audio stub, the audio
    // function may be incompatible with this UDC driver. Remove it and
    // retry once — HID starts at MI_00 instead of MI_03 but still works.
    auto remove_audio_stub = [&]() noexcept {
      if (audio_func_name.empty()) return;
      try {
        linux::unlink_if_exists(config_dir / audio_func_name);
      } catch (...) {
      }
      try {
        linux::rmdir_if_exists(root / "functions" / audio_func_name);
      } catch (...) {
      }
      audio_func_name.clear();
    };

    try {
      linux::write_text_file(root / "UDC", udc_name);
    } catch (const std::exception& e) {
      if (audio_func_name.empty()) throw;
      LOG_WARN(std::format(
          "Gadget bind with audio stub {} failed ({}); "
          "removing audio stub and retrying — HID will be MI_00 not MI_03",
          audio_func_name, e.what()));
      remove_audio_stub();
      linux::write_text_file(root / "UDC",
                             udc_name);  // propagates on second failure
    }

    LOG_INFO("Gadget " + root.filename().string() + " bound to UDC: " +
             udc_name + " (" + udc_state_text(udc_name) + ")");

    // Discover the newly created /dev/hidgX node.
    std::string hidg_path;
    std::set<std::filesystem::path> last_hidg_now;
    for (int attempt = 0; attempt < 40; ++attempt) {
      const auto hidg_now = enumerate_hidg();
      if (attempt == 0 || attempt == 39 || hidg_now != last_hidg_now) {
        LOG_DEBUG(std::format("hidg discovery attempt {}/40: {}", attempt + 1,
                              path_set_text(hidg_now)));
        last_hidg_now = hidg_now;
      }
      for (const auto& node : hidg_now) {
        if (!hidg_before.contains(node)) {
          hidg_path = node.string();
          break;
        }
      }
      if (!hidg_path.empty()) break;
      ::usleep(50'000);  // 50 ms
    }
    if (hidg_path.empty()) {
      throw std::runtime_error(
          "No new /dev/hidgX appeared after binding gadget " +
          root.filename().string() + "; before=[" + path_set_text(hidg_before) +
          "] after=[" + path_set_text(enumerate_hidg()) + "]");
    }

    // Open the hidg node.
    const int fd = ::open(hidg_path.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
      throw std::system_error(errno, std::generic_category(),
                              "open(" + hidg_path + ")");
    }
    struct stat st{};
    if (::fstat(fd, &st) == 0) {
      LOG_DEBUG(std::format("Opened {} fd={} rdev={}:{}", hidg_path, fd,
                            major(st.st_rdev), minor(st.st_rdev)));
    } else {
      LOG_DEBUG(std::format("Opened {} fd={} (fstat failed: {})", hidg_path, fd,
                            std::strerror(errno)));
    }

    UsbHidGadget g;
    g.gadget_root_ = root;
    g.udc_name_ = udc_name;
    g.hidg_path_ = hidg_path;
    g.audio_func_name_ = audio_func_name;
    g.bound_ = true;
    g.hidg_fd_.reset(fd);

    LOG_INFO("HID gadget ready at " + hidg_path);
    return g;

  } catch (...) {
    // Best-effort cleanup on failure.
    LOG_WARN("Gadget creation failed; cleaning partial tree: " + root.string());
    UsbHidGadget tmp;
    tmp.gadget_root_ = root;
    auto udc_path = root / "UDC";
    if (linux::path_exists(udc_path)) tmp.bound_ = true;
    tmp.destroy();
    throw;
  }
}

void UsbHidGadget::destroy() noexcept {
  if (!bound_ && gadget_root_.empty()) return;

  const std::filesystem::path root = gadget_root_;
  LOG_DEBUG(std::format(
      "Destroying gadget root={} bound={} udc={} hidg={} reports_written={} "
      "would_block_drops={} unavailable_drops={}",
      root.string(), bool_text(bound_),
      udc_name_.empty() ? "(none)" : udc_name_,
      hidg_path_.empty() ? "(none)" : hidg_path_, reports_written_,
      would_block_drops_, unavailable_drops_));

  // Close hidg fd first so the kernel can cleanly remove the device.
  hidg_fd_.reset();

  // Remove any audio stub functions before the main tree cleanup (covers both
  // normal teardown and stale cleanup paths where audio_func_name_ may be
  // empty).
  {
    const auto funcs_dir = root / "functions";
    const auto config_c1 = root / "configs" / "c.1";
    std::error_code ec;
    if (std::filesystem::exists(funcs_dir, ec) && !ec) {
      for (auto& entry : std::filesystem::directory_iterator(funcs_dir, ec)) {
        const auto name = entry.path().filename().string();
        if (name.starts_with("uac")) {
          try {
            linux::unlink_if_exists(config_c1 / name);
          } catch (...) {
          }
          try {
            linux::rmdir_if_exists(entry.path());
          } catch (...) {
          }
        }
      }
    }
    audio_func_name_.clear();
  }

  destroy_configfs_gadget_tree(root, bound_);
  bound_ = false;

  LOG_DEBUG("Gadget destroyed: " + gadget_root_.filename().string());
  gadget_root_.clear();
}

UsbHidGadget::~UsbHidGadget() { destroy(); }

UsbHidGadget::UsbHidGadget(UsbHidGadget&& other) noexcept
    : hidg_fd_(std::move(other.hidg_fd_)),
      gadget_root_(std::move(other.gadget_root_)),
      udc_name_(std::move(other.udc_name_)),
      hidg_path_(std::move(other.hidg_path_)),
      audio_func_name_(std::move(other.audio_func_name_)),
      bound_(std::exchange(other.bound_, false)),
      last_write_result_(other.last_write_result_),
      reports_written_(std::exchange(other.reports_written_, 0)),
      would_block_drops_(std::exchange(other.would_block_drops_, 0)),
      unavailable_drops_(std::exchange(other.unavailable_drops_, 0)) {}

UsbHidGadget& UsbHidGadget::operator=(UsbHidGadget&& other) noexcept {
  if (this != &other) {
    destroy();
    hidg_fd_ = std::move(other.hidg_fd_);
    gadget_root_ = std::move(other.gadget_root_);
    udc_name_ = std::move(other.udc_name_);
    hidg_path_ = std::move(other.hidg_path_);
    audio_func_name_ = std::move(other.audio_func_name_);
    bound_ = std::exchange(other.bound_, false);
    last_write_result_ = other.last_write_result_;
    reports_written_ = std::exchange(other.reports_written_, 0);
    would_block_drops_ = std::exchange(other.would_block_drops_, 0);
    unavailable_drops_ = std::exchange(other.unavailable_drops_, 0);
  }
  return *this;
}

void UsbHidGadget::write_input_report(std::span<const std::byte> report) {
  const auto result =
      linux::write_report_once(hidg_fd_.get(), report, hidg_path_, true);
  if (result == linux::ReportWriteResult::would_block ||
      result == linux::ReportWriteResult::unavailable) {
    // Host not ready (e.g., no game open yet). Drop the report — this is
    // normal during startup or when no application is reading the gadget.
    uint64_t& drop_count = result == linux::ReportWriteResult::would_block
                               ? would_block_drops_
                               : unavailable_drops_;
    ++drop_count;
    if (last_write_result_ != result || should_log_drop(drop_count)) {
      LOG_DEBUG(
          std::format("HID gadget write {} on {} (drop_count={} "
                      "reports_written={} udc_state='{}')",
                      write_result_text(result), hidg_path_, drop_count,
                      reports_written_, udc_state_text(udc_name_)));
    }
    last_write_result_ = result;
    return;
  }

  ++reports_written_;
  if (last_write_result_ != linux::ReportWriteResult::complete) {
    LOG_INFO(std::format(
        "HID gadget write recovered on {} after state={} "
        "(reports_written={} would_block_drops={} unavailable_drops={})",
        hidg_path_, write_result_text(last_write_result_), reports_written_,
        would_block_drops_, unavailable_drops_));
  } else if (reports_written_ == 1) {
    LOG_DEBUG(std::format("First HID input report written to {}", hidg_path_));
  }
  last_write_result_ = linux::ReportWriteResult::complete;
}

ssize_t UsbHidGadget::read_output_report(std::span<std::byte> buf) {
  ssize_t n = ::read(hidg_fd_.get(), buf.data(), buf.size());
  if (n < 0) {
    if (errno == EAGAIN || errno == EWOULDBLOCK) return 0;
    throw std::system_error(errno, std::generic_category(),
                            "read " + hidg_path_);
  }
  return n;
}

void UsbHidGadget::write_get_report_response(std::span<const std::byte> report,
                                             bool userspace_request) {
  if (report.empty())
    throw std::invalid_argument("GET_REPORT response is empty");
  if (report.size() > MAX_REPORT_LENGTH) {
    throw std::invalid_argument(
        std::format("GET_REPORT response too large: {} > {}", report.size(),
                    MAX_REPORT_LENGTH));
  }

  usb_hidg_report response{};
  response.report_id =
      static_cast<__u8>(std::to_integer<uint8_t>(report.front()));
  response.userspace_req = userspace_request ? 1 : 0;
  response.length = static_cast<__u16>(report.size());
  for (std::size_t i = 0; i < report.size(); ++i)
    response.data[i] = static_cast<__u8>(std::to_integer<uint8_t>(report[i]));

  if (::ioctl(hidg_fd_.get(), GADGET_HID_WRITE_GET_REPORT, &response) < 0) {
    throw std::system_error(errno, std::generic_category(),
                            "GADGET_HID_WRITE_GET_REPORT " + hidg_path_);
  }

  LOG_DEBUG(
      std::format("Primed HID GET_REPORT response on {} id=0x{:02x} len={} "
                  "userspace_request={}",
                  hidg_path_, response.report_id, report.size(),
                  bool_text(userspace_request)));
}

std::optional<uint8_t> UsbHidGadget::pending_get_report_id() const {
  __u8 report_id = 0;
  if (::ioctl(hidg_fd_.get(), GADGET_HID_READ_GET_REPORT_ID, &report_id) < 0) {
    if (errno == ENOTTY || errno == EINVAL) return std::nullopt;
    throw std::system_error(errno, std::generic_category(),
                            "GADGET_HID_READ_GET_REPORT_ID " + hidg_path_);
  }
  return static_cast<uint8_t>(report_id);
}

void UsbHidGadget::cleanup_owned() {
  const std::filesystem::path gadget_dir =
      std::filesystem::path(linux::configfs::kConfigfsMount) / "usb_gadget";

  std::error_code ec;
  LOG_DEBUG("Scanning for owned gadgets in " + gadget_dir.string());
  for (auto& entry : std::filesystem::directory_iterator(gadget_dir, ec)) {
    const std::string name = entry.path().filename().string();
    if (name.starts_with(linux::configfs::kGadgetNamePrefix)) {
      const auto udc = linux::sysfs_read(entry.path() / "UDC").value_or("");
      LOG_INFO(std::format("Cleanup removing owned gadget {} bound={}",
                           entry.path().string(), bool_text(!udc.empty())));
      UsbHidGadget tmp;
      tmp.gadget_root_ = entry.path();
      if (linux::path_exists(entry.path() / "UDC")) tmp.bound_ = true;
      tmp.destroy();
    }
  }
  if (ec) {
    LOG_WARN("Owned gadget cleanup scan stopped at " + gadget_dir.string() +
             ": " + ec.message());
  }
}

}  // namespace gadget
