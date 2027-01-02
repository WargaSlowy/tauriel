#include "tauriel/monitoring/power/power_monitor.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <system_error>

#include "test_helpers.hpp"

namespace {

using tauriel::BatteryInfo;
using tauriel::PowerMonitor;
using tauriel::PowerSnapshot;
using tauriel::PowerStatus;
using tauriel_test::EnvVarGuard;
using tauriel_test::MakeTempRoot;
using tauriel_test::WriteTextFile;

struct PowerSupplyFixture {
  std::string root = MakeTempRoot();

  PowerSupplyFixture() {
    if (!root.empty()) {
      std::filesystem::create_directories(root);
    }
  }

  ~PowerSupplyFixture() {
    if (!root.empty()) {
      std::error_code ec;
      std::filesystem::remove_all(root, ec);
    }
  }

  PowerSupplyFixture(const PowerSupplyFixture&) = delete;
  PowerSupplyFixture& operator=(const PowerSupplyFixture&) = delete;

  [[nodiscard]] std::string Path(const std::string& relative) const {
    return root + "/" + relative;
  }

  void AddEntry(const std::string& name) const {
    std::filesystem::create_directories(Path(name));
  }

  void Write(const std::string& name, const std::string& file,
             const std::string& content) const {
    WriteTextFile(Path(name + "/" + file), content);
  }
};

void ExpectBatteryMetricsMissing(const BatteryInfo& battery) {
  EXPECT_DOUBLE_EQ(battery.power_w, -1.0);
  EXPECT_DOUBLE_EQ(battery.voltage_v, -1.0);
  EXPECT_DOUBLE_EQ(battery.current_a, -1.0);
  EXPECT_DOUBLE_EQ(battery.energy_now_wh, -1.0);
  EXPECT_DOUBLE_EQ(battery.energy_full_wh, -1.0);
  EXPECT_DOUBLE_EQ(battery.time_remaining_hours, -1.0);
}

void ExpectEmptySnapshot(const PowerSnapshot& snapshot) {
  EXPECT_FALSE(snapshot.battery_available);
  EXPECT_TRUE(snapshot.batteries.empty());
  EXPECT_DOUBLE_EQ(snapshot.battery_percent, -1.0);
  EXPECT_EQ(snapshot.battery_status, PowerStatus::kUnknown);
  EXPECT_DOUBLE_EQ(snapshot.battery_power_w, -1.0);
  EXPECT_DOUBLE_EQ(snapshot.battery_voltage_v, -1.0);
  EXPECT_DOUBLE_EQ(snapshot.battery_current_a, -1.0);
  EXPECT_DOUBLE_EQ(snapshot.battery_energy_now_wh, -1.0);
  EXPECT_DOUBLE_EQ(snapshot.battery_energy_full_wh, -1.0);
  EXPECT_DOUBLE_EQ(snapshot.battery_time_remaining_hours, -1.0);
  EXPECT_FALSE(snapshot.dc_input.available);
  EXPECT_FALSE(snapshot.dc_input.online);
  EXPECT_DOUBLE_EQ(snapshot.dc_input.voltage_v, -1.0);
  EXPECT_DOUBLE_EQ(snapshot.dc_input.current_a, -1.0);
  EXPECT_DOUBLE_EQ(snapshot.dc_input.power_w, -1.0);
  EXPECT_TRUE(snapshot.dc_input.name.empty());
}

TEST(PowerParsers, ParseNumberAcceptsNonNegativeAndRejectsInvalid) {
  EXPECT_DOUBLE_EQ(PowerMonitor::ParseNumber("12.5\n"), 12.5);
  EXPECT_DOUBLE_EQ(PowerMonitor::ParseNumber("0"), 0.0);
  EXPECT_DOUBLE_EQ(PowerMonitor::ParseNumber(""), -1.0);
  EXPECT_DOUBLE_EQ(PowerMonitor::ParseNumber(" \n"), -1.0);
  EXPECT_DOUBLE_EQ(PowerMonitor::ParseNumber("garbage"), -1.0);
  EXPECT_DOUBLE_EQ(PowerMonitor::ParseNumber("-1"), -1.0);
  EXPECT_DOUBLE_EQ(PowerMonitor::ParseNumber("-0.5"), -1.0);
  EXPECT_DOUBLE_EQ(PowerMonitor::ParseNumber("12x"), -1.0);
  EXPECT_DOUBLE_EQ(PowerMonitor::ParseNumber("nan"), -1.0);
  EXPECT_DOUBLE_EQ(PowerMonitor::ParseNumber("inf"), -1.0);
}

TEST(PowerParsers, ParseCapacityValidatesIntegerRange) {
  EXPECT_EQ(PowerMonitor::ParseCapacity("85\n"), 85);
  EXPECT_EQ(PowerMonitor::ParseCapacity("0"), 0);
  EXPECT_EQ(PowerMonitor::ParseCapacity("100"), 100);
  EXPECT_EQ(PowerMonitor::ParseCapacity("101"), -1);
  EXPECT_EQ(PowerMonitor::ParseCapacity("-1"), -1);
  EXPECT_EQ(PowerMonitor::ParseCapacity("abc"), -1);
  EXPECT_EQ(PowerMonitor::ParseCapacity(""), -1);
  EXPECT_EQ(PowerMonitor::ParseCapacity("50.5"), -1);
}

TEST(PowerParsers, ParseStatusMapsKnownValuesAndUnknownFallback) {
  EXPECT_EQ(PowerMonitor::ParseStatus("Charging\n"), PowerStatus::kCharging);
  EXPECT_EQ(PowerMonitor::ParseStatus("Discharging\n"),
            PowerStatus::kDischarging);
  EXPECT_EQ(PowerMonitor::ParseStatus("Full\n"), PowerStatus::kFull);
  EXPECT_EQ(PowerMonitor::ParseStatus("Not charging\n"),
            PowerStatus::kNotCharging);
  EXPECT_EQ(PowerMonitor::ParseStatus("not-charging\n"),
            PowerStatus::kNotCharging);
  EXPECT_EQ(PowerMonitor::ParseStatus("Unknown\n"), PowerStatus::kUnknown);
  EXPECT_EQ(PowerMonitor::ParseStatus("garbage\n"), PowerStatus::kUnknown);
  EXPECT_EQ(PowerMonitor::ParseStatus("   \n"), PowerStatus::kUnknown);
  EXPECT_EQ(PowerMonitor::ParseStatus(""), PowerStatus::kUnknown);
}

TEST(PowerParsers, ParseStringTrimsWhitespaceAndEmptiesBlankValues) {
  EXPECT_EQ(PowerMonitor::ParseString("  Lenovo \n"), "Lenovo");
  EXPECT_EQ(PowerMonitor::ParseString("ThinkPad X1\n"), "ThinkPad X1");
  EXPECT_EQ(PowerMonitor::ParseString("  A  B  \n"), "A  B");
  EXPECT_EQ(PowerMonitor::ParseString("\n"), "");
  EXPECT_EQ(PowerMonitor::ParseString("   \n"), "");
  EXPECT_EQ(PowerMonitor::ParseString(""), "");
}

TEST(PowerParsers, StatusKeyAllValues) {
  EXPECT_EQ(PowerMonitor::StatusKey(PowerStatus::kUnknown), "unknown");
  EXPECT_EQ(PowerMonitor::StatusKey(PowerStatus::kCharging), "charging");
  EXPECT_EQ(PowerMonitor::StatusKey(PowerStatus::kDischarging), "discharging");
  EXPECT_EQ(PowerMonitor::StatusKey(PowerStatus::kFull), "full");
  EXPECT_EQ(PowerMonitor::StatusKey(PowerStatus::kNotCharging), "not-charging");
}

TEST(PowerFormat, FormatWatts) {
  EXPECT_EQ(PowerMonitor::FormatWatts(12.345), "12.3 W");
  EXPECT_EQ(PowerMonitor::FormatWatts(0.0), "0.0 W");
  EXPECT_EQ(PowerMonitor::FormatWatts(-1.0), "n/a");
}

TEST(PowerFormat, FormatVolts) {
  EXPECT_EQ(PowerMonitor::FormatVolts(15.8), "15.80 V");
  EXPECT_EQ(PowerMonitor::FormatVolts(-1.0), "n/a");
}

TEST(PowerFormat, FormatAmps) {
  EXPECT_EQ(PowerMonitor::FormatAmps(0.78), "0.78 A");
  EXPECT_EQ(PowerMonitor::FormatAmps(-1.0), "n/a");
}

TEST(PowerFormat, FormatWattHours) {
  EXPECT_EQ(PowerMonitor::FormatWattHours(45.2), "45.2 Wh");
  EXPECT_EQ(PowerMonitor::FormatWattHours(-1.0), "n/a");
}

TEST(PowerFormat, FormatRemainingHours) {
  EXPECT_EQ(PowerMonitor::FormatRemainingHours(1.5), "1h 30m");
  EXPECT_EQ(PowerMonitor::FormatRemainingHours(0.5), "30m");
  EXPECT_EQ(PowerMonitor::FormatRemainingHours(3.0), "3h 0m");
  EXPECT_EQ(PowerMonitor::FormatRemainingHours(-1.0), "n/a");
}

TEST(PowerFixture, MissingAndEmptyRootsReportUnavailable) {
  PowerSupplyFixture fx;
  ASSERT_FALSE(fx.root.empty());

  ExpectEmptySnapshot(PowerMonitor::GetPowerInfoFrom(fx.Path("missing")));
  ExpectEmptySnapshot(PowerMonitor::GetPowerInfoFrom(fx.root));
}

TEST(PowerFixture, ReadsBatteryAndConvertsMicroUnits) {
  PowerSupplyFixture fx;
  ASSERT_FALSE(fx.root.empty());
  fx.AddEntry("BAT0");
  fx.Write("BAT0", "type", "Battery\n");
  fx.Write("BAT0", "present", "1\n");
  fx.Write("BAT0", "capacity", "82\n");
  fx.Write("BAT0", "status", "Charging\n");
  fx.Write("BAT0", "power_now", "10000000\n");
  fx.Write("BAT0", "voltage_now", "15800000\n");
  fx.Write("BAT0", "current_now", "780000\n");
  fx.Write("BAT0", "energy_now", "20000000\n");
  fx.Write("BAT0", "energy_full", "50000000\n");
  fx.Write("BAT0", "manufacturer", "LGC\n");
  fx.Write("BAT0", "model_name", "L19L3PD6\n");
  fx.Write("BAT0", "technology", "Li-ion\n");

  const PowerSnapshot kSnapshot = PowerMonitor::GetPowerInfoFrom(fx.root);
  EXPECT_TRUE(kSnapshot.battery_available);
  ASSERT_EQ(kSnapshot.batteries.size(), 1U);
  const BatteryInfo& kBattery = kSnapshot.batteries[0];
  EXPECT_EQ(kBattery.name, "BAT0");
  EXPECT_DOUBLE_EQ(kBattery.capacity_percent, 82.0);
  EXPECT_EQ(kBattery.status, PowerStatus::kCharging);
  EXPECT_DOUBLE_EQ(kBattery.power_w, 10.0);
  EXPECT_DOUBLE_EQ(kBattery.voltage_v, 15.8);
  EXPECT_DOUBLE_EQ(kBattery.current_a, 0.78);
  EXPECT_DOUBLE_EQ(kBattery.energy_now_wh, 20.0);
  EXPECT_DOUBLE_EQ(kBattery.energy_full_wh, 50.0);
  EXPECT_DOUBLE_EQ(kBattery.time_remaining_hours, 3.0);
  EXPECT_EQ(kBattery.manufacturer, "LGC");
  EXPECT_EQ(kBattery.model, "L19L3PD6");
  EXPECT_EQ(kBattery.technology, "Li-ion");

  EXPECT_DOUBLE_EQ(kSnapshot.battery_percent, 82.0);
  EXPECT_EQ(kSnapshot.battery_status, PowerStatus::kCharging);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_power_w, 10.0);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_voltage_v, 15.8);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_current_a, 0.78);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_energy_now_wh, 20.0);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_energy_full_wh, 50.0);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_time_remaining_hours, 3.0);
  EXPECT_FALSE(kSnapshot.dc_input.available);
}

