#include "tauriel/monitoring/cpu/cpu_monitor.hpp"

#include <sys/utsname.h>
#include <unistd.h>

#include <cctype>
#include <cstdint>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace tauriel {

CpuMonitor::CpuJiffies CpuMonitor::ParseCpuLine(const std::string& line) {
  std::istringstream ss(line);
  std::string label;
  ss >> label;

  std::uint64_t user = 0;
  std::uint64_t nice = 0;
  std::uint64_t system = 0;
  std::uint64_t idle = 0;
  std::uint64_t iowait = 0;
  std::uint64_t irq = 0;
  std::uint64_t softirq = 0;
  std::uint64_t steal = 0;
  ss >> user >> nice >> system >> idle >> iowait >> irq >> softirq >> steal;

  CpuJiffies current;
  current.idle = idle + iowait;
  current.total = user + nice + system + idle + iowait + irq + softirq + steal;
  return current;
}

double CpuMonitor::GetCpuUsage() {
  std::ifstream stat("/proc/stat");
  std::string line;
  std::getline(stat, line);

  const CpuJiffies kCurrent = ParseCpuLine(line);
  if (previous_.total == 0) {
    // First sample has no baseline; prime instead of reporting a
    // since-boot average as if it were a 1s delta.
    previous_ = kCurrent;
    return 0.0;
  }
  const std::uint64_t kTotalDelta = kCurrent.total - previous_.total;
  const std::uint64_t kIdleDelta = kCurrent.idle - previous_.idle;
  previous_ = kCurrent;

  if (kTotalDelta == 0) {
    return 0.0;
  }
  return 100.0 * static_cast<double>(kTotalDelta - kIdleDelta) /
         static_cast<double>(kTotalDelta);
}

std::vector<double> CpuMonitor::GetPerCoreUsage() {
  std::ifstream stat("/proc/stat");
  std::string line;

  std::vector<CpuJiffies> current;
  while (std::getline(stat, line)) {
    if (line.size() > 3 && line.starts_with("cpu") &&
        (std::isdigit(static_cast<unsigned char>(line[3])) != 0)) {
      current.push_back(ParseCpuLine(line));
    }
  }

  if (previous_cores_.size() != current.size()) {
    // No baseline yet for this core set; prime and report zeros so the
    // heatmap's first column is not a fake since-boot average.
    previous_cores_ = current;
    return std::vector<double>(current.size(), 0.0);
  }

  std::vector<double> out(current.size(), 0.0);
  for (std::size_t i = 0; i < current.size(); ++i) {
    const std::uint64_t kTotalDelta =
        current[i].total - previous_cores_[i].total;
    const std::uint64_t kIdleDelta = current[i].idle - previous_cores_[i].idle;
    if (kTotalDelta > 0) {
      out[i] = 100.0 * static_cast<double>(kTotalDelta - kIdleDelta) /
               static_cast<double>(kTotalDelta);
    }
  }
  previous_cores_ = std::move(current);
  return out;
}

LoadAverage CpuMonitor::GetLoad() {
  std::ifstream loadavg("/proc/loadavg");
  LoadAverage load;
  loadavg >> load.m1 >> load.m5 >> load.m15;
  return load;
}

CpuStaticInfo CpuMonitor::ParseCpuInfo(const std::string& content) {
  CpuStaticInfo info;
  std::istringstream stream(content);
  std::string line;
  while (std::getline(stream, line)) {
    const auto kColon = line.find(':');
    // Some cpuinfo lines end right after the colon ("bugs\t\t:"): there is
    // no value, and substr(kColon + 2) would be out of range.
    if (kColon == std::string::npos || kColon + 2 > line.size()) {
      continue;
    }
    const std::string kValue = line.substr(kColon + 2);
    if ((line.starts_with("model name") || line.starts_with("Hardware") ||
         line.starts_with("Processor")) &&
        info.model.empty()) {
      info.model = kValue;  // ARM boards may lack "model name"
    } else if (line.starts_with("vendor_id") && info.vendor.empty()) {
      info.vendor = kValue;
    } else if (line.starts_with("processor")) {
      ++info.core_count;  // count logical cores
    }
  }
  if (info.vendor.empty()) {
    info.vendor = "unknown";  // ARM: no vendor field, honest placeholder
  }
  return info;
}

CpuStaticInfo CpuMonitor::GetCpuStaticInfo() {
  // Parsed once: /proc/cpuinfo never changes while the process runs.
  static const CpuStaticInfo kInfo = [] {
    std::ifstream cpuinfo("/proc/cpuinfo");
    std::ostringstream buffer;
    buffer << cpuinfo.rdbuf();
    CpuStaticInfo info = ParseCpuInfo(buffer.str());
    struct utsname uname_info{};
    if (uname(&uname_info) == 0) {
      info.architecture = uname_info.machine;
    }
    std::ifstream freq("/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq");
    std::int64_t khz = 0;
    if (freq >> khz && khz > 0) {
      info.max_freq_mhz = khz / 1000;
    }
    return info;
  }();
  return kInfo;
}

std::vector<double> CpuMonitor::GetPerCoreFrequency() {
  std::vector<double> freqs;
  const std::int64_t kCores = sysconf(_SC_NPROCESSORS_ONLN);
  if (kCores <= 0) {
    return freqs;
  }
  for (std::int64_t core = 0; core < kCores; ++core) {
    std::ifstream in("/sys/devices/system/cpu/cpu" + std::to_string(core) +
                     "/cpufreq/scaling_cur_freq");
    std::int64_t khz = 0;
    if (!(in >> khz) || khz <= 0) {
      // One core without cpufreq means the readout is unsupported: report
      // nothing rather than a partial list or fake zeros.
      freqs.clear();
      return freqs;
    }
    freqs.push_back(static_cast<double>(khz) / 1000.0);
  }
  return freqs;
}

ThrottlingInfo CpuMonitor::GetThrottling() {
  ThrottlingInfo info;
  const std::int64_t kCores = sysconf(_SC_NPROCESSORS_ONLN);
  std::uint64_t total = 0;
  bool found = false;
  for (std::int64_t core = 0; core < kCores; ++core) {
    std::ifstream in("/sys/devices/system/cpu/cpu" + std::to_string(core) +
                     "/thermal_throttle/core_throttle_count");
    std::uint64_t count = 0;
    if (in >> count) {
      found = true;
      total += count;
    }
  }
  if (found) {
    info.available = true;
    info.count = total;
  }
  return info;
}

}  // namespace tauriel
