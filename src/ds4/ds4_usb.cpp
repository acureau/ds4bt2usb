// Virtual wired DS4 USB gadget. Builds the gadget config, primes feature
// report queues (pairing 0x12, firmware 0xa3, calibration 0x02, BT addr 0x81)
// with real BT data or synthetic fallbacks, and services GET_REPORT requests.
#include "ds4/ds4_usb.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <format>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "app/logging.hpp"
#include "gadget/ds4_descriptor.hpp"
#include "gadget/gadget_config.hpp"

namespace ds4 {

namespace {

constexpr unsigned kDs4V1Pid = 0x05c4;
constexpr unsigned kDs4V2Pid = 0x09cc;
constexpr unsigned kHidGenericVid = 0x1209;
constexpr unsigned kHidGenericPid = 0xd504;

std::string hex_dump(std::span<const std::byte> bytes) {
  std::string out;
  out.reserve(bytes.size() * 3);
  for (std::size_t i = 0; i < bytes.size(); ++i) {
    if (i > 0) out.push_back(' ');
    out += std::format("{:02x}", std::to_integer<unsigned>(bytes[i]));
  }
  return out;
}

unsigned report_id_or_zero(std::span<const std::byte> bytes) noexcept {
  if (bytes.empty()) return 0;
  return std::to_integer<unsigned>(bytes.front());
}

uint8_t wired_usb_status_byte(uint8_t source_status) noexcept {
  constexpr uint8_t kRealUsbIdleStatus = 0x15u;
  constexpr uint8_t kHeadphoneBit = 0x20u;
  return static_cast<uint8_t>(kRealUsbIdleStatus |
                              (source_status & kHeadphoneBit));
}

std::optional<std::array<std::byte, 6>> parse_mac_address(
    std::string_view text) {
  if (text.empty()) return std::nullopt;

  // Normalise: accept both colon-separated (xx:xx:xx:xx:xx:xx) and
  // hyphen-separated (xx-xx-xx-xx-xx-xx) formats from HIDIOCGRAWPHYS/UNIQ.
  std::string copy{text};
  for (char& c : copy)
    if (c == '-') c = ':';

  unsigned b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0;
  if (std::sscanf(copy.c_str(), "%2x:%2x:%2x:%2x:%2x:%2x", &b0, &b1, &b2, &b3,
                  &b4, &b5) != 6)
    return std::nullopt;

  return std::array<std::byte, 6>{
      std::byte{static_cast<uint8_t>(b0)}, std::byte{static_cast<uint8_t>(b1)},
      std::byte{static_cast<uint8_t>(b2)}, std::byte{static_cast<uint8_t>(b3)},
      std::byte{static_cast<uint8_t>(b4)}, std::byte{static_cast<uint8_t>(b5)},
  };
}

std::array<std::byte, 7> ds4_bt_addr_report(std::string_view real_unique) {
  std::array<std::byte, 7> report{};
  report[0] = std::byte{0x81};
  // DS4's own BT MAC in LSB-first order (bytes 1-6).
  const auto ds4_mac =
      parse_mac_address(real_unique).value_or(std::array<std::byte, 6>{});
  std::copy(ds4_mac.rbegin(), ds4_mac.rend(), report.begin() + 1);
  return report;
}

std::array<std::byte, 16> ds4_pairing_report(std::string_view real_physical,
                                             std::string_view real_unique) {
  std::array<std::byte, 16> report{};
  report[0] = std::byte{0x12};

  // DS4's own BT MAC in LSB-first order (bytes 1-6).
  // Set the locally-administered bit so hid-playstation doesn't reject the
  // USB gadget as a duplicate of the active BT DS4 (EEXIST).
  auto ds4_mac = parse_mac_address(real_unique)
                     .value_or(std::array<std::byte, 6>{
                         std::byte{0x01},
                         std::byte{0x00},
                         std::byte{0x00},
                         std::byte{0x04},
                         std::byte{0xd5},
                         std::byte{0x02},
                     });
  ds4_mac[0] |= std::byte{0x02};
  std::copy(ds4_mac.rbegin(), ds4_mac.rend(), report.begin() + 1);

  // Byte 7: connection type. 0x08 = USB.
  report[7] = std::byte{0x08};
  report[8] = std::byte{0x25};
  report[9] = std::byte{0x00};

  // Bytes 10-15: host BT adapter MAC in LSB-first order.
  // Wine derives the XInput IG_00 instance ID from this value.
  const auto host_mac =
      parse_mac_address(real_physical).value_or(std::array<std::byte, 6>{});
  std::copy(host_mac.rbegin(), host_mac.rend(), report.begin() + 10);

  return report;
}

std::array<std::byte, 49> ds4_firmware_report_synthetic() {
  std::array<std::byte, 49> report{};
  report[0] = std::byte{0xa3};
  constexpr std::string_view build_date = "Sep 17 2021";
  constexpr std::string_view build_time = "05:17:15";
  for (std::size_t i = 0; i < build_date.size(); ++i)
    report[1 + i] = std::byte{static_cast<uint8_t>(build_date[i])};
  for (std::size_t i = 0; i < build_time.size(); ++i)
    report[17 + i] = std::byte{static_cast<uint8_t>(build_time[i])};
  // Bytes 32-47: version fields — KCD2 checks byte[34] != 0.
  report[34] = std::byte{0x01};
  report[35] = std::byte{0x18};
  report[36] = std::byte{0xb4};
  report[37] = std::byte{0x01};
  report[41] = std::byte{0x0b};
  report[42] = std::byte{0xa0};
  report[43] = std::byte{0x10};
  report[44] = std::byte{0x20};
  report[46] = std::byte{0xa0};
  report[47] = std::byte{0x02};
  return report;
}

// Returns a 49-byte USB firmware feature report (report ID 0xa3).
// Uses the real BT firmware report directly when available — the BT and USB
// 0xa3 formats are identical.  Falls back to a synthetic report otherwise.
std::vector<std::byte> make_usb_firmware_report(
    std::span<const std::byte> bt_firmware) {
  if (bt_firmware.size() == 49 && bt_firmware.front() == std::byte{0xa3}) {
    LOG_DEBUG("USB 0xa3: using real BT firmware report");
    return {bt_firmware.begin(), bt_firmware.end()};
  }
  if (!bt_firmware.empty()) {
    LOG_WARN(std::format(
        "BT firmware report has unexpected size {} or ID 0x{:02x}; "
        "falling back to synthetic 0xa3",
        bt_firmware.size(), std::to_integer<unsigned>(bt_firmware.front())));
  } else {
    LOG_DEBUG(
        "USB 0xa3: no real BT firmware report available; using synthetic "
        "fallback");
  }
  const auto arr = ds4_firmware_report_synthetic();
  return {arr.begin(), arr.end()};
}

// Returns a 37-byte USB calibration feature report (report ID 0x02).
// Translates BT calibration report 0x05 (41 bytes) when available: strips the
// BT report ID and CRC trailer. Falls back to synthetic values otherwise.
std::vector<std::byte> make_usb_calibration_report(
    std::span<const std::byte> bt_calibration) {
  if (bt_calibration.size() >= 37 &&
      bt_calibration.front() == std::byte{0x05}) {
    LOG_DEBUG(
        std::format("USB 0x02: translating real BT calibration ({} bytes)",
                    bt_calibration.size()));
    std::vector<std::byte> usb(37);
    usb[0] = std::byte{0x02};
    std::copy_n(bt_calibration.begin() + 1, 36, usb.begin() + 1);
    return usb;
  }
  if (!bt_calibration.empty()) {
    LOG_WARN(std::format(
        "BT calibration report has unexpected size {} or ID 0x{:02x}; "
        "falling back to synthetic 0x02",
        bt_calibration.size(),
        std::to_integer<unsigned>(bt_calibration.front())));
  } else {
    LOG_DEBUG(
        "USB 0x02: no real BT calibration report available; using synthetic "
        "fallback");
  }
  // Synthetic fallback — values captured from a real DS4.
  return {
      std::byte{0x02}, std::byte{0x04}, std::byte{0x00}, std::byte{0x00},
      std::byte{0x00}, std::byte{0xfd}, std::byte{0xff}, std::byte{0xe1},
      std::byte{0x22}, std::byte{0x25}, std::byte{0xdd}, std::byte{0x9c},
      std::byte{0x22}, std::byte{0x5e}, std::byte{0xdd}, std::byte{0x5e},
      std::byte{0x22}, std::byte{0x94}, std::byte{0xdd}, std::byte{0x1c},
      std::byte{0x02}, std::byte{0x1c}, std::byte{0x02}, std::byte{0x78},
      std::byte{0x20}, std::byte{0x12}, std::byte{0xe0}, std::byte{0xa9},
      std::byte{0x20}, std::byte{0x90}, std::byte{0xe0}, std::byte{0x8c},
      std::byte{0x1f}, std::byte{0x09}, std::byte{0xe0}, std::byte{0xfc},
      std::byte{0xff},
  };
}

struct Ds4FeatureReports {
  std::array<std::byte, 16> pairing{};
  std::vector<std::byte> firmware;
  std::vector<std::byte> calibration;
  std::array<std::byte, 7> bt_addr{};
};

Ds4FeatureReports make_feature_reports(
    std::string_view real_physical, std::string_view real_unique,
    std::span<const std::byte> bt_firmware,
    std::span<const std::byte> bt_calibration) {
  Ds4FeatureReports reports;
  reports.pairing = ds4_pairing_report(real_physical, real_unique);
  reports.firmware = make_usb_firmware_report(bt_firmware);
  reports.calibration = make_usb_calibration_report(bt_calibration);
  reports.bt_addr = ds4_bt_addr_report(real_unique);
  return reports;
}

bool is_unsupported_get_report_error(int err) noexcept {
  return err == ENOTTY || err == EINVAL || err == ENOSYS || err == EOPNOTSUPP;
}

// Best-effort priming for kernels with the f_hid GET_REPORT userspace ioctls.
bool prime_ds4_feature_reports(gadget::UsbHidGadget& gadget,
                               const Ds4FeatureReports& reports) {
  try {
    gadget.write_get_report_response(reports.pairing, false);
    gadget.write_get_report_response(reports.firmware, false);
    gadget.write_get_report_response(reports.calibration, false);
    gadget.write_get_report_response(reports.bt_addr, false);
  } catch (const std::system_error& e) {
    if (is_unsupported_get_report_error(e.code().value())) {
      LOG_WARN(
          "Kernel HID gadget GET_REPORT ioctls are unavailable; "
          "continuing without userspace feature-report responses");
    } else {
      LOG_WARN(std::format(
          "Failed to prime DS4 feature reports (continuing): {}", e.what()));
    }
    return false;
  } catch (const std::exception& e) {
    LOG_WARN(std::format("Failed to prime DS4 feature reports (continuing): {}",
                         e.what()));
    return false;
  }

  LOG_INFO(std::format(
      "Primed DS4 feature reports for hid-playstation: "
      "pairing=0x12/{} firmware=0xa3/{} calibration=0x02/{} bt_addr=0x81/{}",
      reports.pairing.size(), reports.firmware.size(),
      reports.calibration.size(), reports.bt_addr.size()));
  return true;
}

}  // namespace

bool is_ds4_usb_profile(std::string_view profile) noexcept {
  return profile == kDs4ProfileAuto || profile == kDs4ProfileHidGeneric ||
         profile == kDs4ProfileV1 || profile == kDs4ProfileV2;
}

std::string ds4_usb_profile_for_product_id(unsigned product_id) {
  if (product_id == kDs4V1Pid) return std::string(kDs4ProfileV1);
  if (product_id == kDs4V2Pid) return std::string(kDs4ProfileV2);
  return std::string(kDs4ProfileV2);
}

std::string resolve_ds4_usb_profile(std::string_view requested_profile,
                                    unsigned product_id) {
  if (requested_profile == kDs4ProfileAuto)
    return ds4_usb_profile_for_product_id(product_id);
  return std::string(requested_profile);
}

gadget::GadgetConfig make_ds4_gadget_config(unsigned instance_index,
                                            std::string_view profile,
                                            std::string_view udc) {
  gadget::GadgetConfig cfg{};
  if (profile == kDs4ProfileHidGeneric) {
    cfg.id_vendor = kHidGenericVid;
    cfg.id_product = kHidGenericPid;
    cfg.manufacturer = "ds4bt2usb";
    cfg.product = "DS4 BT-to-USB Virtual Controller";
    cfg.serial = std::format("ds4bt2usb-{}", instance_index);
  } else if (profile == kDs4ProfileV1) {
    cfg.id_vendor = 0x054c;
    cfg.id_product = kDs4V1Pid;
    cfg.serial = std::format("ds4bt2usb-{}", instance_index);
  } else if (profile == kDs4ProfileV2) {
    cfg.id_vendor = 0x054c;
    cfg.id_product = kDs4V2Pid;
    cfg.manufacturer = "Sony Interactive Entertainment";
    cfg.serial = std::format("ds4bt2usb-{}", instance_index);
  } else {
    throw std::invalid_argument("Unsupported DS4 profile: " +
                                std::string(profile));
  }
  cfg.bcd_device = 0x0100;
  cfg.report_length = static_cast<uint16_t>(kUsbInputReportTotalLen);
  cfg.udc = std::string(udc);
  cfg.instance_index = instance_index;

  const auto desc = gadget::ds4_usb_report_descriptor();
  cfg.report_descriptor.assign(
      reinterpret_cast<const std::byte*>(desc.data()),
      reinterpret_cast<const std::byte*>(desc.data()) + desc.size());
  LOG_DEBUG(std::format(
      "DS4 USB gadget config: instance={} profile={} vid={:04x} pid={:04x} "
      "manufacturer='{}' product='{}' serial={} report_length={} "
      "descriptor={} bytes udc={}",
      instance_index, profile, cfg.id_vendor, cfg.id_product, cfg.manufacturer,
      cfg.product, cfg.serial.empty() ? "(empty)" : cfg.serial,
      cfg.report_length, cfg.report_descriptor.size(),
      cfg.udc.empty() ? "(auto)" : cfg.udc));
  return cfg;
}

VirtualDs4Usb VirtualDs4Usb::create(
    unsigned instance_index, std::string_view profile, std::string_view udc,
    std::string_view real_physical, std::string_view real_unique,
    std::span<const std::byte> bt_firmware,
    std::span<const std::byte> bt_calibration, bool dump_reports) {
  auto cfg = make_ds4_gadget_config(instance_index, profile, udc);

  VirtualDs4Usb v;
  v.gadget_ = gadget::UsbHidGadget::create(cfg);
  if (profile == kDs4ProfileV1 || profile == kDs4ProfileV2) {
    auto reports = make_feature_reports(real_physical, real_unique, bt_firmware,
                                        bt_calibration);
    v.get_report_supported_ = prime_ds4_feature_reports(v.gadget_, reports);
    v.feature_report_12_.assign(reports.pairing.begin(), reports.pairing.end());
    v.feature_report_a3_ = std::move(reports.firmware);
    v.feature_report_02_ = std::move(reports.calibration);
    v.feature_report_81_.assign(reports.bt_addr.begin(), reports.bt_addr.end());
  }
  v.dump_reports_ = dump_reports;
  LOG_INFO("Virtual DS4 USB gadget " + std::to_string(instance_index) +
           " created (" + std::string(profile) + ")");
  return v;
}

void VirtualDs4Usb::send_state(const Ds4State& state) {
  Ds4State usb_state = state;
  usb_state.status = wired_usb_status_byte(state.status);
  auto report = encode_usb_input_report(usb_state);
  if (dump_reports_) LOG_INFO("USB input report: " + hex_dump(report));
  gadget_.write_input_report(report);
}

std::optional<Ds4Output> VirtualDs4Usb::read_output() {
  ssize_t n = gadget_.read_output_report(out_buf_);
  if (n <= 0) return std::nullopt;

  std::span<const std::byte> bytes{out_buf_.data(),
                                   static_cast<std::size_t>(n)};
  if (dump_reports_) {
    LOG_INFO(
        std::format("USB output report ({} bytes): {}", n, hex_dump(bytes)));
  }

  auto result = parse_usb_output_report(bytes);

  if (!result) {
    LOG_DEBUG(std::format(
        "Unrecognised USB output report from host; len={} report_id=0x{:02x}",
        bytes.size(), report_id_or_zero(bytes)));
  }
  return result;
}

void VirtualDs4Usb::service_pending_get_report() {
  if (!get_report_supported_) return;

  const auto report_id = gadget_.pending_get_report_id();
  if (!report_id) return;

  // Serve from persisted feature report data; re-prime the one-shot queue for
  // future requests.
  std::span<const std::byte> known;
  if (*report_id == 0x12u && !feature_report_12_.empty())
    known = feature_report_12_;
  else if (*report_id == 0xa3u && !feature_report_a3_.empty())
    known = feature_report_a3_;
  else if (*report_id == 0x02u && !feature_report_02_.empty())
    known = feature_report_02_;
  else if (*report_id == 0x81u && !feature_report_81_.empty())
    known = feature_report_81_;

  if (!known.empty()) {
    gadget_.write_get_report_response(known, true);
    LOG_DEBUG(std::format("Served HID feature report 0x{:02x} ({} bytes)",
                          *report_id, known.size()));
    // Re-prime for the next request (one-shot queue).
    gadget_.write_get_report_response(known, false);
    return;
  }

  std::array<std::byte, kUsbInputReportTotalLen> fallback{};
  fallback[0] = std::byte{*report_id};
  LOG_WARN(
      std::format("Host requested unprimed HID feature report 0x{:02x}; "
                  "answering with ID-only fallback",
                  *report_id));
  gadget_.write_get_report_response(fallback, true);
}

}  // namespace ds4