TEST(PowerFixture, DerivesCapacityFromEnergyWhenCapacityFileMissing) {
  PowerSupplyFixture fx;
  ASSERT_FALSE(fx.root.empty());
  fx.AddEntry("BAT0");
  fx.Write("BAT0", "type", "Battery\n");
  fx.Write("BAT0", "present", "1\n");
  fx.Write("BAT0", "status", "Discharging\n");
  fx.Write("BAT0", "energy_now", "25000000\n");
  fx.Write("BAT0", "energy_full", "50000000\n");

  const PowerSnapshot kSnapshot = PowerMonitor::GetPowerInfoFrom(fx.root);
  ASSERT_EQ(kSnapshot.batteries.size(), 1U);
  EXPECT_DOUBLE_EQ(kSnapshot.batteries[0].capacity_percent, 50.0);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_percent, 50.0);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_energy_now_wh, 25.0);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_energy_full_wh, 50.0);
}

TEST(PowerFixture, DerivesEnergyWattHoursFromChargeAndVoltage) {
  PowerSupplyFixture fx;
  ASSERT_FALSE(fx.root.empty());
  fx.AddEntry("BAT0");
  fx.Write("BAT0", "type", "Battery\n");
  fx.Write("BAT0", "present", "1\n");
  fx.Write("BAT0", "status", "Discharging\n");
  fx.Write("BAT0", "charge_now", "1000000\n");
  fx.Write("BAT0", "charge_full", "5000000\n");
  fx.Write("BAT0", "voltage_now", "15000000\n");

  const PowerSnapshot kSnapshot = PowerMonitor::GetPowerInfoFrom(fx.root);
  ASSERT_EQ(kSnapshot.batteries.size(), 1U);
  EXPECT_NEAR(kSnapshot.batteries[0].energy_now_wh, 15.0, 1e-9);
  EXPECT_NEAR(kSnapshot.batteries[0].energy_full_wh, 75.0, 1e-9);
  EXPECT_NEAR(kSnapshot.batteries[0].capacity_percent, 20.0, 1e-9);
  EXPECT_NEAR(kSnapshot.battery_energy_now_wh, 15.0, 1e-9);
  EXPECT_NEAR(kSnapshot.battery_energy_full_wh, 75.0, 1e-9);
}

