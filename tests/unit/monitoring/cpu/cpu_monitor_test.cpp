#include "tauriel/monitoring/cpu/cpu_monitor.hpp"

#include <gtest/gtest.h>

#include "tauriel/hardware/sensors.hpp"
#include "test_helpers.hpp"

namespace {

using tauriel::CpuMonitor;
using tauriel::SensorReader;
using tauriel_test::MakeTempRoot;
using tauriel_test::WriteTextFile;

TEST(StatefulCpu, FirstSampleIsZeroThenBounded) {
  tauriel::CpuMonitor info;
  EXPECT_EQ(info.GetCpuUsage(), 0.0);
  const std::vector<double> kFirstCores = info.GetPerCoreUsage();
  ASSERT_FALSE(kFirstCores.empty());
  for (double core : kFirstCores) {
    EXPECT_EQ(core, 0.0);
  }

  usleep(150000);
  const double kUsage = info.GetCpuUsage();
  EXPECT_GE(kUsage, 0.0);
  EXPECT_LE(kUsage, 100.0);
  const std::vector<double> kSecondCores = info.GetPerCoreUsage();
  ASSERT_EQ(kSecondCores.size(), kFirstCores.size());
  for (double core : kSecondCores) {
    EXPECT_GE(core, 0.0);
    EXPECT_LE(core, 100.0);
  }
}

TEST(CpuStaticInfo, ParsesValuesAndSkipsColonTerminatedLines) {
  // A colon as the last character (seen on CI runners' cpuinfo) must be
  // skipped, never a substr() out_of_range crash.
  const tauriel::CpuStaticInfo kInfo = CpuMonitor::ParseCpuInfo(
      "processor\t: 0\n"
      "bugs\t\t:\n"
      "vendor_id\t: GenuineIntel\n"
      "model name\t: Test CPU 9000\n");
  EXPECT_EQ(kInfo.model, "Test CPU 9000");
  EXPECT_EQ(kInfo.vendor, "GenuineIntel");
}

TEST(CpuStaticInfo, MissingVendorIsUnknown) {
  const tauriel::CpuStaticInfo kInfo =
      CpuMonitor::ParseCpuInfo("model name : ARMv8 Processor rev 4\n");
  EXPECT_EQ(kInfo.model, "ARMv8 Processor rev 4");
  EXPECT_EQ(kInfo.vendor, "unknown");
}

TEST(CpuStaticInfo, CountsLogicalCores) {
  const tauriel::CpuStaticInfo kInfo = CpuMonitor::ParseCpuInfo(
      "processor\t: 0\n"
      "model name\t: Test CPU\n"
      "processor\t: 1\n"
      "processor\t: 2\n"
      "processor\t: 3\n");
  EXPECT_EQ(kInfo.core_count, 4);
}

TEST(CpuStaticInfo, ZeroCoresWhenNoProcessorLines) {
  const tauriel::CpuStaticInfo kInfo =
      CpuMonitor::ParseCpuInfo("model name : Test CPU\n");
  EXPECT_EQ(kInfo.core_count, 0);
}

TEST(CpuStaticInfo, ArmFallbackKeysAndFirstWins) {
  const tauriel::CpuStaticInfo kHardware = CpuMonitor::ParseCpuInfo(
      "processor\t: 0\n"
      "Hardware\t: BCM2835\n"
      "model name\t: Later Model\n");
  EXPECT_EQ(kHardware.model, "BCM2835");
  EXPECT_EQ(kHardware.core_count, 1);

  const tauriel::CpuStaticInfo kProcessor = CpuMonitor::ParseCpuInfo(
      "Processor\t: ARMv7 Processor rev 4\n"
      "processor\t: 0\n"
      "processor\t: 1\n");
  EXPECT_EQ(kProcessor.model, "ARMv7 Processor rev 4");
  EXPECT_EQ(kProcessor.core_count, 2);
}

TEST(CpuReaders, StaticInfoCachesSensorsHonest) {
  const tauriel::CpuStaticInfo kCpu = CpuMonitor::GetCpuStaticInfo();
  EXPECT_FALSE(kCpu.model.empty());
  EXPECT_FALSE(kCpu.vendor.empty());
  EXPECT_FALSE(kCpu.architecture.empty());
  EXPECT_GE(kCpu.max_freq_mhz, 0);
  // Static info caches: second call returns the same values.
  EXPECT_EQ(CpuMonitor::GetCpuStaticInfo().model, kCpu.model);
  EXPECT_EQ(CpuMonitor::GetCpuStaticInfo().max_freq_mhz, kCpu.max_freq_mhz);

  const std::vector<tauriel::CpuTemperature> kTemps =
      SensorReader::GetCpuTemperature();
  for (const tauriel::CpuTemperature& t : kTemps) {
    EXPECT_FALSE(t.label.empty());
    EXPECT_GT(t.celsius, -100.0);
    EXPECT_LT(t.celsius, 200.0);
  }

  const std::vector<double> kFreqs = CpuMonitor::GetPerCoreFrequency();
  for (double mhz : kFreqs) {
    EXPECT_GT(mhz, 0.0);
  }

  const tauriel::ThrottlingInfo kThrottle = CpuMonitor::GetThrottling();
  // Sensor availability is stable between two immediate calls.
  EXPECT_EQ(CpuMonitor::GetThrottling().available, kThrottle.available);
}

TEST(CpuReaders, TemperatureFixtureSkipsSentinelAndKeepsValid) {
  const std::string kRoot = MakeTempRoot();
  ASSERT_FALSE(kRoot.empty());
  std::filesystem::create_directories(kRoot + "/hwmon0");
  std::filesystem::create_directories(kRoot + "/hwmon1");
  WriteTextFile(kRoot + "/hwmon0/temp1_input", "-273150\n");
  WriteTextFile(kRoot + "/hwmon0/temp1_label", "dead\n");
  WriteTextFile(kRoot + "/hwmon0/temp2_input", "45500\n");
  WriteTextFile(kRoot + "/hwmon0/temp2_label", "pkg\n");
  WriteTextFile(kRoot + "/hwmon1/temp1_input", "50000\n");

  const std::vector<tauriel::CpuTemperature> kTemps =
      SensorReader::GetCpuTemperature(kRoot);
  ASSERT_EQ(kTemps.size(), 2U);
  EXPECT_EQ(kTemps[0].label, "pkg");
  EXPECT_DOUBLE_EQ(kTemps[0].celsius, 45.5);
  EXPECT_EQ(kTemps[1].label, "hwmon1");
  EXPECT_DOUBLE_EQ(kTemps[1].celsius, 50.0);
  EXPECT_TRUE(SensorReader::GetCpuTemperature(kRoot + "/missing").empty());
  std::filesystem::remove_all(kRoot);
}

TEST(CpuPower, ComputePowerWattsFromEnergyDelta) {
  EXPECT_DOUBLE_EQ(
      tauriel::CpuMonitor::ComputePowerWatts(1000000, 2000000, 1.0), 1.0);
  EXPECT_DOUBLE_EQ(tauriel::CpuMonitor::ComputePowerWatts(0, 5000000, 0.5),
                   10.0);
  EXPECT_DOUBLE_EQ(tauriel::CpuMonitor::ComputePowerWatts(100, 100, 1.0), 0.0);
  EXPECT_DOUBLE_EQ(tauriel::CpuMonitor::ComputePowerWatts(100, 50, 1.0, 0),
                   -1.0);
  EXPECT_DOUBLE_EQ(tauriel::CpuMonitor::ComputePowerWatts(900, 100, 1.0, 1000),
                   0.0002);
  EXPECT_DOUBLE_EQ(tauriel::CpuMonitor::ComputePowerWatts(100, 200, 0.0), -1.0);
}

TEST(CpuPower, FindRaplPackageEnergyPathPrefersPackage) {
  const std::string kRoot = MakeTempRoot();
  ASSERT_FALSE(kRoot.empty());
  std::filesystem::create_directories(kRoot + "/intel-rapl:0:0");
  std::filesystem::create_directories(kRoot + "/intel-rapl:0");
  WriteTextFile(kRoot + "/intel-rapl:0:0/name", "core\n");
  WriteTextFile(kRoot + "/intel-rapl:0:0/energy_uj", "100\n");
  WriteTextFile(kRoot + "/intel-rapl:0/name", "package-0\n");
  WriteTextFile(kRoot + "/intel-rapl:0/energy_uj", "200\n");

  const std::string kPath =
      tauriel::CpuMonitor::FindRaplPackageEnergyPath(kRoot);
  EXPECT_EQ(kPath, kRoot + "/intel-rapl:0/energy_uj");
  std::filesystem::remove_all(kRoot);
}

TEST(CpuPower, NonPackageDomainsDoNotFallbackToPackagePower) {
  const std::string kRoot = MakeTempRoot();
  ASSERT_FALSE(kRoot.empty());
  std::filesystem::create_directories(kRoot + "/intel-rapl:0:0");
  std::filesystem::create_directories(kRoot + "/intel-rapl:0:1");
  WriteTextFile(kRoot + "/intel-rapl:0:0/name", "core\n");
  WriteTextFile(kRoot + "/intel-rapl:0:0/energy_uj", "1000000\n");
  WriteTextFile(kRoot + "/intel-rapl:0:0/max_energy_range_uj",
                "262143328850\n");
  WriteTextFile(kRoot + "/intel-rapl:0:1/name", "uncore\n");
  WriteTextFile(kRoot + "/intel-rapl:0:1/energy_uj", "2000000\n");
  WriteTextFile(kRoot + "/intel-rapl:0:1/max_energy_range_uj",
                "262143328850\n");

  EXPECT_TRUE(tauriel::CpuMonitor::FindRaplPackageEnergyPath(kRoot).empty());

  tauriel::CpuMonitor monitor;
  EXPECT_LT(monitor.GetPackagePowerWatts(kRoot),
            0.0);  // unavailable, no package
  usleep(110000);
  WriteTextFile(kRoot + "/intel-rapl:0:0/energy_uj", "5000000\n");
  WriteTextFile(kRoot + "/intel-rapl:0:1/energy_uj", "7000000\n");
  EXPECT_LT(monitor.GetPackagePowerWatts(kRoot), 0.0);  // still unavailable
  std::filesystem::remove_all(kRoot);
}

TEST(CpuPower, GetPackagePowerWattsSamplesDelta) {
  const std::string kRoot = MakeTempRoot();
  ASSERT_FALSE(kRoot.empty());
  std::filesystem::create_directories(kRoot + "/intel-rapl:0");
  WriteTextFile(kRoot + "/intel-rapl:0/name", "package-0\n");
  WriteTextFile(kRoot + "/intel-rapl:0/max_energy_range_uj", "262143328850\n");
  WriteTextFile(kRoot + "/intel-rapl:0/energy_uj", "1000000\n");

  tauriel::CpuMonitor monitor;
  EXPECT_LT(monitor.GetPackagePowerWatts(kRoot), 0.0);  // baseline

  usleep(110000);
  WriteTextFile(kRoot + "/intel-rapl:0/energy_uj", "2000000\n");
  const double kWatts = monitor.GetPackagePowerWatts(kRoot);
  EXPECT_GT(kWatts, 0.0);
  EXPECT_LT(kWatts, 100.0);
  std::filesystem::remove_all(kRoot);
}

}  // namespace
