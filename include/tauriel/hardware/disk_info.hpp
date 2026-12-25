#ifndef TAURIEL_HARDWARE_DISK_INFO_HPP
#define TAURIEL_HARDWARE_DISK_INFO_HPP

#include <string>
#include <string_view>
#include <vector>

namespace tauriel {

// Static drive metadata from /sys/block/<disk>/device. Empty fields mean
// the kernel exposes no value; the UI renders them as n/a.
struct DiskInfo {
  std::string device;
  std::string driver;
  std::string serial;
  std::string firmware;
  std::string standard;
  std::string features;
  bool rotational = false;  // queue/rotational says the media spins
  int rotation_rate = 0;    // RPM from UDisks2, 0 when unknown
  std::string nand_type;    // SLC/MLC/TLC/QLC/PLC from optional ssd-flash-id
};

class DiskInfoReader {
 public:
  // Whole disks in /proc/diskstats order (partitions and pseudo devices
  // rejected).
  static std::vector<std::string> ListWholeDisks();
  static DiskInfo GetDiskInfo(const std::string& device = "");
  // Pure helpers classify the interface standard and format capabilities.
  static std::string_view DiskStandard(std::string_view driver,
                                       std::string_view device_path);
  static std::string FormatDiskFeatures(std::string_view transport, bool trim,
                                        bool write_cache, bool hmb);
  static std::string FormatRotationRate(int rpm);
  static std::string ParseNandFlashType(std::string_view flash_id_output);
};

}  // namespace tauriel

#endif  // TAURIEL_HARDWARE_DISK_INFO_HPP
