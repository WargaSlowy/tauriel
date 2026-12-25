#include "tauriel/hardware/sensors.hpp"

#include <dirent.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "tauriel/core/text_utils.hpp"

namespace tauriel {

std::vector<CpuTemperature> SensorReader::GetCpuTemperature(
    const std::string& hwmon_root) {
  std::vector<CpuTemperature> temps;
  DIR* hwmon = opendir(hwmon_root.c_str());
  if (hwmon == nullptr) {
    return temps;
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

  for (const std::string& chip : chips) {
    std::string base = hwmon_root;
    base += '/';
    base += chip;
    DIR* dir = opendir(base.c_str());
    if (dir == nullptr) {
      continue;
    }
    std::vector<std::string> inputs;
    for (dirent* entry = readdir(dir); entry != nullptr; entry = readdir(dir)) {
      const std::string kName = entry->d_name;
      if (kName.starts_with("temp") && kName.ends_with("_input")) {
        inputs.push_back(kName);
      }
    }
    closedir(dir);
    std::ranges::sort(inputs);

    for (const std::string& file : inputs) {
      std::string path = base;
      path += '/';
      path += file;
      const auto kCelsius =
          SensorReader::ParseMillidegreesCelsius(ReadSysfsLine(path));
      if (!kCelsius) {
        continue;
      }
      std::string label = chip;
      std::string label_path = base;
      label_path += '/';
      label_path.append(file, 0, file.size() - 6);
      label_path += "_label";
      std::ifstream label_file(label_path);
      std::string line;
      if (std::getline(label_file, line) && !line.empty()) {
        label = line;
      }
      temps.push_back({.label = label, .celsius = *kCelsius});
    }
  }
  return temps;
}

namespace {

std::string HwmonFilePath(const std::string& base, const std::string& stem,
                          std::string_view suffix) {
  std::string path = base;
  path += '/';
  path += stem;
  path += suffix;
  return path;
}

std::vector<std::string> HwmonTempStems(const std::string& base) {
  std::vector<std::string> stems;
  DIR* dir = opendir(base.c_str());
  if (dir == nullptr) {
    return stems;
  }
  for (dirent* entry = readdir(dir); entry != nullptr; entry = readdir(dir)) {
    const std::string_view kFile = entry->d_name;
    if (kFile.starts_with("temp") && kFile.ends_with("_input")) {
      stems.emplace_back(kFile.substr(0, kFile.size() - 6));
    }
  }
  closedir(dir);
  std::ranges::sort(stems);
  return stems;
}

std::optional<std::pair<std::string, double>> ReadHwmonTemp(
    const std::string& base, const std::vector<std::string>& stems) {
  const auto kRead = [&](const std::string& stem) {
    return SensorReader::ParseMillidegreesCelsius(
        ReadSysfsLine(HwmonFilePath(base, stem, "_input")));
  };
  if (std::ranges::find(stems, "temp1") != stems.end()) {
    if (const auto kTemp = kRead("temp1")) {
      return std::pair{"temp1", *kTemp};
    }
  }
  for (const std::string& stem : stems) {
    if (const auto kTemp = kRead(stem)) {
      return std::pair{stem, *kTemp};
    }
  }
  return std::nullopt;
}

std::string HwmonDevice(const std::string& base, const std::string& chip) {
  std::error_code ec;
  const std::filesystem::path kDevice =
      std::filesystem::canonical(base + "/device", ec);
  const std::string kName = ec ? std::string() : kDevice.filename().string();
  return kName.empty() ? chip : kName;
}

std::optional<DiskTemperature> ReadDiskTemperatureChip(
    const std::string& chip, const std::string& hwmon_root) {
  std::string base = hwmon_root;
  base += '/';
  base += chip;
  const std::string kChipName = TrimStr(ReadSysfsLine(base + "/name"));
  if (!SensorReader::IsDiskTemperatureChip(kChipName)) {
    return std::nullopt;
  }
  const auto kTemp = ReadHwmonTemp(base, HwmonTempStems(base));
  if (!kTemp.has_value()) {
    return std::nullopt;
  }
  std::string label =
      TrimStr(ReadSysfsLine(HwmonFilePath(base, kTemp->first, "_label")));
  if (label.empty()) {
    label = kChipName;
  }
  return DiskTemperature{
      .device = HwmonDevice(base, chip),
      .label = std::move(label),
      .celsius = kTemp->second,
  };
}

std::vector<std::string> DiskHwmonChips(const std::string& hwmon_root) {
  std::vector<std::string> chips;
  DIR* root = opendir(hwmon_root.c_str());
  if (root == nullptr) {
    return chips;
  }
  for (dirent* entry = readdir(root); entry != nullptr; entry = readdir(root)) {
    const std::string_view kName = entry->d_name;
    if (kName.starts_with("hwmon")) {
      chips.emplace_back(kName);
    }
  }
  closedir(root);
  std::ranges::sort(chips);
  return chips;
}

}  // namespace

bool SensorReader::IsDiskTemperatureChip(std::string_view name) {
  return name == "nvme" || name == "drivetemp";
}

std::optional<double> SensorReader::ParseMillidegreesCelsius(
    const std::string& content) {
  std::istringstream stream(content);
  double milli = 0;
  if (!(stream >> milli)) {
    return std::nullopt;
  }
  const double kCelsius = milli / 1000.0;
  // Some hwmon drivers report absolute zero (-273.15 C) when no sensor is
  // available; reject it and any other non-physical reading.
  if (!std::isfinite(kCelsius) || kCelsius <= -273.15) {
    return std::nullopt;
  }
  return kCelsius;
}

std::vector<DiskTemperature> SensorReader::GetDiskTemperatures(
    const std::string& hwmon_root) {
  std::vector<DiskTemperature> temps;
  for (const std::string& chip : DiskHwmonChips(hwmon_root)) {
    if (auto entry = ReadDiskTemperatureChip(chip, hwmon_root)) {
      temps.push_back(std::move(*entry));
    }
  }
  std::ranges::sort(temps,
                    [](const DiskTemperature& a, const DiskTemperature& b) {
                      if (a.device != b.device) {
                        return a.device < b.device;
                      }
                      if (a.label != b.label) {
                        return a.label < b.label;
                      }
                      return a.celsius < b.celsius;
                    });
  return temps;
}

}  // namespace tauriel
