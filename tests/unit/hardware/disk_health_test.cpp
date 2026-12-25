#include "tauriel/hardware/disk_health.hpp"

#include <gtest/gtest.h>

namespace {

using tauriel::DiskHealthReader;

TEST(DiskHealth, ParsesNvmeSmartLog) {
  std::string log(512, '\0');
  log[0] = 0;  // critical warning clear
  log[1] = 0x3c;
  log[2] = 0x01;  // 316 K = 43 C
  log[3] = 100;   // available spare %
  log[4] = 10;    // spare threshold
  log[5] = 3;     // percentage used
  const auto write_le64 = [](std::string& target, std::size_t off,
                             std::uint64_t value) {
    for (std::size_t i = 0; i < 8; ++i) {
      target[off + i] = static_cast<char>((value >> (8 * i)) & 0xff);
    }
  };
  write_le64(log, 128, 12345);  // power-on hours
  write_le64(log, 160, 0);      // media errors
  const tauriel::DiskHealth kGood = DiskHealthReader::ParseNvmeSmartLog(log);
  EXPECT_TRUE(kGood.available);
  EXPECT_EQ(kGood.kind, "nvme");
  EXPECT_EQ(kGood.status, "GOOD");
  EXPECT_EQ(kGood.temperature_c, 43);
  EXPECT_EQ(kGood.available_spare, 100);
  EXPECT_EQ(kGood.percent_used, 3);
  EXPECT_EQ(kGood.power_on_hours, 12345U);
  EXPECT_EQ(kGood.media_errors, 0U);

  std::string caution = log;
  caution[0] = 0x01;  // available spare below threshold
  EXPECT_EQ(DiskHealthReader::ParseNvmeSmartLog(caution).status, "CAUTION");
  caution = log;
  caution[5] = 100;  // endurance exhausted
  EXPECT_EQ(DiskHealthReader::ParseNvmeSmartLog(caution).status, "CAUTION");
  caution = log;
  write_le64(caution, 160, 2);  // media errors
  EXPECT_EQ(DiskHealthReader::ParseNvmeSmartLog(caution).status, "CAUTION");

  std::string bad = log;
  bad[0] = 0x04;  // reliability degraded
  EXPECT_EQ(DiskHealthReader::ParseNvmeSmartLog(bad).status, "BAD");
  bad[0] = 0x08;  // read-only mode
  EXPECT_EQ(DiskHealthReader::ParseNvmeSmartLog(bad).status, "BAD");

  const tauriel::DiskHealth kShort =
      DiskHealthReader::ParseNvmeSmartLog(std::string(16, '\0'));
  EXPECT_FALSE(kShort.available);
  EXPECT_EQ(kShort.status, "n/a");
  EXPECT_TRUE(DiskHealthReader::ParseNvmeSmartLog(log).wear_available);
}

TEST(DiskHealth, AtaWearPercentParsing) {
  EXPECT_EQ(
      DiskHealthReader::ParseAtaWearPercentUsed("attribute-233", 233, 100), 0);
  EXPECT_EQ(DiskHealthReader::ParseAtaWearPercentUsed("attribute-233", 233, 49),
            51);
  EXPECT_EQ(
      DiskHealthReader::ParseAtaWearPercentUsed("wear-leveling-count", 177, 0),
      100);
  EXPECT_EQ(DiskHealthReader::ParseAtaWearPercentUsed("media-wearout-indicator",
                                                      0, 90),
            10);
  EXPECT_FALSE(
      DiskHealthReader::ParseAtaWearPercentUsed("attribute-169", 169, 50));
  EXPECT_FALSE(
      DiskHealthReader::ParseAtaWearPercentUsed("attribute-232", 232, 50));
  EXPECT_FALSE(
      DiskHealthReader::ParseAtaWearPercentUsed("attribute-233", 233, -1));
  EXPECT_FALSE(
      DiskHealthReader::ParseAtaWearPercentUsed("attribute-233", 233, 101));
}

TEST(DiskHealth, AtaCrcErrorParsing) {
  EXPECT_EQ(
      DiskHealthReader::ParseAtaCrcErrorCount("udma-crc-error-count", 199, 0),
      0U);
  EXPECT_EQ(DiskHealthReader::ParseAtaCrcErrorCount("attribute-199", 199, 42),
            42U);
  EXPECT_EQ(DiskHealthReader::ParseAtaCrcErrorCount("sata-crc-error", 0, 7),
            7U);
  EXPECT_FALSE(DiskHealthReader::ParseAtaCrcErrorCount("attribute-5", 5, 1));
  EXPECT_FALSE(
      DiskHealthReader::ParseAtaCrcErrorCount("attribute-199", 199, -1));
}

TEST(DiskHealth, LiveReaderConsistent) {
  const tauriel::DiskHealth kHealth = DiskHealthReader::GetDiskHealth();
  if (!kHealth.available) {
    EXPECT_EQ(kHealth.status, "n/a");
    return;
  }
  EXPECT_TRUE(kHealth.status == "GOOD" || kHealth.status == "CAUTION" ||
              kHealth.status == "BAD");
  EXPECT_GE(kHealth.percent_used, 0);
  EXPECT_LE(kHealth.percent_used, 100);
  EXPECT_GE(kHealth.available_spare, 0);
  EXPECT_LE(kHealth.available_spare, 100);
}

TEST(DiskHealth, UdisksMapping) {
  const tauriel::DiskHealth kGood =
      DiskHealthReader::ParseUdisksSmart({}, 311, 100, 10, 8, 11930, 0);
  EXPECT_TRUE(kGood.available);
  EXPECT_EQ(kGood.kind, "nvme");
  EXPECT_EQ(kGood.status, "GOOD");
  EXPECT_EQ(kGood.temperature_c, 38);
  EXPECT_EQ(kGood.available_spare, 100);
  EXPECT_EQ(kGood.spare_threshold, 10);
  EXPECT_EQ(kGood.percent_used, 8);
  EXPECT_TRUE(kGood.wear_available);
  EXPECT_EQ(kGood.power_on_hours, 11930U);
  EXPECT_EQ(kGood.media_errors, 0U);

  const auto status = [](std::vector<std::string> warnings, int spare,
                         int threshold, int used, std::uint64_t media) {
    return DiskHealthReader::ParseUdisksSmart(std::move(warnings), 311, spare,
                                              threshold, used, 1, media)
        .status;
  };
  EXPECT_EQ(status({"spare"}, 5, 10, 8, 0), "CAUTION");
  EXPECT_EQ(status({"temperature"}, 100, 10, 8, 0), "CAUTION");
  EXPECT_EQ(status({"degraded"}, 100, 10, 8, 0), "BAD");
  EXPECT_EQ(status({"readonly"}, 100, 10, 8, 0), "BAD");
  EXPECT_EQ(status({"volatile_mem"}, 100, 10, 8, 0), "BAD");
  EXPECT_EQ(status({"pmr_readonly"}, 100, 10, 8, 0), "BAD");
  EXPECT_EQ(status({}, 100, 10, 100, 0), "CAUTION");
  EXPECT_EQ(status({}, 100, 10, 8, 2), "CAUTION");
  EXPECT_EQ(status({}, 5, 10, 8, 0), "CAUTION");
}

TEST(DiskHealth, UdisksAtaMapping) {
  const tauriel::DiskHealth kGood = DiskHealthReader::ParseUdisksAtaSmart(
      true, 1700000000, false, 0, 0, 311.15, 7200);
  EXPECT_TRUE(kGood.available);
  EXPECT_EQ(kGood.kind, "ata");
  EXPECT_EQ(kGood.status, "GOOD");
  EXPECT_EQ(kGood.temperature_c, 38);
  EXPECT_EQ(kGood.power_on_hours, 2U);
  EXPECT_EQ(kGood.media_errors, 0U);
  EXPECT_FALSE(kGood.wear_available);
  EXPECT_FALSE(kGood.crc_available);

  const tauriel::DiskHealth kWear = DiskHealthReader::ParseUdisksAtaSmart(
      true, 1700000000, false, 0, 0, 311.15, 7200, 8);
  EXPECT_TRUE(kWear.wear_available);
  EXPECT_EQ(kWear.percent_used, 8);
  const tauriel::DiskHealth kCrc = DiskHealthReader::ParseUdisksAtaSmart(
      true, 1700000000, false, 0, 0, 311.15, 7200, 8, 3, true);
  EXPECT_TRUE(kCrc.crc_available);
  EXPECT_EQ(kCrc.crc_errors, 3U);
  const tauriel::DiskHealth kWorn = DiskHealthReader::ParseUdisksAtaSmart(
      true, 1700000000, false, 0, 0, 311.15, 7200, 100);
  EXPECT_EQ(kWorn.status, "CAUTION");
  EXPECT_FALSE(DiskHealthReader::ParseUdisksAtaSmart(false, 1, false, 0, 0,
                                                     311.15, 7200, 8)
                   .wear_available);

  // No SMART support or no updated sample must stay unavailable, never GOOD.
  EXPECT_FALSE(
      DiskHealthReader::ParseUdisksAtaSmart(false, 1, false, 0, 0, 311.15, 7200)
          .available);
  EXPECT_FALSE(
      DiskHealthReader::ParseUdisksAtaSmart(true, 0, false, 0, 0, 311.15, 7200)
          .available);

  const auto status = [](bool failing, int failing_attrs,
                         std::int64_t bad_sectors) {
    return DiskHealthReader::ParseUdisksAtaSmart(
               true, 1, failing, failing_attrs, bad_sectors, 311.15, 3600)
        .status;
  };
  EXPECT_EQ(status(true, 0, 0), "BAD");
  EXPECT_EQ(status(false, 2, 0), "CAUTION");
  EXPECT_EQ(status(false, 0, 4), "CAUTION");
  EXPECT_EQ(status(false, -1, -1), "GOOD");
}

TEST(DiskHealth, UdisksBoundaryMapping) {
  const tauriel::DiskHealth kNvmeCaution = DiskHealthReader::ParseUdisksSmart(
      {"unknown_warning"}, 273, 10, 10, 0, 0, 0);
  EXPECT_EQ(kNvmeCaution.temperature_c, 0);
  EXPECT_EQ(kNvmeCaution.status, "CAUTION");

  const tauriel::DiskHealth kGood =
      DiskHealthReader::ParseUdisksSmart({}, 274, 11, 10, 99, 0, 0);
  EXPECT_EQ(kGood.temperature_c, 1);
  EXPECT_EQ(kGood.status, "GOOD");

  const tauriel::DiskHealth kClamped =
      DiskHealthReader::ParseUdisksSmart({}, 300, 10, 10, 250, 0, 0);
  EXPECT_EQ(kClamped.percent_used, 100);
  EXPECT_EQ(kClamped.status, "CAUTION");

  const tauriel::DiskHealth kAta = DiskHealthReader::ParseUdisksAtaSmart(
      true, 1, false, 0, -1, 310.15, 3599);
  EXPECT_TRUE(kAta.available);
  EXPECT_EQ(kAta.temperature_c, 37);
  EXPECT_EQ(kAta.power_on_hours, 0U);
  EXPECT_EQ(kAta.media_errors, 0U);
  EXPECT_EQ(kAta.status, "GOOD");

  const tauriel::DiskHealth kCold = DiskHealthReader::ParseUdisksAtaSmart(
      true, 1, false, 0, 0, 0.0, 3600 * 5);
  EXPECT_EQ(kCold.temperature_c, 0);
  EXPECT_EQ(kCold.power_on_hours, 5U);
}

}  // namespace
