#include "tauriel/hardware/sensors.hpp"

#include <gtest/gtest.h>

#include "test_helpers.hpp"

namespace {

using tauriel::SensorReader;
using tauriel_test::MakeTempRoot;
using tauriel_test::WriteTextFile;

TEST(DiskTemperature, ChipFilter) {
  EXPECT_TRUE(SensorReader::IsDiskTemperatureChip("nvme"));
  EXPECT_TRUE(SensorReader::IsDiskTemperatureChip("drivetemp"));
  EXPECT_FALSE(SensorReader::IsDiskTemperatureChip("k10temp"));
  EXPECT_FALSE(SensorReader::IsDiskTemperatureChip("amdgpu"));
  EXPECT_FALSE(SensorReader::IsDiskTemperatureChip("acpitz"));
  EXPECT_FALSE(SensorReader::IsDiskTemperatureChip(""));
}

TEST(DiskTemperature, ParsesMillidegrees) {
  const auto kHot = SensorReader::ParseMillidegreesCelsius("39850\n");
  ASSERT_TRUE(kHot.has_value());
  EXPECT_DOUBLE_EQ(*kHot, 39.85);
  const auto kCold = SensorReader::ParseMillidegreesCelsius("-5000\n");
  ASSERT_TRUE(kCold.has_value());
  EXPECT_DOUBLE_EQ(*kCold, -5.0);
  EXPECT_FALSE(SensorReader::ParseMillidegreesCelsius("").has_value());
  EXPECT_FALSE(SensorReader::ParseMillidegreesCelsius("garbage").has_value());
  // Absolute zero is an unavailable-sensor sentinel, not a real reading.
  EXPECT_FALSE(SensorReader::ParseMillidegreesCelsius("-273150\n").has_value());
  EXPECT_FALSE(SensorReader::ParseMillidegreesCelsius("-300000\n").has_value());
}

TEST(DiskTemperature, LiveReaderSortedAndWellFormed) {
  const std::vector<tauriel::DiskTemperature> kTemps =
      SensorReader::GetDiskTemperatures();
  for (std::size_t i = 0; i < kTemps.size(); ++i) {
    EXPECT_FALSE(kTemps[i].device.empty());
    EXPECT_FALSE(kTemps[i].label.empty());
    EXPECT_GT(kTemps[i].celsius, -50.0);
    EXPECT_LT(kTemps[i].celsius, 150.0);
    if (i > 0) {
      const tauriel::DiskTemperature& kPrev = kTemps[i - 1];
      EXPECT_TRUE(
          kPrev.device < kTemps[i].device ||
          (kPrev.device == kTemps[i].device && kPrev.label <= kTemps[i].label));
    }
  }
}

TEST(DiskTemperature, FixtureFiltersChipsSentinelAndSorts) {
  const std::string kRoot = MakeTempRoot();
  ASSERT_FALSE(kRoot.empty());
  std::filesystem::create_directories(kRoot + "/hwmon0");
  WriteTextFile(kRoot + "/hwmon0/name", "nvme\n");
  WriteTextFile(kRoot + "/hwmon0/temp1_input", "42000\n");
  WriteTextFile(kRoot + "/hwmon0/temp1_label", "Composite\n");

  std::filesystem::create_directories(kRoot + "/hwmon1");
  WriteTextFile(kRoot + "/hwmon1/name", "nvme\n");
  WriteTextFile(kRoot + "/hwmon1/temp1_input", "-273150\n");

  std::filesystem::create_directories(kRoot + "/hwmon2");
  WriteTextFile(kRoot + "/hwmon2/name", "drivetemp\n");
  WriteTextFile(kRoot + "/hwmon2/temp1_input", "35000\n");
  WriteTextFile(kRoot + "/hwmon2/temp1_label", "Drive\n");

  std::filesystem::create_directories(kRoot + "/hwmon3");
  WriteTextFile(kRoot + "/hwmon3/name", "k10temp\n");
  WriteTextFile(kRoot + "/hwmon3/temp1_input", "50000\n");

  const std::vector<tauriel::DiskTemperature> kTemps =
      SensorReader::GetDiskTemperatures(kRoot);
  ASSERT_EQ(kTemps.size(), 2U);
  EXPECT_EQ(kTemps[0].device, "hwmon0");
  EXPECT_EQ(kTemps[0].label, "Composite");
  EXPECT_DOUBLE_EQ(kTemps[0].celsius, 42.0);
  EXPECT_EQ(kTemps[1].device, "hwmon2");
  EXPECT_EQ(kTemps[1].label, "Drive");
  EXPECT_DOUBLE_EQ(kTemps[1].celsius, 35.0);
  EXPECT_TRUE(SensorReader::GetDiskTemperatures(kRoot + "/missing").empty());
  std::filesystem::remove_all(kRoot);
}

}  // namespace