TEST(PowerFixture, DerivesPowerFromVoltageAndCurrentWhenPowerMissing) {
  PowerSupplyFixture fx;
  ASSERT_FALSE(fx.root.empty());
  fx.AddEntry("BAT0");
  fx.Write("BAT0", "type", "Battery\n");
  fx.Write("BAT0", "present", "1\n");
  fx.Write("BAT0", "status", "Discharging\n");
  fx.Write("BAT0", "voltage_now", "15800000\n");
  fx.Write("BAT0", "current_now", "780000\n");

  const PowerSnapshot kSnapshot = PowerMonitor::GetPowerInfoFrom(fx.root);
  ASSERT_EQ(kSnapshot.batteries.size(), 1U);
  EXPECT_DOUBLE_EQ(kSnapshot.batteries[0].voltage_v, 15.8);
  EXPECT_DOUBLE_EQ(kSnapshot.batteries[0].current_a, 0.78);
  EXPECT_NEAR(kSnapshot.batteries[0].power_w, 12.324, 1e-9);
  EXPECT_NEAR(kSnapshot.battery_power_w, 12.324, 1e-9);
}

TEST(PowerFixture, AggregatesMultipleBatteriesSortedWithSumAndMeanFields) {
  PowerSupplyFixture fx;
  ASSERT_FALSE(fx.root.empty());

  // Create BAT1 first to verify entries are sorted by name.
  fx.AddEntry("BAT1");
  fx.Write("BAT1", "type", "Battery\n");
  fx.Write("BAT1", "present", "1\n");
  fx.Write("BAT1", "capacity", "60\n");
  fx.Write("BAT1", "status", "Discharging\n");
  fx.Write("BAT1", "power_now", "5000000\n");
  fx.Write("BAT1", "voltage_now", "12000000\n");
  fx.Write("BAT1", "current_now", "500000\n");
  fx.Write("BAT1", "energy_now", "10000000\n");
  fx.Write("BAT1", "energy_full", "25000000\n");

  fx.AddEntry("BAT0");
  fx.Write("BAT0", "type", "Battery\n");
  fx.Write("BAT0", "present", "1\n");
  fx.Write("BAT0", "capacity", "80\n");
  fx.Write("BAT0", "status", "Charging\n");
  fx.Write("BAT0", "power_now", "10000000\n");
  fx.Write("BAT0", "voltage_now", "15000000\n");
  fx.Write("BAT0", "current_now", "1000000\n");
  fx.Write("BAT0", "energy_now", "20000000\n");
  fx.Write("BAT0", "energy_full", "50000000\n");

  const PowerSnapshot kSnapshot = PowerMonitor::GetPowerInfoFrom(fx.root);
  EXPECT_TRUE(kSnapshot.battery_available);
  ASSERT_EQ(kSnapshot.batteries.size(), 2U);
  EXPECT_EQ(kSnapshot.batteries[0].name, "BAT0");
  EXPECT_EQ(kSnapshot.batteries[1].name, "BAT1");
  EXPECT_EQ(kSnapshot.batteries[0].status, PowerStatus::kCharging);
  EXPECT_EQ(kSnapshot.batteries[1].status, PowerStatus::kDischarging);
  EXPECT_DOUBLE_EQ(kSnapshot.batteries[0].time_remaining_hours, 3.0);
  EXPECT_DOUBLE_EQ(kSnapshot.batteries[1].time_remaining_hours, 2.0);

  EXPECT_DOUBLE_EQ(kSnapshot.battery_percent, 70.0);
  EXPECT_EQ(kSnapshot.battery_status, PowerStatus::kCharging);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_power_w, 15.0);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_voltage_v, 13.5);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_current_a, 1.5);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_energy_now_wh, 30.0);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_energy_full_wh, 75.0);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_time_remaining_hours, 2.5);
}

