#include "tauriel/hardware/disk_health.hpp"

#include <fcntl.h>
#include <linux/nvme_ioctl.h>
#include <sys/ioctl.h>
#include <systemd/sd-bus.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "tauriel/core/text_utils.hpp"
#include "tauriel/hardware/disk_info.hpp"
#include "udisks_helpers.hpp"

namespace tauriel {

namespace {

std::uint64_t ReadLeBytes(std::string_view log, std::size_t offset,
                          std::size_t count) {
  std::uint64_t value = 0;
  for (std::size_t i = 0; i < count; ++i) {
    value |=
        static_cast<std::uint64_t>(static_cast<unsigned char>(log[offset + i]))
        << (8 * i);
  }
  return value;
}

// nvme0n1 -> nvme0. Whole-disk names only, so the namespace suffix is the
// last 'n' in the name.
std::string NvmeControllerForDisk(const std::string& disk) {
  if (!disk.starts_with("nvme")) {
    return {};
  }
  const std::size_t kPos = disk.rfind('n');
  if (kPos == std::string::npos || kPos <= 3) {
    return {};
  }
  return disk.substr(0, kPos);
}

// ponytail: SMART reads run on the GUI thread each refresh with a 1.5s
// timeout. Move them to a worker if a slow controller or bus ever stalls
// the UI.
std::optional<std::string> ReadNvmeSmartLog(const std::string& disk) {
  const std::string kController = NvmeControllerForDisk(disk);
  if (kController.empty()) {
    return std::nullopt;
  }
  const std::array<std::string, 2> kPaths = {
      "/dev/" + kController,
      "/dev/" + disk,
  };
  for (const std::string& path : kPaths) {
    const int kFd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (kFd < 0) {
      continue;
    }
    std::string log(512, '\0');
    nvme_passthru_cmd cmd{};
    cmd.opcode = 0x02;  // admin get log page
    cmd.nsid = 0xffffffff;
    cmd.addr = reinterpret_cast<__u64>(log.data());
    cmd.data_len = static_cast<__u32>(log.size());
    cmd.cdw10 = (127U << 16U) | 0x02U;  // 512 bytes of SMART/health log
    cmd.timeout_ms = 1000;
    const int kRc = ioctl(kFd, NVME_IOCTL_ADMIN_CMD, &cmd);
    close(kFd);
    if (kRc == 0) {
      return log;
    }
  }
  return std::nullopt;
}

std::optional<std::vector<std::string>> SdBusWarningsProperty(
    sd_bus* bus, const std::string& path) {
  detail::SdError error;
  char** raw = nullptr;
  if (sd_bus_get_property_strv(bus, "org.freedesktop.UDisks2", path.c_str(),
                               "org.freedesktop.UDisks2.NVMe.Controller",
                               "SmartCriticalWarning", error.Out(), &raw) < 0) {
    return std::nullopt;
  }
  std::vector<std::string> warnings;
  if (raw != nullptr) {
    for (char** item = raw; *item != nullptr; ++item) {
      warnings.emplace_back(*item);
      free(*item);
    }
    free(static_cast<void*>(raw));
  }
  return warnings;
}

bool ReadUdisksAttribute(sd_bus_message* reply, const char* key,
                         int& available_spare, int& spare_threshold,
                         int& percent_used, std::uint64_t& media_errors,
                         bool& saw_percent_used) {
  char type = 0;
  const char* contents = nullptr;
  if (sd_bus_message_peek_type(reply, &type, &contents) < 0) {
    return false;
  }
  if (std::strcmp(key, "avail_spare") == 0 && type == 'y') {
    std::uint8_t value = 0;
    if (sd_bus_message_read(reply, "y", &value) < 0) {
      return false;
    }
    available_spare = value;
    return true;
  }
  if (std::strcmp(key, "spare_thresh") == 0 && type == 'y') {
    std::uint8_t value = 0;
    if (sd_bus_message_read(reply, "y", &value) < 0) {
      return false;
    }
    spare_threshold = value;
    return true;
  }
  if (std::strcmp(key, "percent_used") == 0 && type == 'y') {
    std::uint8_t value = 0;
    if (sd_bus_message_read(reply, "y", &value) < 0) {
      return false;
    }
    percent_used = value;
    saw_percent_used = true;
    return true;
  }
  if (std::strcmp(key, "media_errors") == 0 && type == 't') {
    std::uint64_t value = 0;
    if (sd_bus_message_read(reply, "t", &value) < 0) {
      return false;
    }
    media_errors = value;
    return true;
  }
  return sd_bus_message_skip(reply, nullptr) >= 0;
}

bool ParseUdisksAttributesMessage(sd_bus_message* reply, int& available_spare,
                                  int& spare_threshold, int& percent_used,
                                  std::uint64_t& media_errors) {
  bool saw_percent_used = false;
  if (sd_bus_message_enter_container(reply, 'a', "{sv}") < 0) {
    return false;
  }
  int rc = 0;
  while ((rc = sd_bus_message_enter_container(reply, 'e', "sv")) > 0) {
    const char* key = nullptr;
    if (sd_bus_message_read(reply, "s", &key) < 0 ||
        sd_bus_message_enter_container(reply, 'v', nullptr) < 0 ||
        !ReadUdisksAttribute(reply, key, available_spare, spare_threshold,
                             percent_used, media_errors, saw_percent_used) ||
        sd_bus_message_exit_container(reply) < 0 ||
        sd_bus_message_exit_container(reply) < 0) {
      return false;
    }
  }
  if (rc < 0 || sd_bus_message_exit_container(reply) < 0) {
    return false;
  }
  return saw_percent_used;
}

std::optional<DiskHealth> ReadUdisksNvmeHealth(sd_bus* bus,
                                               const std::string& drive_path) {
  detail::SdError error;
  sd_bus_message* raw_reply = nullptr;
  if (sd_bus_call_method(bus, "org.freedesktop.UDisks2", drive_path.c_str(),
                         "org.freedesktop.UDisks2.NVMe.Controller",
                         "SmartGetAttributes", error.Out(), &raw_reply, "a{sv}",
                         0) < 0) {
    return std::nullopt;
  }
  detail::SdMessagePtr reply(raw_reply);
  int available_spare = 0;
  int spare_threshold = 0;
  int percent_used = 0;
  std::uint64_t media_errors = 0;
  if (!ParseUdisksAttributesMessage(reply.get(), available_spare,
                                    spare_threshold, percent_used,
                                    media_errors)) {
    return std::nullopt;
  }
  const auto kWarnings = SdBusWarningsProperty(bus, drive_path);
  if (!kWarnings) {
    return std::nullopt;
  }
  const auto kTemperature = detail::SdBusTrivialProperty<std::uint16_t>(
      bus, drive_path, "org.freedesktop.UDisks2.NVMe.Controller",
      "SmartTemperature", 'q');
  const auto kHours = detail::SdBusTrivialProperty<std::uint64_t>(
      bus, drive_path, "org.freedesktop.UDisks2.NVMe.Controller",
      "SmartPowerOnHours", 't');
  return DiskHealthReader::ParseUdisksSmart(
      *kWarnings, kTemperature.value_or(0), available_spare, spare_threshold,
      percent_used, kHours.value_or(0), media_errors);
}

struct AtaSmartSummary {
  int wear_used = -1;
  std::uint64_t crc_errors = 0;
  bool crc_available = false;
};

AtaSmartSummary ReadUdisksAtaSmartSummary(sd_bus* bus,
                                          const std::string& drive_path) {
  detail::SdError error;
  sd_bus_message* raw_reply = nullptr;
  if (sd_bus_call_method(bus, "org.freedesktop.UDisks2", drive_path.c_str(),
                         "org.freedesktop.UDisks2.Drive.Ata",
                         "SmartGetAttributes", error.Out(), &raw_reply, "a{sv}",
                         0) < 0) {
    return {};
  }
  detail::SdMessagePtr reply(raw_reply);
  if (sd_bus_message_enter_container(reply.get(), 'a', "(ysqiiixia{sv})") < 0) {
    return {};
  }
  AtaSmartSummary summary;
  int rc = 0;
  while ((rc = sd_bus_message_enter_container(reply.get(), 'r',
                                              "ysqiiixia{sv}")) > 0) {
    std::uint8_t id = 0;
    const char* name = nullptr;
    std::uint16_t flags = 0;
    std::int32_t value = -1;
    std::int32_t worst = -1;
    std::int32_t threshold = -1;
    std::int64_t pretty = 0;
    std::int32_t pretty_unit = 0;
    if (sd_bus_message_read(reply.get(), "ysqiiixi", &id, &name, &flags, &value,
                            &worst, &threshold, &pretty, &pretty_unit) < 0 ||
        sd_bus_message_skip(reply.get(), "a{sv}") < 0 ||
        sd_bus_message_exit_container(reply.get()) < 0) {
      return {};
    }
    if (name == nullptr) {
      continue;
    }
    if (summary.wear_used < 0) {
      if (const auto kWear =
              DiskHealthReader::ParseAtaWearPercentUsed(name, id, value)) {
        summary.wear_used = *kWear;
      }
    }
    if (!summary.crc_available) {
      if (const auto kCrc =
              DiskHealthReader::ParseAtaCrcErrorCount(name, id, pretty)) {
        summary.crc_available = true;
        summary.crc_errors = *kCrc;
      }
    }
  }
  if (rc < 0 || sd_bus_message_exit_container(reply.get()) < 0) {
    return {};
  }
  return summary;
}

std::optional<DiskHealth> ReadUdisksAtaHealth(sd_bus* bus,
                                              const std::string& drive_path) {
  constexpr const char* kInterface = "org.freedesktop.UDisks2.Drive.Ata";
  const auto kSupported = detail::SdBusTrivialProperty<int>(
      bus, drive_path, kInterface, "SmartSupported", 'b');
  const auto kUpdated = detail::SdBusTrivialProperty<std::uint64_t>(
      bus, drive_path, kInterface, "SmartUpdated", 't');
  if (!kSupported || *kSupported == 0 || !kUpdated || *kUpdated == 0) {
    return std::nullopt;
  }
  const auto kFailing = detail::SdBusTrivialProperty<int>(
      bus, drive_path, kInterface, "SmartFailing", 'b');
  const auto kFailingAttrs = detail::SdBusTrivialProperty<std::int32_t>(
      bus, drive_path, kInterface, "SmartNumAttributesFailing", 'i');
  const auto kBadSectors = detail::SdBusTrivialProperty<std::int64_t>(
      bus, drive_path, kInterface, "SmartNumBadSectors", 'x');
  const auto kTemperature = detail::SdBusTrivialProperty<double>(
      bus, drive_path, kInterface, "SmartTemperature", 'd');
  const auto kSeconds = detail::SdBusTrivialProperty<std::uint64_t>(
      bus, drive_path, kInterface, "SmartPowerOnSeconds", 't');
  const AtaSmartSummary kAttrs = ReadUdisksAtaSmartSummary(bus, drive_path);
  return DiskHealthReader::ParseUdisksAtaSmart(
      *kSupported != 0, *kUpdated, kFailing.value_or(0) != 0,
      kFailingAttrs.value_or(-1), kBadSectors.value_or(-1),
      kTemperature.value_or(0.0), kSeconds.value_or(0), kAttrs.wear_used,
      kAttrs.crc_errors, kAttrs.crc_available);
}

std::optional<DiskHealth> ReadUdisksHealth(const std::string& disk) {
  sd_bus* raw_bus = nullptr;
  if (sd_bus_open_system(&raw_bus) < 0) {
    return std::nullopt;
  }
  detail::SdBusPtr bus(raw_bus);
  sd_bus_set_method_call_timeout(bus.get(), 1500ULL * 1000ULL);

  const std::string kBlockPath =
      "/org/freedesktop/UDisks2/block_devices/" + disk;
  const auto kDrivePath = detail::SdBusObjectPathProperty(
      bus.get(), kBlockPath, "org.freedesktop.UDisks2.Block", "Drive");
  if (!kDrivePath || kDrivePath->empty()) {
    return std::nullopt;
  }
  if (auto nvme = ReadUdisksNvmeHealth(bus.get(), *kDrivePath)) {
    return nvme;
  }
  return ReadUdisksAtaHealth(bus.get(), *kDrivePath);
}

// UDisks2 Drive.RotationRate is the only portable source for RPM; sysfs
// only says whether the media spins. Returns 0 when the property is
// missing, -1, or UDisks2 is not running.

}  // namespace

DiskHealth DiskHealthReader::ParseNvmeSmartLog(std::string_view log) {
  DiskHealth health;
  if (log.size() < 512) {
    return health;
  }
  const auto kByte = [log](std::size_t offset) {
    return static_cast<unsigned>(static_cast<unsigned char>(log[offset]));
  };
  const unsigned kCritical = kByte(0);
  const int kKelvin = static_cast<int>(ReadLeBytes(log, 1, 2));
  health.temperature_c = kKelvin > 273 ? kKelvin - 273 : 0;
  health.available_spare = static_cast<int>(kByte(3));
  health.spare_threshold = static_cast<int>(kByte(4));
  health.percent_used = std::min(static_cast<int>(kByte(5)), 100);
  health.power_on_hours = ReadLeBytes(log, 128, 8);
  health.media_errors = ReadLeBytes(log, 160, 8);
  health.available = true;
  health.wear_available = true;
  health.kind = "nvme";
  if ((kCritical & 0xFCU) != 0) {
    health.status = "BAD";
  } else if ((kCritical & 0x03U) != 0 || health.percent_used >= 100 ||
             health.media_errors > 0) {
    health.status = "CAUTION";
  } else {
    health.status = "GOOD";
  }
  return health;
}

DiskHealth DiskHealthReader::ParseUdisksSmart(
    const std::vector<std::string>& warnings, int temperature_kelvin,
    int available_spare, int spare_threshold, int percent_used,
    std::uint64_t power_on_hours, std::uint64_t media_errors) {
  DiskHealth health;
  health.available = true;
  health.kind = "nvme";
  health.wear_available = true;
  health.temperature_c =
      temperature_kelvin > 273 ? temperature_kelvin - 273 : 0;
  health.available_spare = available_spare;
  health.spare_threshold = spare_threshold;
  health.percent_used = std::min(percent_used, 100);
  health.power_on_hours = power_on_hours;
  health.media_errors = media_errors;
  bool bad = false;
  bool caution = false;
  for (const std::string& warning : warnings) {
    if (warning == "degraded" || warning == "readonly" ||
        warning == "volatile_mem" || warning == "pmr_readonly") {
      bad = true;
    } else if (!warning.empty()) {
      caution = true;
    }
  }
  if (bad) {
    health.status = "BAD";
  } else if (caution || health.percent_used >= 100 || health.media_errors > 0 ||
             health.available_spare <= health.spare_threshold) {
    health.status = "CAUTION";
  } else {
    health.status = "GOOD";
  }
  return health;
}

std::optional<int> DiskHealthReader::ParseAtaWearPercentUsed(
    std::string_view name, int id, int normalized_value) {
  // UDisks2 exposes only a handful of well-known attribute names and
  // otherwise returns "attribute-<id>", so match the common wear IDs too.
  const bool kKnownName =
      name == "wear-leveling-count" || name == "media-wearout-indicator" ||
      name == "ssd-life-left" || name == "percent-lifetime-used" ||
      name == "percent-lifetime-remain" || name == "remaining-lifetime-perc";
  const bool kKnownId = id == 173 || id == 177 || id == 202 || id == 230 ||
                        id == 231 || id == 233;
  if ((!kKnownName && !kKnownId) || normalized_value < 0 ||
      normalized_value > 100) {
    return std::nullopt;
  }
  return 100 - normalized_value;
}

std::optional<std::uint64_t> DiskHealthReader::ParseAtaCrcErrorCount(
    std::string_view name, int id, std::int64_t raw_value) {
  const bool kCrc = name == "udma-crc-error-count" ||
                    name == "crc-error-count" || name == "sata-crc-error" ||
                    id == 199;
  if (!kCrc || raw_value < 0) {
    return std::nullopt;
  }
  return static_cast<std::uint64_t>(raw_value);
}

DiskHealth DiskHealthReader::ParseUdisksAtaSmart(
    bool smart_supported, std::uint64_t smart_updated, bool smart_failing,
    int attributes_failing, std::int64_t bad_sectors, double temperature_kelvin,
    std::uint64_t power_on_seconds, int wear_used, std::uint64_t crc_errors,
    bool crc_available) {
  DiskHealth health;
  if (!smart_supported || smart_updated == 0) {
    return health;
  }
  health.available = true;
  health.kind = "ata";
  health.temperature_c = static_cast<int>(std::lround(
      temperature_kelvin > 273.15 ? temperature_kelvin - 273.15 : 0.0));
  health.power_on_hours = power_on_seconds / 3600;
  health.media_errors =
      bad_sectors > 0 ? static_cast<std::uint64_t>(bad_sectors) : 0;
  if (crc_available) {
    health.crc_available = true;
    health.crc_errors = crc_errors;
  }
  if (wear_used >= 0) {
    health.wear_available = true;
    health.percent_used = std::min(wear_used, 100);
  }
  if (smart_failing) {
    health.status = "BAD";
  } else if (attributes_failing > 0 || bad_sectors > 0 ||
             (health.wear_available && health.percent_used >= 100)) {
    health.status = "CAUTION";
  } else {
    health.status = "GOOD";
  }
  return health;
}

DiskHealth DiskHealthReader::GetDiskHealth(const std::string& device) {
  const std::vector<std::string> kDisks = DiskInfoReader::ListWholeDisks();
  std::string disk = TrimStr(device);
  if (disk.empty()) {
    if (kDisks.empty()) {
      return {};
    }
    disk = kDisks.front();
  } else if (std::ranges::find(kDisks, disk) == kDisks.end()) {
    return {};
  }
  const auto kLog = ReadNvmeSmartLog(disk);
  if (kLog) {
    return ParseNvmeSmartLog(*kLog);
  }
  const auto kUdisks = ReadUdisksHealth(disk);
  if (kUdisks) {
    return *kUdisks;
  }
  return {};
}

}  // namespace tauriel
