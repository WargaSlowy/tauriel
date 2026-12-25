#include "tauriel/hardware/disk_info.hpp"

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "tauriel/core/text_utils.hpp"
#include "udisks_helpers.hpp"

namespace tauriel {

namespace {

bool IsWholeDisk(const std::string& name) {
  if (name.starts_with("loop") || name.starts_with("ram") ||
      name.starts_with("dm-") || name.starts_with("zram")) {
    return false;
  }
  if (name.starts_with("nvme") || name.starts_with("mmcblk")) {
    return name.find('p') == std::string::npos;
  }
  return !name.empty() &&
         (std::isalpha(static_cast<unsigned char>(name.back())) != 0);
}

// Whole-disk names in /proc/diskstats order, or empty when unreadable.
std::vector<std::string> ListWholeDisksInternal() {
  std::vector<std::string> names;
  std::ifstream diskstats("/proc/diskstats");
  std::string line;
  while (std::getline(diskstats, line)) {
    std::istringstream ss(line);
    std::string major;
    std::string minor;
    std::string name;
    ss >> major >> minor >> name;
    if (IsWholeDisk(name)) {
      names.push_back(name);
    }
  }
  return names;
}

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

int ReadUdisksRotationRate(const std::string& disk) {
  sd_bus* raw_bus = nullptr;
  if (sd_bus_open_system(&raw_bus) < 0) {
    return 0;
  }
  detail::SdBusPtr bus(raw_bus);
  sd_bus_set_method_call_timeout(bus.get(), 1500ULL * 1000ULL);

  const std::string kBlockPath =
      "/org/freedesktop/UDisks2/block_devices/" + disk;
  const auto kDrivePath = detail::SdBusObjectPathProperty(
      bus.get(), kBlockPath, "org.freedesktop.UDisks2.Block", "Drive");
  if (!kDrivePath || kDrivePath->empty()) {
    return 0;
  }
  const auto kRate = detail::SdBusTrivialProperty<std::int32_t>(
      bus.get(), *kDrivePath, "org.freedesktop.UDisks2.Drive", "RotationRate",
      'i');
  if (!kRate || *kRate <= 0) {
    return 0;
  }
  return *kRate;
}

std::string FlashIdToolPath() {
  for (const char* path :
       {"/usr/local/bin/ssd-flash-id", "/usr/bin/ssd-flash-id"}) {
    struct stat st{};
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) ||
        access(path, X_OK) != 0) {
      continue;
    }
    if (geteuid() != 0 && (st.st_uid != 0 || (st.st_mode & S_ISUID) == 0)) {
      continue;
    }
    return path;
  }
  return {};
}

std::string QueryNandFlashType(const std::string& disk,
                               std::string_view standard) {
  if (standard != "NVMe" && standard != "ATA") {
    return {};
  }
  const std::string kTool = FlashIdToolPath();
  if (kTool.empty()) {
    return {};
  }
  std::string device = disk;
  if (standard == "NVMe") {
    device = NvmeControllerForDisk(disk);
    if (device.empty()) {
      return {};
    }
  }
  // Fixed tool path and a sysfs-derived disk name; timeout keeps a stuck
  // controller from holding up the first refresh.
  const std::string kCommand =
      "timeout 3 " + kTool + " /dev/" + device + " 2>/dev/null";
  FILE* pipe = popen(  // NOLINT(bugprone-command-processor,cert-env33-c)
      kCommand.c_str(), "r");
  if (pipe == nullptr) {
    return {};
  }
  std::ostringstream buffer;
  std::array<char, 4096> line{};
  while (std::fgets(line.data(), line.size(), pipe) != nullptr) {
    buffer << line.data();
  }
  pclose(pipe);
  return DiskInfoReader::ParseNandFlashType(buffer.str());
}

std::string ReadNandFlashType(const std::string& disk,
                              std::string_view standard) {
  static std::mutex mutex;
  static std::map<std::string, std::string> cache;
  std::scoped_lock lock(mutex);
  const auto kIt = cache.find(disk);
  if (kIt != cache.end()) {
    return kIt->second;
  }
  std::string type = QueryNandFlashType(disk, standard);
  cache.emplace(disk, type);
  return type;
}

}  // namespace

std::vector<std::string> DiskInfoReader::ListWholeDisks() {
  return ListWholeDisksInternal();
}

std::string_view DiskInfoReader::DiskStandard(std::string_view driver,
                                              std::string_view device_path) {
  if (driver == "nvme" ||
      device_path.find("/nvme/") != std::string_view::npos) {
    return "NVMe";
  }
  if (driver == "ahci" || driver == "ata_piix" ||
      device_path.find("/ata") != std::string_view::npos) {
    return "ATA";
  }
  if (driver == "mmcblk") {
    return "MMC";
  }
  if (driver == "virtio_blk") {
    return "VirtIO";
  }
  if (driver == "sd" || driver == "sr") {
    return "SCSI";
  }
  return "n/a";
}