TEST(PowerFixture, AggregateStatusPrefersChargingRegardlessOfSortOrder) {
  PowerSupplyFixture fx;
  ASSERT_FALSE(fx.root.empty());

  fx.AddEntry("BAT0");
  fx.Write("BAT0", "type", "Battery\n");
  fx.Write("BAT0", "present", "1\n");
  fx.Write("BAT0", "status", "Discharging\n");

  fx.AddEntry("BAT1");
  fx.Write("BAT1", "type", "Battery\n");
  fx.Write("BAT1", "present", "1\n");
  fx.Write("BAT1", "status", "Charging\n");

  const PowerSnapshot kSnapshot = PowerMonitor::GetPowerInfoFrom(fx.root);
  ASSERT_EQ(kSnapshot.batteries.size(), 2U);
  EXPECT_EQ(kSnapshot.battery_status, PowerStatus::kCharging);
}

TEST(PowerFixture, SkipsPresentZeroDeviceScopeAndNonBatteryEntries) {
  PowerSupplyFixture fx;
  ASSERT_FALSE(fx.root.empty());

  fx.AddEntry("BAT0");
  fx.Write("BAT0", "type", "Battery\n");
  fx.Write("BAT0", "present", "1\n");
  fx.Write("BAT0", "capacity", "82\n");
  fx.Write("BAT0", "status", "Charging\n");

  fx.AddEntry("BAT1");
  fx.Write("BAT1", "type", "Battery\n");
  fx.Write("BAT1", "present", "0\n");
  fx.Write("BAT1", "capacity", "99\n");
  fx.Write("BAT1", "status", "Discharging\n");

  fx.AddEntry("hidpp_battery_0");
  fx.Write("hidpp_battery_0", "type", "Battery\n");
  fx.Write("hidpp_battery_0", "scope", "Device\n");
  fx.Write("hidpp_battery_0", "present", "1\n");
  fx.Write("hidpp_battery_0", "capacity", "55\n");
  fx.Write("hidpp_battery_0", "status", "Charging\n");

  fx.AddEntry("UPS");
  fx.Write("UPS", "type", "UPS\n");
  fx.Write("UPS", "present", "1\n");
  fx.Write("UPS", "capacity", "100\n");
  fx.Write("UPS", "status", "Full\n");

  const PowerSnapshot kSnapshot = PowerMonitor::GetPowerInfoFrom(fx.root);
  EXPECT_TRUE(kSnapshot.battery_available);
  ASSERT_EQ(kSnapshot.batteries.size(), 1U);
  EXPECT_EQ(kSnapshot.batteries[0].name, "BAT0");
  EXPECT_DOUBLE_EQ(kSnapshot.batteries[0].capacity_percent, 82.0);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_percent, 82.0);
  EXPECT_EQ(kSnapshot.battery_status, PowerStatus::kCharging);
  EXPECT_FALSE(kSnapshot.dc_input.available);
}

