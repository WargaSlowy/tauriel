#ifndef TAURIEL_MONITORING_GPU_GPU_MONITOR_HPP
#define TAURIEL_MONITORING_GPU_GPU_MONITOR_HPP

#include <string>

namespace tauriel {

// GPU sysfs snapshot (amdgpu). available = gpu_busy_percent exists;
// -1 means the sensor file is absent (display "n/a", never fake).
struct GpuInfo {
  bool available = false;
  double util_percent = -1;
  double vram_percent = -1;
  double gtt_percent = -1;
  double temp_c = -1;
  double clock_mhz = -1;
  std::string driver;  // hwmon chip name, "" when unknown
};

class GpuMonitor {
 public:
  // Scans /sys/class/drm/card*/device for gpu_busy_percent (amdgpu).
  static GpuInfo GetGpuInfo();
  // Pure sysfs-content parsers returning -1 for absent/garbage input.
  static double ParseGpuNumber(const std::string& content);
  static double ParseGpuRatio(const std::string& used,
                              const std::string& total);
};

}  // namespace tauriel

#endif  // TAURIEL_MONITORING_GPU_GPU_MONITOR_HPP