std::string DiskInfoReader::FormatDiskFeatures(std::string_view transport,
                                               bool trim, bool write_cache,
                                               bool hmb) {
  std::vector<std::string> parts;
  if (!transport.empty()) {
    std::string label(transport);
    for (char& c : label) {
      c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    parts.push_back(std::move(label));
  }
  if (trim) {
    parts.emplace_back("TRIM");
  }
  if (write_cache) {
    parts.emplace_back("WRITE CACHE");
  }
  if (hmb) {
    parts.emplace_back("HMB");
  }
  std::string out;
  for (const std::string& part : parts) {
    if (!out.empty()) {
      out += " · ";
    }
    out += part;
  }
  return out;
}

std::string DiskInfoReader::FormatRotationRate(int rpm) {
  if (rpm <= 0) {
    return {};
  }
  return std::to_string(rpm) + " RPM";
}

std::string DiskInfoReader::ParseNandFlashType(std::string_view output) {
  static constexpr std::array<std::string_view, 5> kTypes = {
      "SLC", "MLC", "TLC", "QLC", "PLC",
  };
  std::size_t pos = 0;
  while (pos < output.size()) {
    const std::size_t kEnd = output.find('\n', pos);
    std::string_view line = output.substr(pos, kEnd == std::string_view::npos
                                                   ? std::string_view::npos
                                                   : kEnd - pos);
    pos = kEnd == std::string_view::npos ? output.size() : kEnd + 1;
    if (!line.starts_with("Bank")) {
      continue;
    }
    while (!line.empty() &&
           std::isspace(static_cast<unsigned char>(line.back())) != 0) {
      line.remove_suffix(1);
    }
    const std::size_t kSpace = line.find_last_of(" \t\r");
    const std::string_view kToken =
        kSpace == std::string_view::npos ? line : line.substr(kSpace + 1);
    for (const std::string_view kType : kTypes) {
      if (kToken == kType) {
        return std::string(kType);
      }
    }
  }
  return {};
}

DiskInfo DiskInfoReader::GetDiskInfo(const std::string& device) {
  DiskInfo info;
  const std::vector<std::string> kDisks = ListWholeDisksInternal();
  std::string disk = TrimStr(device);
  if (disk.empty()) {
    if (kDisks.empty()) {
      return info;
    }
    disk = kDisks.front();
  } else if (std::ranges::find(kDisks, disk) == kDisks.end()) {
    return info;
  }
  info.device = disk;
  const std::string kBase = "/sys/block/" + disk;
  info.rotational = TrimStr(ReadSysfsLine(kBase + "/queue/rotational")) == "1";
  if (info.rotational) {
    info.rotation_rate = ReadUdisksRotationRate(disk);
  }
  const std::string kDevice = kBase + "/device";
  std::error_code ec;
  const std::filesystem::path kReal = std::filesystem::canonical(kDevice, ec);
  const std::string kPath = ec ? kDevice : kReal.string();

  info.serial = TrimStr(ReadSysfsLine(kDevice + "/serial"));
  info.firmware = TrimStr(ReadSysfsLine(kDevice + "/firmware_rev"));
  if (info.firmware.empty()) {
    info.firmware = TrimStr(ReadSysfsLine(kDevice + "/rev"));
  }
  for (const std::string_view kSuffix :
       {std::string_view("/driver"), std::string_view("/device/driver")}) {
    std::string target = kDevice;
    target += kSuffix;
    const std::string kLink = SymlinkTarget(target);
    if (!kLink.empty()) {
      info.driver = PathBase(kLink);
      break;
    }
  }
  const std::string kTransport = TrimStr(ReadSysfsLine(kDevice + "/transport"));
  info.standard = std::string(DiskStandard(info.driver, kPath));

  std::int64_t discard_bytes = 0;
  std::istringstream discard_stream(
      ReadSysfsLine(kBase + "/queue/discard_max_bytes"));
  const bool kTrim = (discard_stream >> discard_bytes) && discard_bytes > 0;
  const std::string kWriteCache =
      TrimStr(ReadSysfsLine(kBase + "/queue/write_cache"));
  const bool kHasWriteCache = !kWriteCache.empty() && kWriteCache != "none";

  bool hmb = false;
  const std::string kHmb = kDevice + "/hmb";
  std::error_code hmb_ec;
  if (std::filesystem::is_regular_file(kHmb, hmb_ec)) {
    const std::string kHmbValue = TrimStr(ReadSysfsLine(kHmb));
    hmb = !kHmbValue.empty() && kHmbValue != "0";
  } else if (std::filesystem::is_directory(kHmb, hmb_ec)) {
    hmb = true;
  }
  info.features = FormatDiskFeatures(kTransport, kTrim, kHasWriteCache, hmb);
  if (!info.rotational) {
    info.nand_type = ReadNandFlashType(disk, info.standard);
  }
  return info;
}

}  // namespace tauriel
