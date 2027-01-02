#include "tauriel/monitoring/cpu/cpu_monitor.hpp"

#include <dirent.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <chrono>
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

namespace {

std::string ReadTextFileTrimmed(const std::string& path) {
  std::ifstream in(path);
  if (!in) {
    return {};
  }
  std::string content;
  std::getline(in, content);
  // trim whitespace/newline
  const auto kBegin = content.find_first_not_of(" \t\r\n");
  if (kBegin == std::string::npos) {
    return {};
  }
  const auto kEnd = content.find_last_not_of(" \t\r\n");
  return content.substr(kBegin, kEnd - kBegin + 1);
}

bool ReadUint64File(const std::string& path, std::uint64_t* out) {
  std::ifstream in(path);
  if (!in) {
    return false;
  }
  std::uint64_t value = 0;
  if (!(in >> value)) {
    return false;
  }
  *out = value;
  return true;
}

}  // namespace

std::string CpuMonitor::FindRaplPackageEnergyPath(
    const std::string& powercap_root) {
  DIR* dir = opendir(powercap_root.c_str());
  if (dir == nullptr) {
    return {};
  }
  struct Candidate {
    std::string name;
    std::string energy_path;
    std::string range_path;
  };
  std::vector<Candidate> candidates;
  for (dirent* entry = readdir(dir); entry != nullptr; entry = readdir(dir)) {
    const std::string kName = entry->d_name;
    if (kName == "." || kName == "..") {
      continue;
    }
    // RAPL domains are typically intel-rapl:N (package) and intel-rapl:N:M
    // (subzone).
    if (!kName.starts_with("intel-rapl")) {
      continue;
    }
    std::string base = powercap_root;
    base += '/';
    base += kName;
    const std::string kDomainName = ReadTextFileTrimmed(base + "/name");
    // Only accept real package domains (e.g. "package-0"). Core/subzone
    // domains must not be reported as package power.
    if (!kDomainName.starts_with("package")) {
      continue;
    }
    const std::string kEnergyPath = base + "/energy_uj";
    std::ifstream probe(kEnergyPath);
    if (!probe) {
      continue;
    }
    Candidate c;
    c.name = kDomainName;
    c.energy_path = kEnergyPath;
    c.range_path = base + "/max_energy_range_uj";
    candidates.push_back(std::move(c));
  }
  closedir(dir);

  std::ranges::sort(candidates, [](const Candidate& a, const Candidate& b) {
    return a.energy_path < b.energy_path;
  });
  if (candidates.empty()) {
    return {};
  }
  return candidates.front().energy_path;
}

double CpuMonitor::ComputePowerWatts(std::uint64_t prev_energy_uj,
                                     std::uint64_t cur_energy_uj,
                                     double delta_seconds,
                                     std::uint64_t max_energy_range_uj) {
  if (delta_seconds <= 0.0) {
    return -1.0;
  }
  std::uint64_t delta_uj = 0;
  if (cur_energy_uj >= prev_energy_uj) {
    delta_uj = cur_energy_uj - prev_energy_uj;
  } else if (max_energy_range_uj > prev_energy_uj) {
    // Counter wrapped.
    delta_uj = (max_energy_range_uj - prev_energy_uj) + cur_energy_uj;
  } else {
    return -1.0;
  }
  const double kWatts =
      static_cast<double>(delta_uj) / delta_seconds / 1000000.0;
  if (kWatts < 0.0) {
    return -1.0;
  }
  return kWatts;
}

double CpuMonitor::GetPackagePowerWatts(const std::string& powercap_root) {
  if (!rapl_path_resolved_ || rapl_energy_path_.empty() ||
      !rapl_energy_path_.starts_with(powercap_root)) {
    rapl_energy_path_ = FindRaplPackageEnergyPath(powercap_root);
    rapl_path_resolved_ = true;
    has_energy_baseline_ = false;
    rapl_max_energy_range_uj_ = 0;
    if (!rapl_energy_path_.empty()) {
      // max range sits next to energy_uj
      const std::string kBase =
          rapl_energy_path_.substr(0, rapl_energy_path_.find_last_of('/'));
      ReadUint64File(kBase + "/max_energy_range_uj",
                     &rapl_max_energy_range_uj_);
    }
  }

  if (rapl_energy_path_.empty()) {
    return -1.0;
  }

  std::uint64_t energy_uj = 0;
  if (!ReadUint64File(rapl_energy_path_, &energy_uj)) {
    return -1.0;
  }
  const auto kNow = std::chrono::steady_clock::now();
  if (!has_energy_baseline_) {
    previous_energy_uj_ = energy_uj;
    previous_energy_time_ = kNow;
    has_energy_baseline_ = true;
    return -1.0;
  }

  const std::chrono::duration<double> kDelta = kNow - previous_energy_time_;
  const double kWatts =
      ComputePowerWatts(previous_energy_uj_, energy_uj, kDelta.count(),
                        rapl_max_energy_range_uj_);
  previous_energy_uj_ = energy_uj;
  previous_energy_time_ = kNow;
  return kWatts;
}

}  // namespace tauriel
