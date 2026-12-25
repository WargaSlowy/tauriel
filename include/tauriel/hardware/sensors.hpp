#ifndef TAURIEL_HARDWARE_SENSORS_HPP
#define TAURIEL_HARDWARE_SENSORS_HPP

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace tauriel {

struct CpuTemperature {
  std::string label;
  double celsius = 0;
};

// One disk hwmon temperature sensor. Only real disk chips (nvme,
// drivetemp) are reported; absent hardware yields an empty vector.
struct DiskTemperature {
  std::string device;
  std::string label;
  double celsius = 0;
};

class SensorReader {
 public:
  static std::vector<CpuTemperature> GetCpuTemperature(
      const std::string& hwmon_root = "/sys/class/hwmon");
  // Disk temperature sensors from /sys/class/hwmon (nvme/drivetemp chips),
  // sorted by device then label. Pure helpers parse chip names and
  // millidegree sysfs readings. hwmon_root exists for fixture tests.
  static bool IsDiskTemperatureChip(std::string_view name);
  static std::optional<double> ParseMillidegreesCelsius(
      const std::string& content);
  static std::vector<DiskTemperature> GetDiskTemperatures(
      const std::string& hwmon_root = "/sys/class/hwmon");
};

}  // namespace tauriel

#endif  // TAURIEL_HARDWARE_SENSORS_HPP
