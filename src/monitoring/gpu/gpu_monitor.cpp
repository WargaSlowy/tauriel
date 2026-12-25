#include "tauriel/monitoring/gpu/gpu_monitor.hpp"

#include <dirent.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "tauriel/core/text_utils.hpp"

namespace tauriel {

namespace {

std::string FindGpuDevice() {
  DIR* drm = opendir("/sys/class/drm");
  if (drm == nullptr) {
    return {};
  }
  std::vector<std::string> cards;
  for (dirent* entry = readdir(drm); entry != nullptr; entry = readdir(drm)) {
    const std::string kName = entry->d_name;
    // card0/card1/... but not card1-DP-1 connector entries.
    if (kName.starts_with("card") && kName.size() > 4 &&
        std::ranges::all_of(kName.substr(4), [](char c) {
          return std::isdigit(static_cast<unsigned char>(c)) != 0;
        })) {
      cards.push_back(kName);
    }
  }
  closedir(drm);
  std::ranges::sort(cards);
  for (const std::string& card : cards) {
    std::ifstream probe("/sys/class/drm/" + card + "/device/gpu_busy_percent");
    if (probe) {
      return "/sys/class/drm/" + card + "/device";
    }
  }
  return {};
}

// Driver name + edge temp + sclk clock from the device's hwmon chip.
void FillHwmonSensors(tauriel::GpuInfo& info, const std::string& device) {
  DIR* hwmon = opendir((device + "/hwmon").c_str());
  if (hwmon == nullptr) {
    return;
  }
  std::vector<std::string> chips;
  for (dirent* entry = readdir(hwmon); entry != nullptr;
       entry = readdir(hwmon)) {
    if (entry->d_name[0] != '.') {
      chips.emplace_back(entry->d_name);
    }
  }
  closedir(hwmon);
  std::ranges::sort(chips);
  if (chips.empty()) {
    return;
  }
  const std::string kBase = device + "/hwmon/" + chips.front();
  info.driver = ReadSysfsLine(kBase + "/name");
  const double kMilliDeg =
      GpuMonitor::ParseGpuNumber(ReadSysfsLine(kBase + "/temp1_input"));
  if (kMilliDeg >= 0) {
    info.temp_c = kMilliDeg / 1000.0;
  }
  const double kHertz =
      GpuMonitor::ParseGpuNumber(ReadSysfsLine(kBase + "/freq1_input"));
  if (kHertz >= 0) {
    info.clock_mhz = kHertz / 1000000.0;
  }
}

}  // namespace

double GpuMonitor::ParseGpuNumber(const std::string& content) {
  std::istringstream stream(content);
  double value = 0;
  if (!(stream >> value)) {
    return -1;  // absent or garbage sysfs content = n/a
  }
  return value;
}

double GpuMonitor::ParseGpuRatio(const std::string& used,
                                 const std::string& total) {
  const double kUsed = ParseGpuNumber(used);
  const double kTotal = ParseGpuNumber(total);
  if (kUsed < 0 || kTotal <= 0) {
    return -1;
  }
  return std::clamp(100.0 * kUsed / kTotal, 0.0, 100.0);
}

GpuInfo GpuMonitor::GetGpuInfo() {
  GpuInfo info;
  const std::string kDevice = FindGpuDevice();
  if (kDevice.empty()) {
    return info;  // e.g. Intel iGPU: available stays false, all n/a
  }

  info.util_percent =
      ParseGpuNumber(ReadSysfsLine(kDevice + "/gpu_busy_percent"));
  if (info.util_percent < 0) {
    return GpuInfo{};  // probe opened but content unreadable: report absent
  }
  info.available = true;
  info.util_percent = std::clamp(info.util_percent, 0.0, 100.0);
  info.vram_percent =
      ParseGpuRatio(ReadSysfsLine(kDevice + "/mem_info_vram_used"),
                    ReadSysfsLine(kDevice + "/mem_info_vram_total"));
  info.gtt_percent =
      ParseGpuRatio(ReadSysfsLine(kDevice + "/mem_info_gtt_used"),
                    ReadSysfsLine(kDevice + "/mem_info_gtt_total"));
  FillHwmonSensors(info, kDevice);
  return info;
}

}  // namespace tauriel
