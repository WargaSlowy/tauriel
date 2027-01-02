#include "tauriel/monitoring/power/power_monitor.hpp"

#include <dirent.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <locale>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "tauriel/core/text_utils.hpp"

namespace tauriel {

namespace {

constexpr double kMicroScale = 1'000'000.0;
constexpr double kSecondsPerHour = 3600.0;
constexpr const char* kDefaultPowerSupplyRoot = "/sys/class/power_supply";
constexpr const char* kPowerSupplyEnvVar = "TAURIEL_POWER_SUPPLY_PATH";

[[nodiscard]] std::string JoinPath(const std::string& base,
                                   const std::string& child) {
  if (!base.empty() && base.back() == '/') {
    return base + child;
  }
  return base + "/" + child;
}

[[nodiscard]] std::string ReadTextFile(const std::string& path) {
  std::ifstream in(path);
  if (!in) {
    return {};
  }
  std::ostringstream buffer;
  buffer << in.rdbuf();
  return buffer.str();
}

[[nodiscard]] double ParseScaledValue(std::string_view content,
                                      double divisor) {
  const double kParsed = PowerMonitor::ParseNumber(content);
  return kParsed >= 0.0 ? kParsed / divisor : -1.0;
}

[[nodiscard]] std::string FormatFixed(double value, int precision,
                                      const char* unit) {
  if (!std::isfinite(value) || value < 0.0) {
    return "n/a";
  }
  if (value == 0.0) {
    value = 0.0;
  }
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << std::fixed << std::setprecision(precision) << value << unit;
  return out.str();
}

struct ValueAccumulator {
  double sum = 0.0;
  int count = 0;

  void Add(double value) {
    if (value >= 0.0) {
      sum += value;
      ++count;
    }
  }

  [[nodiscard]] double SumOrMissing() const { return count > 0 ? sum : -1.0; }