TEST(PowerFixture, BatteryWithOnlyTypeIsReportedWithoutFakeMetrics) {
  PowerSupplyFixture fx;
  ASSERT_FALSE(fx.root.empty());

  fx.AddEntry("BAT0");
  fx.Write("BAT0", "type", "Battery\n");
  fx.Write("BAT0", "present", "1\n");

  const PowerSnapshot kSnapshot = PowerMonitor::GetPowerInfoFrom(fx.root);
  EXPECT_TRUE(kSnapshot.battery_available);
  ASSERT_EQ(kSnapshot.batteries.size(), 1U);
  EXPECT_EQ(kSnapshot.batteries[0].name, "BAT0");
  EXPECT_DOUBLE_EQ(kSnapshot.batteries[0].capacity_percent, -1.0);
  EXPECT_EQ(kSnapshot.batteries[0].status, PowerStatus::kUnknown);
  ExpectBatteryMetricsMissing(kSnapshot.batteries[0]);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_percent, -1.0);
  EXPECT_EQ(kSnapshot.battery_status, PowerStatus::kUnknown);
}

TEST(PowerFixture, FullBatteryWithoutPowerFilesKeepsMissingSentinels) {
  PowerSupplyFixture fx;
  ASSERT_FALSE(fx.root.empty());

  fx.AddEntry("BAT0");
  fx.Write("BAT0", "type", "Battery\n");
  fx.Write("BAT0", "present", "1\n");
  fx.Write("BAT0", "capacity", "100\n");
  fx.Write("BAT0", "status", "Full\n");
  fx.Write("BAT0", "voltage_now", "16227000\n");
  fx.Write("BAT0", "energy_now", "70070000\n");
  fx.Write("BAT0", "energy_full", "70070000\n");
  // Host-like: power_now exists but reads as empty; current_now is absent.
  fx.Write("BAT0", "power_now", "\n");

  const PowerSnapshot kSnapshot = PowerMonitor::GetPowerInfoFrom(fx.root);
  ASSERT_TRUE(kSnapshot.battery_available);
  ASSERT_EQ(kSnapshot.batteries.size(), 1U);
  const BatteryInfo& kBattery = kSnapshot.batteries[0];
  EXPECT_EQ(kBattery.status, PowerStatus::kFull);
  EXPECT_DOUBLE_EQ(kBattery.capacity_percent, 100.0);
  EXPECT_NEAR(kBattery.voltage_v, 16.227, 1e-9);
  EXPECT_NEAR(kBattery.energy_now_wh, 70.07, 1e-9);
  EXPECT_DOUBLE_EQ(kBattery.power_w, -1.0);
  EXPECT_DOUBLE_EQ(kBattery.current_a, -1.0);
  EXPECT_DOUBLE_EQ(kBattery.time_remaining_hours, -1.0);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_power_w, -1.0);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_current_a, -1.0);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_time_remaining_hours, -1.0);
}

