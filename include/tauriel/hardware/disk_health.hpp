#ifndef TAURIEL_HARDWARE_DISK_HEALTH_HPP
#define TAURIEL_HARDWARE_DISK_HEALTH_HPP

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace tauriel {

// SMART/health summary for NVMe or ATA drives. kind is "nvme" or "ata"
// when available; available is false when SMART cannot be read (missing
// support, permission, or non-SMART disk) and the UI then shows n/a.
struct DiskHealth {
  bool available = false;
  std::string kind;  // "nvme" | "ata"
  std::string status = "n/a";
  int temperature_c = 0;
  int available_spare = 0;
  int spare_threshold = 0;
  int percent_used = 0;  // NVMe Percentage Used or ATA wear indicator
  bool wear_available = false;
  std::uint64_t power_on_hours = 0;
  std::uint64_t media_errors = 0;  // NVMe media errors or ATA bad sectors
  std::uint64_t crc_errors = 0;
  bool crc_available = false;
};

class DiskHealthReader {
 public:
  static DiskHealth GetDiskHealth(const std::string& device = "");
  // Pure parser for a 512-byte NVMe SMART/health log page.
  static DiskHealth ParseNvmeSmartLog(std::string_view log);
  // Pure mapping from UDisks2 NVMe.Controller properties. Warnings are the
  // SmartCriticalWarning strings ("spare", "degraded", ...).
  static DiskHealth ParseUdisksSmart(const std::vector<std::string>& warnings,
                                     int temperature_kelvin,
                                     int available_spare, int spare_threshold,
                                     int percent_used,
                                     std::uint64_t power_on_hours,
                                     std::uint64_t media_errors);
  // Pure mapping from UDisks2 Drive.Ata SMART properties. Unsupported
  // drives or a zero SmartUpdated timestamp stay unavailable. wear_used is
  // the percentage consumed derived from a SMART wear attribute, or -1
  // when the drive does not report one; crc_errors is the raw UDMA CRC
  // error count when crc_available is set.
  static DiskHealth ParseUdisksAtaSmart(
      bool smart_supported, std::uint64_t smart_updated, bool smart_failing,
      int attributes_failing, std::int64_t bad_sectors,
      double temperature_kelvin, std::uint64_t power_on_seconds,
      int wear_used = -1, std::uint64_t crc_errors = 0,
      bool crc_available = false);
  // Maps an ATA SMART attribute normalized value (100 = new) to percent
  // used, or nullopt for attributes that are not wear indicators or have
  // an out-of-range value.
  static std::optional<int> ParseAtaWearPercentUsed(std::string_view name,
                                                    int id,
                                                    int normalized_value);
  // Maps UDMA CRC error count (attribute 199) raw value, or nullopt when
  // the attribute is not a CRC counter or the raw value is invalid.
  static std::optional<std::uint64_t> ParseAtaCrcErrorCount(
      std::string_view name, int id, std::int64_t raw_value);
};

}  // namespace tauriel

#endif  // TAURIEL_HARDWARE_DISK_HEALTH_HPP
