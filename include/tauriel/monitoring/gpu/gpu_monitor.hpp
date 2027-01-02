#ifndef TAURIEL_MONITORING_GPU_GPU_MONITOR_HPP
#define TAURIEL_MONITORING_GPU_GPU_MONITOR_HPP

#include <cstdint>
#include <string>

namespace tauriel {

// GPU telemetry snapshot. available is true when a real backend supplied
// data; -1 means the value is unavailable (display "n/a", never fake).
struct GpuInfo {
  bool available = false;
  double util_percent = -1;
  double vram_percent = -1;
  double gtt_percent = -1;
  double temp_c = -1;
  double clock_mhz = -1;
  double power_w = -1;
  std::string driver;
  std::string model;
};

// Raw NVIDIA reading returned by a probe before normalization.
struct NvidiaReading {
  std::string model;
  double util_percent = -1;
  std::uint64_t vram_used_bytes = 0;
  std::uint64_t vram_total_bytes = 0;
  double temp_c = -1;
  double clock_mhz = -1;
  double power_mw = -1;
};

class GpuMonitor {
 public:
  using NvidiaProbe = GpuInfo (*)();

  static GpuInfo GetGpuInfo();
  // Scans drm_root for AMD sysfs, NVIDIA NVML, and Intel i915 fallback.
  static GpuInfo GetGpuInfoFrom(const std::string& drm_root,
                                NvidiaProbe nvidia_probe = nullptr);
  // Pure mapper for a raw NVIDIA reading.
  static GpuInfo MapNvidiaReading(const NvidiaReading& reading);
  // Parse the Model: field from /proc/driver/nvidia/gpus/*/information.
  static std::string ParseNvidiaProcModel(const std::string& content);
  // Pure sysfs-content parsers returning -1 for absent/garbage input.
  static double ParseGpuNumber(const std::string& content);
  static double ParseGpuRatio(const std::string& used,
                              const std::string& total);
};

}  // namespace tauriel

#endif  // TAURIEL_MONITORING_GPU_GPU_MONITOR_HPP