TEST(PowerFixture, MalformedBatteryDoesNotInvalidateValidBattery) {
  PowerSupplyFixture fx;
  ASSERT_FALSE(fx.root.empty());

  fx.AddEntry("BAT0");
  fx.Write("BAT0", "type", "Battery\n");
  fx.Write("BAT0", "present", "1\n");
  fx.Write("BAT0", "capacity", "70\n");
  fx.Write("BAT0", "status", "Discharging\n");
  fx.Write("BAT0", "power_now", "5000000\n");
  fx.Write("BAT0", "energy_now", "25000000\n");
  fx.Write("BAT0", "energy_full", "50000000\n");

  fx.AddEntry("BAT1");
  fx.Write("BAT1", "type", "Battery\n");
  fx.Write("BAT1", "present", "1\n");
  fx.Write("BAT1", "capacity", "abc\n");
  fx.Write("BAT1", "status", "garbage\n");
  fx.Write("BAT1", "power_now", "nan\n");
  fx.Write("BAT1", "voltage_now", "12x\n");
  fx.Write("BAT1", "current_now", "-1\n");
  fx.Write("BAT1", "energy_now", "garbage\n");
  fx.Write("BAT1", "energy_full", "??\n");

  const PowerSnapshot kSnapshot = PowerMonitor::GetPowerInfoFrom(fx.root);
  EXPECT_TRUE(kSnapshot.battery_available);
  ASSERT_EQ(kSnapshot.batteries.size(), 2U);
  EXPECT_EQ(kSnapshot.batteries[0].name, "BAT0");
  EXPECT_DOUBLE_EQ(kSnapshot.batteries[0].capacity_percent, 70.0);
  EXPECT_EQ(kSnapshot.batteries[0].status, PowerStatus::kDischarging);
  EXPECT_DOUBLE_EQ(kSnapshot.batteries[0].power_w, 5.0);
  EXPECT_DOUBLE_EQ(kSnapshot.batteries[0].energy_now_wh, 25.0);
  EXPECT_DOUBLE_EQ(kSnapshot.batteries[0].energy_full_wh, 50.0);
  EXPECT_DOUBLE_EQ(kSnapshot.batteries[0].time_remaining_hours, 5.0);

  EXPECT_EQ(kSnapshot.batteries[1].name, "BAT1");
  EXPECT_DOUBLE_EQ(kSnapshot.batteries[1].capacity_percent, -1.0);
  EXPECT_EQ(kSnapshot.batteries[1].status, PowerStatus::kUnknown);
  ExpectBatteryMetricsMissing(kSnapshot.batteries[1]);

  EXPECT_DOUBLE_EQ(kSnapshot.battery_percent, 70.0);
  EXPECT_EQ(kSnapshot.battery_status, PowerStatus::kDischarging);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_power_w, 5.0);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_energy_now_wh, 25.0);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_energy_full_wh, 50.0);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_time_remaining_hours, 5.0);
}

TEST(PowerFixture, MalformedBatteryFilesYieldSentinels) {
  PowerSupplyFixture fx;
  ASSERT_FALSE(fx.root.empty());
  fx.AddEntry("BAT0");
  fx.Write("BAT0", "type", "Battery\n");
  fx.Write("BAT0", "present", "1\n");
  fx.Write("BAT0", "capacity", "101\n");
  fx.Write("BAT0", "status", "garbage\n");
  fx.Write("BAT0", "power_now", "garbage\n");
  fx.Write("BAT0", "voltage_now", "nan\n");
  fx.Write("BAT0", "current_now", "12x\n");
  fx.Write("BAT0", "energy_now", "");
  fx.Write("BAT0", "energy_full", "-1\n");
  fx.Write("BAT0", "manufacturer", "  \n");
  fx.Write("BAT0", "model_name", "\n");
  fx.Write("BAT0", "technology", "   \n");

  const PowerSnapshot kSnapshot = PowerMonitor::GetPowerInfoFrom(fx.root);
  EXPECT_TRUE(kSnapshot.battery_available);
  ASSERT_EQ(kSnapshot.batteries.size(), 1U);
  const BatteryInfo& kBattery = kSnapshot.batteries[0];
  EXPECT_EQ(kBattery.name, "BAT0");
  EXPECT_DOUBLE_EQ(kBattery.capacity_percent, -1.0);
  EXPECT_EQ(kBattery.status, PowerStatus::kUnknown);
  ExpectBatteryMetricsMissing(kBattery);
  EXPECT_TRUE(kBattery.manufacturer.empty());
  EXPECT_TRUE(kBattery.model.empty());
  EXPECT_TRUE(kBattery.technology.empty());

  EXPECT_DOUBLE_EQ(kSnapshot.battery_percent, -1.0);
  EXPECT_EQ(kSnapshot.battery_status, PowerStatus::kUnknown);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_power_w, -1.0);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_voltage_v, -1.0);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_current_a, -1.0);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_energy_now_wh, -1.0);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_energy_full_wh, -1.0);
  EXPECT_DOUBLE_EQ(kSnapshot.battery_time_remaining_hours, -1.0);
}

