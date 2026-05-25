// Real BT DS4 abstraction. On open: validates VID/PID/bus, requests the BT
// calibration report (which triggers full 0x11 input reports), and fetches
// firmware info for passthrough to the USB gadget side.
#include "ds4/ds4_bt.hpp"

#include <cstddef>
#include <format>
#include <stdexcept>
#include <string>

#include "app/logging.hpp"

namespace ds4 {

namespace {

constexpr unsigned kSonyVid = 0x054c;
constexpr unsigned kDs4V1Pid = 0x05c4;
constexpr unsigned kDs4V2Pid = 0x09cc;
constexpr unsigned kBusBT = 5;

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

}  // namespace

RealDs4Bt RealDs4Bt::open(const std::filesystem::path& hidraw_path,
                          bool dump_reports) {
  RealDs4Bt dev;
  dev.dev_ = linux::HidrawDevice::open(hidraw_path);
  dev.dump_reports_ = dump_reports;

  const auto& info = dev.dev_.info();

  if (info.vendor != kSonyVid ||
      (info.product != kDs4V1Pid && info.product != kDs4V2Pid)) {
    throw std::runtime_error(
        std::format("Device at {} is not a DS4 (VID {:04x} PID {:04x})",
                    hidraw_path.string(), info.vendor, info.product));
  }

  if (info.bus_type != kBusBT) {
    throw std::runtime_error(
        std::format("Device at {} is not a Bluetooth DS4 (bus type {})",
                    hidraw_path.string(), info.bus_type));
  }

  LOG_INFO(std::format("Opened real DS4 BT: {} ({} / {}:{:04x})",
                       hidraw_path.string(), info.name, info.vendor,
                       info.product));
  LOG_DEBUG(
      std::format("Real DS4 metadata: path={} bus={} physical='{}' "
                  "report_descriptor={} bytes dump_reports={}",
                  hidraw_path.string(), info.bus_type,
                  info.physical.empty() ? "(unknown)" : info.physical,
                  info.report_descriptor.size(), dump_reports ? "yes" : "no"));

  dev.request_calibration();
  dev.fetch_firmware();

  return dev;
}

std::optional<Ds4State> RealDs4Bt::read_state() {
  ssize_t n = dev_.read_report(read_buf_);
  if (n <= 0) return std::nullopt;

  std::span<const std::byte> bytes{read_buf_.data(),
                                   static_cast<std::size_t>(n)};
  if (dump_reports_) {
    LOG_INFO(std::format("BT input report ({} bytes): {}", n, hex_dump(bytes)));
  }

  auto result = parse_bt_input_report(bytes);

  if (!result) {
    LOG_DEBUG(
        std::format("Unrecognised BT input report; len={} report_id=0x{:02x}",
                    bytes.size(), report_id_or_zero(bytes)));
  }
  return result;
}

void RealDs4Bt::send_output(const Ds4Output& output) {
  auto report = encode_bt_output_report(output);
  if (dump_reports_) LOG_INFO("BT output report: " + hex_dump(report));
  dev_.write_report(report);
}

void RealDs4Bt::request_calibration() {
  // Report 0x05: triggers the controller to switch to full 0x11 input reports.
  constexpr std::size_t kBtCalibrationResponseSize = 41;
  try {
    bt_calibration_report_ =
        dev_.get_feature_report(std::byte{0x05}, kBtCalibrationResponseSize);
    LOG_DEBUG(std::format(
        "BT calibration feature report received ({} bytes, id=0x{:02x})",
        bt_calibration_report_.size(),
        report_id_or_zero(bt_calibration_report_)));
  } catch (const std::exception& e) {
    LOG_WARN(std::string("BT calibration request failed (non-fatal): ") +
             e.what());
  }
}

void RealDs4Bt::fetch_firmware() {
  // Report 0xa3: 49-byte firmware info (ASCII date/time). Same format on BT and
  // USB.
  constexpr std::size_t kFirmwareReportSize = 49;
  try {
    firmware_report_ =
        dev_.get_feature_report(std::byte{0xa3}, kFirmwareReportSize);
    LOG_DEBUG(std::format(
        "BT firmware feature report received ({} bytes, id=0x{:02x})",
        firmware_report_.size(), report_id_or_zero(firmware_report_)));
  } catch (const std::exception& e) {
    LOG_WARN(std::string("BT firmware request failed (non-fatal): ") +
             e.what());
  }
}

}  // namespace ds4