  [[nodiscard]] double MeanOrMissing() const {
    return count > 0 ? sum / static_cast<double>(count) : -1.0;
  }
};

struct BatteryRaw {
  std::string capacity;
  std::string status;
  std::string power_now;
  std::string voltage_now;
  std::string current_now;
  std::string energy_now;
  std::string energy_full;
  std::string charge_now;
  std::string charge_full;
  std::string time_to_empty;
  std::string time_to_full;
  std::string manufacturer;
  std::string model;
  std::string technology;
};

[[nodiscard]] BatteryRaw ReadBatteryRaw(const std::string& entry_path) {
  auto read = [&](const char* file) {
    return ReadTextFile(JoinPath(entry_path, file));
  };
  BatteryRaw raw;
  raw.capacity = read("capacity");
  raw.status = read("status");
  raw.power_now = read("power_now");
  raw.voltage_now = read("voltage_now");
  raw.current_now = read("current_now");
  raw.energy_now = read("energy_now");
  raw.energy_full = read("energy_full");
  raw.charge_now = read("charge_now");
  raw.charge_full = read("charge_full");
  raw.time_to_empty = read("time_to_empty_now");
  raw.time_to_full = read("time_to_full_now");
  raw.manufacturer = read("manufacturer");
  raw.model = read("model_name");
  raw.technology = read("technology");
  return raw;
}

[[nodiscard]] double EnergyWh(double energy_uh, double charge_uah,
                              double voltage_v) {
  if (energy_uh >= 0.0) {
    return energy_uh / kMicroScale;
  }
  if (charge_uah >= 0.0 && voltage_v >= 0.0) {
    return (charge_uah / kMicroScale) * voltage_v;
  }
  return -1.0;
}

[[nodiscard]] double DeriveCapacity(const BatteryRaw& raw, double energy_now_uh,
                                    double energy_full_uh,
                                    double charge_now_uah,
                                    double charge_full_uah) {
  const int kParsedCapacity = PowerMonitor::ParseCapacity(raw.capacity);
  if (kParsedCapacity >= 0) {
    return static_cast<double>(kParsedCapacity);
  }
  double derived_percent = -1.0;
  if (energy_now_uh >= 0.0 && energy_full_uh > 0.0) {
    derived_percent = 100.0 * energy_now_uh / energy_full_uh;
  } else if (charge_now_uah >= 0.0 && charge_full_uah > 0.0) {
    derived_percent = 100.0 * charge_now_uah / charge_full_uah;
  }
  if (derived_percent < 0.0) {
    return -1.0;
  }
  return std::clamp(derived_percent, 0.0, 100.0);
}

[[nodiscard]] double DeriveTimeRemaining(
    PowerStatus status, double time_to_empty_s, double time_to_full_s,
    double energy_now_wh, double energy_full_wh, double power_w) {
  if (status == PowerStatus::kDischarging) {
    if (time_to_empty_s > 0.0) {
      return time_to_empty_s / kSecondsPerHour;
    }
    if (energy_now_wh > 0.0 && power_w > 0.0) {
      return energy_now_wh / power_w;
    }
  } else if (status == PowerStatus::kCharging) {
    if (time_to_full_s > 0.0) {
      return time_to_full_s / kSecondsPerHour;
    }
    if (energy_full_wh > energy_now_wh && energy_now_wh >= 0.0 &&
        power_w > 0.0) {
      return (energy_full_wh - energy_now_wh) / power_w;
    }
  }
  return -1.0;
}

[[nodiscard]] std::optional<BatteryInfo> ReadBatteryEntry(
    const std::string& entry_path, const std::string& name) {
  const std::string kScope = LowerStr(
      PowerMonitor::ParseString(ReadTextFile(JoinPath(entry_path, "scope"))));
  if (kScope == "device") {
    return std::nullopt;
  }
  const std::string kPresent =
      PowerMonitor::ParseString(ReadTextFile(JoinPath(entry_path, "present")));
  if (kPresent == "0") {
    return std::nullopt;
  }

  const BatteryRaw kRaw = ReadBatteryRaw(entry_path);
  const double kEnergyNowUh = PowerMonitor::ParseNumber(kRaw.energy_now);
  const double kEnergyFullUh = PowerMonitor::ParseNumber(kRaw.energy_full);
  const double kChargeNowUah = PowerMonitor::ParseNumber(kRaw.charge_now);
  const double kChargeFullUah = PowerMonitor::ParseNumber(kRaw.charge_full);
  const double kPowerNowUw = PowerMonitor::ParseNumber(kRaw.power_now);
  const double kVoltageUv = PowerMonitor::ParseNumber(kRaw.voltage_now);
  const double kCurrentUa = PowerMonitor::ParseNumber(kRaw.current_now);
  const double kTimeToEmptyS = PowerMonitor::ParseNumber(kRaw.time_to_empty);
  const double kTimeToFullS = PowerMonitor::ParseNumber(kRaw.time_to_full);

  const double kVoltageV = kVoltageUv >= 0.0 ? kVoltageUv / kMicroScale : -1.0;
  const double kCurrentA = kCurrentUa >= 0.0 ? kCurrentUa / kMicroScale : -1.0;
  double power_w = kPowerNowUw >= 0.0 ? kPowerNowUw / kMicroScale : -1.0;
  if (power_w < 0.0 && kCurrentA >= 0.0 && kVoltageV >= 0.0) {
    power_w = kCurrentA * kVoltageV;
  }

  const double kEnergyNowWh = EnergyWh(kEnergyNowUh, kChargeNowUah, kVoltageV);
  const double kEnergyFullWh =
      EnergyWh(kEnergyFullUh, kChargeFullUah, kVoltageV);
  const PowerStatus kStatus = PowerMonitor::ParseStatus(kRaw.status);

  BatteryInfo battery;
  battery.name = name;
  battery.capacity_percent = DeriveCapacity(kRaw, kEnergyNowUh, kEnergyFullUh,
                                            kChargeNowUah, kChargeFullUah);
  battery.status = kStatus;
  battery.power_w = power_w;
  battery.voltage_v = kVoltageV;
  battery.current_a = kCurrentA;
  battery.energy_now_wh = kEnergyNowWh;
  battery.energy_full_wh = kEnergyFullWh;
  battery.time_remaining_hours =
      DeriveTimeRemaining(kStatus, kTimeToEmptyS, kTimeToFullS, kEnergyNowWh,
                          kEnergyFullWh, power_w);
  battery.manufacturer = PowerMonitor::ParseString(kRaw.manufacturer);
  battery.model = PowerMonitor::ParseString(kRaw.model);
  battery.technology = PowerMonitor::ParseString(kRaw.technology);
  return battery;
}

struct DcSelection {
  bool has_candidate = false;
  bool selected_online = false;
  bool selected_has_metrics = false;
  bool selected_is_usb = false;
  DcInputInfo info;