TEST(PowerFixture, DcInputAcReportsOnlineAndMetrics) {
  PowerSupplyFixture fx;
  ASSERT_FALSE(fx.root.empty());
  fx.AddEntry("AC");
  fx.Write("AC", "type", "Mains\n");
  fx.Write("AC", "online", "1\n");
  fx.Write("AC", "voltage_now", "12000000\n");
  fx.Write("AC", "current_now", "3000000\n");
  fx.Write("AC", "power_now", "36000000\n");

  const PowerSnapshot kSnapshot = PowerMonitor::GetPowerInfoFrom(fx.root);
  EXPECT_TRUE(kSnapshot.dc_input.available);
  EXPECT_TRUE(kSnapshot.dc_input.online);
  EXPECT_EQ(kSnapshot.dc_input.name, "AC");
  EXPECT_DOUBLE_EQ(kSnapshot.dc_input.voltage_v, 12.0);
  EXPECT_DOUBLE_EQ(kSnapshot.dc_input.current_a, 3.0);
  EXPECT_DOUBLE_EQ(kSnapshot.dc_input.power_w, 36.0);
}

TEST(PowerFixture, DcInputAcOfflineStaysAvailable) {
  PowerSupplyFixture fx;
  ASSERT_FALSE(fx.root.empty());
  fx.AddEntry("AC");
  fx.Write("AC", "type", "Mains\n");
  fx.Write("AC", "online", "0\n");

  const PowerSnapshot kSnapshot = PowerMonitor::GetPowerInfoFrom(fx.root);
  EXPECT_TRUE(kSnapshot.dc_input.available);
  EXPECT_FALSE(kSnapshot.dc_input.online);
}

TEST(PowerFixture, DcInputAcWithOnlyOnlineUsesSentinels) {
  PowerSupplyFixture fx;
  ASSERT_FALSE(fx.root.empty());
  fx.AddEntry("AC");
  fx.Write("AC", "type", "Mains\n");
  fx.Write("AC", "online", "1\n");

  const PowerSnapshot kSnapshot = PowerMonitor::GetPowerInfoFrom(fx.root);
  EXPECT_TRUE(kSnapshot.dc_input.available);
  EXPECT_TRUE(kSnapshot.dc_input.online);
  EXPECT_DOUBLE_EQ(kSnapshot.dc_input.voltage_v, -1.0);
  EXPECT_DOUBLE_EQ(kSnapshot.dc_input.current_a, -1.0);
  EXPECT_DOUBLE_EQ(kSnapshot.dc_input.power_w, -1.0);
}

TEST(PowerFixture, DcInputUsbScopeDeviceIsIgnored) {
  PowerSupplyFixture fx;
  ASSERT_FALSE(fx.root.empty());
  fx.AddEntry("USB");
  fx.Write("USB", "type", "USB\n");
  fx.Write("USB", "scope", "Device\n");
  fx.Write("USB", "online", "1\n");
  fx.Write("USB", "voltage_now", "5000000\n");
  fx.Write("USB", "current_now", "1000000\n");
  fx.Write("USB", "power_now", "5000000\n");

  const PowerSnapshot kSnapshot = PowerMonitor::GetPowerInfoFrom(fx.root);
  EXPECT_FALSE(kSnapshot.dc_input.available);
  EXPECT_FALSE(kSnapshot.dc_input.online);
  EXPECT_DOUBLE_EQ(kSnapshot.dc_input.voltage_v, -1.0);
  EXPECT_DOUBLE_EQ(kSnapshot.dc_input.current_a, -1.0);
  EXPECT_DOUBLE_EQ(kSnapshot.dc_input.power_w, -1.0);
}

TEST(PowerFixture, DcInputUsbScopeSystemIsAccepted) {
  PowerSupplyFixture fx;
  ASSERT_FALSE(fx.root.empty());
  fx.AddEntry("USB");
  fx.Write("USB", "type", "USB\n");
  fx.Write("USB", "scope", "System\n");
  fx.Write("USB", "online", "1\n");
  fx.Write("USB", "voltage_now", "5000000\n");
  fx.Write("USB", "current_now", "1000000\n");
  fx.Write("USB", "power_now", "5000000\n");

  const PowerSnapshot kSnapshot = PowerMonitor::GetPowerInfoFrom(fx.root);
  EXPECT_TRUE(kSnapshot.dc_input.available);
  EXPECT_TRUE(kSnapshot.dc_input.online);
  EXPECT_EQ(kSnapshot.dc_input.name, "USB");
  EXPECT_DOUBLE_EQ(kSnapshot.dc_input.voltage_v, 5.0);
  EXPECT_DOUBLE_EQ(kSnapshot.dc_input.current_a, 1.0);
  EXPECT_DOUBLE_EQ(kSnapshot.dc_input.power_w, 5.0);
}

