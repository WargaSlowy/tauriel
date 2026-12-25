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

}  // namespace
