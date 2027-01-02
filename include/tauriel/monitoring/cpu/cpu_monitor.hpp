#ifndef TAURIEL_MONITORING_CPU_CPU_MONITOR_HPP
#define TAURIEL_MONITORING_CPU_CPU_MONITOR_HPP

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace tauriel {

struct LoadAverage {
  double m1 = 0;
  double m5 = 0;
  double m15 = 0;
};

struct CpuStaticInfo {
  std::string model;
  std::string vendor;
  std::string architecture;
  std::int64_t max_freq_mhz = 0;  // 0 when cpufreq is unavailable
  std::int64_t core_count = 0;    // 0 when /proc/cpuinfo is unreadable
};

struct ThrottlingInfo {
  bool available = false;
  std::uint64_t count = 0;
};

class CpuMonitor {
 public:
  double GetCpuUsage();
  std::vector<double> GetPerCoreUsage();
  static LoadAverage GetLoad();

  // Static info caches after the first parse; sensors return
  // empty/unavailable (never fake numbers) when the hardware exposes no
  // hwmon/cpufreq/thermal_throttle.
  static CpuStaticInfo GetCpuStaticInfo();
  // Pure cpuinfo text parser: model/vendor only, skips lines whose colon
  // ends the line (no value), vendor falls back to "unknown".
  static CpuStaticInfo ParseCpuInfo(const std::string& content);
  static std::vector<double> GetPerCoreFrequency();
  static ThrottlingInfo GetThrottling();

  // Package CPU power from RAPL energy_uj delta sampling. Returns -1 when
  // unavailable (no readable RAPL package domain, first sample, or bad data).
  double GetPackagePowerWatts(
      const std::string& powercap_root = "/sys/class/powercap");
  // Finds a package RAPL energy_uj file (prefers name "package-0").
  static std::string FindRaplPackageEnergyPath(
      const std::string& powercap_root = "/sys/class/powercap");
  // Pure watts computation from two energy samples; handles counter wrap.
  static double ComputePowerWatts(std::uint64_t prev_energy_uj,
                                  std::uint64_t cur_energy_uj,
                                  double delta_seconds,
                                  std::uint64_t max_energy_range_uj = 0);

 private:
  struct CpuJiffies {
    std::uint64_t total = 0;
    std::uint64_t idle = 0;
  };

  static CpuJiffies ParseCpuLine(const std::string& line);

  CpuJiffies previous_{};
  std::vector<CpuJiffies> previous_cores_;

  // RAPL package power sampling state.
  bool rapl_path_resolved_ = false;
  std::string rapl_energy_path_;
  std::uint64_t rapl_max_energy_range_uj_ = 0;
  bool has_energy_baseline_ = false;
  std::uint64_t previous_energy_uj_ = 0;
  std::chrono::steady_clock::time_point previous_energy_time_;
};

}  // namespace tauriel

#endif  // TAURIEL_MONITORING_CPU_CPU_MONITOR_HPP