TEST(PowerFixture, DcInputOfflineUsbSourceMetricsIgnoredAndMainsPreferred) {
  PowerSupplyFixture fx;
  ASSERT_FALSE(fx.root.empty());
  fx.AddEntry("ADP1");
  fx.Write("ADP1", "type", "Mains\n");
  fx.Write("ADP1", "online", "0\n");

  fx.AddEntry("ucsi-source-psy-USBC000:001");
  fx.Write("ucsi-source-psy-USBC000:001", "type", "USB\n");
  fx.Write("ucsi-source-psy-USBC000:001", "scope", "System\n");
  fx.Write("ucsi-source-psy-USBC000:001", "online", "0\n");
  fx.Write("ucsi-source-psy-USBC000:001", "status", "Discharging\n");
  fx.Write("ucsi-source-psy-USBC000:001", "voltage_now", "0\n");
  fx.Write("ucsi-source-psy-USBC000:001", "current_now", "3000000\n");

  const PowerSnapshot kSnapshot = PowerMonitor::GetPowerInfoFrom(fx.root);
  EXPECT_TRUE(kSnapshot.dc_input.available);
  EXPECT_FALSE(kSnapshot.dc_input.online);
  EXPECT_EQ(kSnapshot.dc_input.name, "ADP1");
  EXPECT_DOUBLE_EQ(kSnapshot.dc_input.voltage_v, -1.0);
  EXPECT_DOUBLE_EQ(kSnapshot.dc_input.current_a, -1.0);
  EXPECT_DOUBLE_EQ(kSnapshot.dc_input.power_w, -1.0);
}

TEST(PowerFixture, DcInputOfflineUsbSourceMetricsIgnored) {
  PowerSupplyFixture fx;
  ASSERT_FALSE(fx.root.empty());
  fx.AddEntry("ucsi-source-psy-USBC000:001");
  fx.Write("ucsi-source-psy-USBC000:001", "type", "USB\n");
  fx.Write("ucsi-source-psy-USBC000:001", "scope", "System\n");
  fx.Write("ucsi-source-psy-USBC000:001", "online", "0\n");
  fx.Write("ucsi-source-psy-USBC000:001", "voltage_now", "0\n");
  fx.Write("ucsi-source-psy-USBC000:001", "current_now", "3000000\n");

  const PowerSnapshot kSnapshot = PowerMonitor::GetPowerInfoFrom(fx.root);
  EXPECT_TRUE(kSnapshot.dc_input.available);
  EXPECT_FALSE(kSnapshot.dc_input.online);
  EXPECT_DOUBLE_EQ(kSnapshot.dc_input.voltage_v, -1.0);
  EXPECT_DOUBLE_EQ(kSnapshot.dc_input.current_a, -1.0);
  EXPECT_DOUBLE_EQ(kSnapshot.dc_input.power_w, -1.0);
}

TEST(PowerFixture, DcInputMalformedAndOutOfRangeFilesYieldSentinels) {
  PowerSupplyFixture fx;
  ASSERT_FALSE(fx.root.empty());
  fx.AddEntry("AC");
  fx.Write("AC", "type", "Mains\n");
  fx.Write("AC", "online", "garbage\n");
  fx.Write("AC", "voltage_now", "nan\n");
  fx.Write("AC", "current_now", "-3\n");
  fx.Write("AC", "power_now", "12x\n");

  const PowerSnapshot kSnapshot = PowerMonitor::GetPowerInfoFrom(fx.root);
  EXPECT_TRUE(kSnapshot.dc_input.available);
  EXPECT_FALSE(kSnapshot.dc_input.online);
  EXPECT_DOUBLE_EQ(kSnapshot.dc_input.voltage_v, -1.0);
  EXPECT_DOUBLE_EQ(kSnapshot.dc_input.current_a, -1.0);
  EXPECT_DOUBLE_EQ(kSnapshot.dc_input.power_w, -1.0);

  fx.Write("AC", "online", "2\n");
  const PowerSnapshot kOutOfRangeOnline =
      PowerMonitor::GetPowerInfoFrom(fx.root);
  EXPECT_TRUE(kOutOfRangeOnline.dc_input.available);
  EXPECT_FALSE(kOutOfRangeOnline.dc_input.online);
}

TEST(PowerEnv, OverrideReadsFixtureRoot) {
  PowerSupplyFixture fx;
  ASSERT_FALSE(fx.root.empty());
  fx.AddEntry("BAT0");
  fx.Write("BAT0", "type", "Battery\n");
  fx.Write("BAT0", "present", "1\n");
  fx.Write("BAT0", "capacity", "64\n");
  fx.Write("BAT0", "status", "Full\n");

  EnvVarGuard guard("TAURIEL_POWER_SUPPLY_PATH", fx.root);
  const PowerSnapshot kSnapshot = PowerMonitor::GetPowerInfo();
  ASSERT_EQ(kSnapshot.batteries.size(), 1U);
  EXPECT_EQ(kSnapshot.batteries[0].name, "BAT0");
  EXPECT_DOUBLE_EQ(kSnapshot.battery_percent, 64.0);
  EXPECT_EQ(kSnapshot.battery_status, PowerStatus::kFull);
}

TEST(PowerEnv, OverrideMissingRootReportsUnavailable) {
  PowerSupplyFixture fx;
  ASSERT_FALSE(fx.root.empty());
  EnvVarGuard guard("TAURIEL_POWER_SUPPLY_PATH", fx.Path("missing"));
  ExpectEmptySnapshot(PowerMonitor::GetPowerInfo());
}

}  // namespace