  void Consider(const std::string& entry_path, const std::string& name,
                bool is_usb) {
    if (is_usb) {
      const std::string kScope = LowerStr(PowerMonitor::ParseString(
          ReadTextFile(JoinPath(entry_path, "scope"))));
      if (kScope == "device") {
        return;
      }
    }
    info.available = true;
    const std::string kOnlineValue = LowerStr(PowerMonitor::ParseString(
        ReadTextFile(JoinPath(entry_path, "online"))));
    const bool kIsOnline = kOnlineValue == "1" || kOnlineValue == "true";
    if (kIsOnline) {
      info.online = true;
    }
    double voltage_v = ParseScaledValue(
        ReadTextFile(JoinPath(entry_path, "voltage_now")), kMicroScale);
    double current_a = ParseScaledValue(
        ReadTextFile(JoinPath(entry_path, "current_now")), kMicroScale);
    double power_w = ParseScaledValue(
        ReadTextFile(JoinPath(entry_path, "power_now")), kMicroScale);
    if (is_usb && !kIsOnline) {
      // Offline USB supplies often keep stale source-role values (for example
      // UCSI current capability with 0 V). Do not report those as measured DC
      // input metrics.
      voltage_v = -1.0;
      current_a = -1.0;
      power_w = -1.0;
    }
    const bool kHasMetrics =
        voltage_v >= 0.0 || current_a >= 0.0 || power_w >= 0.0;

    bool prefer = false;
    if (!has_candidate) {
      prefer = true;
    } else if (kIsOnline != selected_online) {
      prefer = kIsOnline;
    } else if (kHasMetrics != selected_has_metrics) {
      prefer = kHasMetrics;
    } else if (is_usb != selected_is_usb) {
      prefer = !is_usb;
    }
    if (!prefer) {
      return;
    }
    has_candidate = true;
    selected_online = kIsOnline;
    selected_has_metrics = kHasMetrics;
    selected_is_usb = is_usb;
    info.voltage_v = voltage_v;
    info.current_a = current_a;
    info.power_w = power_w;
    info.name = name;
  }
};

[[nodiscard]] PowerStatus AggregateStatus(
    const std::vector<BatteryInfo>& batteries) {
  bool all_full = !batteries.empty();
  bool any_charging = false;
  bool any_discharging = false;
  bool any_not_charging = false;
  for (const BatteryInfo& battery : batteries) {
    if (battery.status != PowerStatus::kFull) {
      all_full = false;
    }
    if (battery.status == PowerStatus::kCharging) {
      any_charging = true;
    } else if (battery.status == PowerStatus::kDischarging) {
      any_discharging = true;
    } else if (battery.status == PowerStatus::kNotCharging) {
      any_not_charging = true;
    }
  }
  if (all_full) {
    return PowerStatus::kFull;
  }
  if (any_charging) {
    return PowerStatus::kCharging;
  }
  if (any_discharging) {
    return PowerStatus::kDischarging;
  }
  if (any_not_charging) {
    return PowerStatus::kNotCharging;
  }
  return PowerStatus::kUnknown;
}

void AggregateBatteries(const std::vector<BatteryInfo>& batteries,
                        PowerSnapshot& snapshot) {
  ValueAccumulator capacity_acc;
  ValueAccumulator power_acc;
  ValueAccumulator voltage_acc;
  ValueAccumulator current_acc;
  ValueAccumulator energy_now_acc;
  ValueAccumulator energy_full_acc;
  ValueAccumulator time_acc;
  for (const BatteryInfo& battery : batteries) {
    capacity_acc.Add(battery.capacity_percent);
    power_acc.Add(battery.power_w);
    voltage_acc.Add(battery.voltage_v);
    current_acc.Add(battery.current_a);
    energy_now_acc.Add(battery.energy_now_wh);
    energy_full_acc.Add(battery.energy_full_wh);
    time_acc.Add(battery.time_remaining_hours);
  }
  snapshot.battery_percent = capacity_acc.MeanOrMissing();
  snapshot.battery_power_w = power_acc.SumOrMissing();
  snapshot.battery_voltage_v = voltage_acc.MeanOrMissing();
  snapshot.battery_current_a = current_acc.SumOrMissing();
  snapshot.battery_energy_now_wh = energy_now_acc.SumOrMissing();
  snapshot.battery_energy_full_wh = energy_full_acc.SumOrMissing();
  snapshot.battery_time_remaining_hours = time_acc.MeanOrMissing();
  snapshot.battery_status = AggregateStatus(batteries);
}

[[nodiscard]] std::vector<std::string> ListPowerSupplyEntries(
    const std::string& root) {
  DIR* dir = opendir(root.c_str());
  if (dir == nullptr) {
    return {};
  }
  std::vector<std::string> entry_names;
  while (const dirent* entry = readdir(dir)) {
    const std::string kName(entry->d_name);
    if (kName == "." || kName == ".." || kName.empty()) {
      continue;
    }
    if (kName.find('/') != std::string::npos ||
        kName.find('\\') != std::string::npos) {
      continue;
    }
    entry_names.push_back(kName);
  }
  closedir(dir);
  std::ranges::sort(entry_names);
  return entry_names;
}

}  // namespace

PowerSnapshot PowerMonitor::GetPowerInfo() {
  const char* env_root = std::getenv(kPowerSupplyEnvVar);
  if (env_root != nullptr && env_root[0] != '\0') {
    return GetPowerInfoFrom(std::string(env_root));
  }
  return GetPowerInfoFrom(kDefaultPowerSupplyRoot);
}

PowerSnapshot PowerMonitor::GetPowerInfoFrom(
    const std::string& power_supply_root) {
  PowerSnapshot snapshot;
  std::vector<BatteryInfo> batteries;
  DcSelection dc_selection;

  for (const std::string& name : ListPowerSupplyEntries(power_supply_root)) {
    const std::string kEntryPath = JoinPath(power_supply_root, name);
    const std::string kEntryType = LowerStr(
        PowerMonitor::ParseString(ReadTextFile(JoinPath(kEntryPath, "type"))));
    if (kEntryType == "battery") {
      std::optional<BatteryInfo> battery = ReadBatteryEntry(kEntryPath, name);
      if (battery.has_value()) {
        batteries.push_back(std::move(*battery));
      }
    } else if (kEntryType == "mains" || kEntryType == "usb") {
      dc_selection.Consider(kEntryPath, name, kEntryType == "usb");
    }
  }

  snapshot.batteries = std::move(batteries);
  snapshot.dc_input = dc_selection.info;
  snapshot.battery_available = !snapshot.batteries.empty();
  AggregateBatteries(snapshot.batteries, snapshot);
  return snapshot;
}

double PowerMonitor::ParseNumber(std::string_view content) {
  const std::string kTrimmed = TrimStr(std::string(content));
  if (kTrimmed.empty()) {
    return -1.0;
  }
  for (char c : kTrimmed) {
    const bool kAllowed = (c >= '0' && c <= '9') || c == '.' || c == '+' ||
                          c == '-' || c == 'e' || c == 'E';
    if (!kAllowed) {
      return -1.0;
    }
  }
  char* end_ptr = nullptr;
  const double kValue = std::strtod(kTrimmed.c_str(), &end_ptr);
  if (end_ptr == kTrimmed.c_str() || *end_ptr != '\0') {
    return -1.0;
  }
  if (!std::isfinite(kValue) || kValue < 0.0) {
    return -1.0;
  }
  return kValue;
}

int PowerMonitor::ParseCapacity(std::string_view content) {
  const std::string kTrimmed = TrimStr(std::string(content));
  if (kTrimmed.empty()) {
    return -1;
  }
  int value = 0;
  for (char c : kTrimmed) {
    if (c < '0' || c > '9') {
      return -1;
    }
    value = (value * 10) + (c - '0');
    if (value > 100) {
      return -1;
    }
  }
  return value;
}

PowerStatus PowerMonitor::ParseStatus(std::string_view content) {
  const std::string kValue = LowerStr(TrimStr(std::string(content)));
  if (kValue == "charging") {
    return PowerStatus::kCharging;
  }
  if (kValue == "discharging") {
    return PowerStatus::kDischarging;
  }
  if (kValue == "full") {
    return PowerStatus::kFull;
  }
  if (kValue == "not charging" || kValue == "not-charging") {
    return PowerStatus::kNotCharging;
  }
  return PowerStatus::kUnknown;
}

std::string PowerMonitor::ParseString(std::string_view content) {
  return TrimStr(std::string(content));
}

std::string_view PowerMonitor::StatusKey(PowerStatus status) {
  switch (status) {
    case PowerStatus::kCharging:
      return "charging";
    case PowerStatus::kDischarging:
      return "discharging";
    case PowerStatus::kFull:
      return "full";
    case PowerStatus::kNotCharging:
      return "not-charging";
    case PowerStatus::kUnknown:
      return "unknown";
  }
  return "unknown";
}

std::string PowerMonitor::FormatWatts(double value) {
  return FormatFixed(value, 1, " W");
}

std::string PowerMonitor::FormatVolts(double value) {
  return FormatFixed(value, 2, " V");
}

std::string PowerMonitor::FormatAmps(double value) {
  return FormatFixed(value, 2, " A");
}

std::string PowerMonitor::FormatWattHours(double value) {
  return FormatFixed(value, 1, " Wh");
}

std::string PowerMonitor::FormatRemainingHours(double hours) {
  if (!std::isfinite(hours) || hours < 0.0) {
    return "n/a";
  }
  const auto kTotalMinutes =
      static_cast<std::int64_t>(std::llround(hours * 60.0));
  if (kTotalMinutes < 60) {
    return std::to_string(kTotalMinutes) + "m";
  }
  const std::int64_t kHourPart = kTotalMinutes / 60;
  const std::int64_t kMinutePart = kTotalMinutes % 60;
  return std::to_string(kHourPart) + "h " + std::to_string(kMinutePart) + "m";
}

}  // namespace tauriel
