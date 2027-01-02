#ifndef TAURIEL_MONITORING_POWER_POWER_MONITOR_HPP
#define TAURIEL_MONITORING_POWER_POWER_MONITOR_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace tauriel {

enum class PowerStatus : std::uint8_t {
  kUnknown,
  kCharging,
  kDischarging,
  kFull,
  kNotCharging,
};

struct BatteryInfo {
  std::string name;  // sysfs entry name, for example "BAT0"
  double capacity_percent = -1;
  PowerStatus status = PowerStatus::kUnknown;
  double power_w = -1;
  double voltage_v = -1;
  double current_a = -1;
  double energy_now_wh = -1;
  double energy_full_wh = -1;
  double time_remaining_hours = -1;
  std::string manufacturer;
  std::string model;
  std::string technology;
};

struct DcInputInfo {
  bool available = false;
  bool online = false;
  double voltage_v = -1;
  double current_a = -1;
  double power_w = -1;
  std::string name;
};

struct PowerSnapshot {
  bool battery_available = false;
  std::vector<BatteryInfo> batteries;
  double battery_percent = -1;
  PowerStatus battery_status = PowerStatus::kUnknown;
  double battery_power_w = -1;
  double battery_voltage_v = -1;
  double battery_current_a = -1;
  double battery_energy_now_wh = -1;
  double battery_energy_full_wh = -1;
  double battery_time_remaining_hours = -1;
  DcInputInfo dc_input;
};

class PowerMonitor {
 public:
  // Live host read from /sys/class/power_supply. TAURIEL_POWER_SUPPLY_PATH
  // overrides the directory for fixture-based tests and UI probes.
  static PowerSnapshot GetPowerInfo();
  // Same as GetPowerInfo with an injectable power_supply root for fixtures.
  static PowerSnapshot GetPowerInfoFrom(const std::string& power_supply_root);

  // Pure sysfs content parsers returning -1 for absent/invalid input.
  static double ParseNumber(std::string_view content);
  static int ParseCapacity(std::string_view content);
  static PowerStatus ParseStatus(std::string_view content);
  static std::string ParseString(std::string_view content);
  static std::string_view StatusKey(PowerStatus status);

  // Deterministic display helpers shared by the dashboard and UI probes.
  static std::string FormatWatts(double value);
  static std::string FormatVolts(double value);
  static std::string FormatAmps(double value);
  static std::string FormatWattHours(double value);
  static std::string FormatRemainingHours(double hours);
};

}  // namespace tauriel

#endif  // TAURIEL_MONITORING_POWER_POWER_MONITOR_HPP
