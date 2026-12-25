#include "tauriel/hardware/disk_info.hpp"

#include <gtest/gtest.h>

#include "tauriel/hardware/disk_health.hpp"

namespace {

using tauriel::DiskHealthReader;
using tauriel::DiskInfoReader;

TEST(DiskInfo, StandardClassification) {
  EXPECT_EQ(DiskInfoReader::DiskStandard(
                "nvme", "/sys/devices/pci0000:00/0000:01:00.0/nvme/nvme0"),
            "NVMe");
  EXPECT_EQ(DiskInfoReader::DiskStandard(
                "sd",
                "/sys/devices/pci0000:00/0000:00:1f.2/ata1/host0/target0:0:0/"
                "0:0:0:0"),
            "ATA");
  EXPECT_EQ(DiskInfoReader::DiskStandard("ahci", ""), "ATA");
  EXPECT_EQ(DiskInfoReader::DiskStandard(
                "sd",
                "/sys/devices/pci0000:00/0000:00:14.0/usb1/1-1/1-1:1.0/"
                "host2/target2:0:0/2:0:0:0"),
            "SCSI");
  EXPECT_EQ(DiskInfoReader::DiskStandard("mmcblk", ""), "MMC");
  EXPECT_EQ(DiskInfoReader::DiskStandard("", ""), "n/a");
}

TEST(DiskInfo, FeatureList) {
  EXPECT_EQ(DiskInfoReader::FormatDiskFeatures("pcie", true, true, true),
            "PCIE · TRIM · WRITE CACHE · HMB");
  EXPECT_EQ(DiskInfoReader::FormatDiskFeatures("sata", true, false, false),
            "SATA · TRIM");
  EXPECT_EQ(DiskInfoReader::FormatDiskFeatures("", false, false, false), "");
  EXPECT_EQ(DiskInfoReader::FormatDiskFeatures("usb", false, true, false),
            "USB · WRITE CACHE");
  EXPECT_EQ(DiskInfoReader::FormatDiskFeatures("", false, false, true), "HMB");
}

TEST(DiskInfo, NandFlashTypeParsing) {
  const std::string kQlc =
      "Model      : KINGSTON SNV2S1000G\n"
      "Controller : SM2267XT\n"
      "Bank00: 0x89,0xd3,0xac,0x32 - Intel 144L(N38A) QLC  \n"
      "Bank01: 0x89,0xd3,0xac,0x32 - Intel 144L(N38A) QLC\n";
  EXPECT_EQ(DiskInfoReader::ParseNandFlashType(kQlc), "QLC");
  EXPECT_EQ(
      DiskInfoReader::ParseNandFlashType("Bank00: ... - Kioxia BiCS5 TLC\n"),
      "TLC");
  EXPECT_EQ(DiskInfoReader::ParseNandFlashType("Bank00: ... - Micron MLC\r\n"),
            "MLC");
  EXPECT_EQ(DiskInfoReader::ParseNandFlashType("Bank00: ... - unknown\n"), "");
  EXPECT_EQ(DiskInfoReader::ParseNandFlashType("Model: TLC SSD\n"), "");
  EXPECT_EQ(DiskInfoReader::ParseNandFlashType(""), "");
}

TEST(DiskInfo, MoreStandardClassifications) {
  EXPECT_EQ(DiskInfoReader::DiskStandard("virtio_blk", ""), "VirtIO");
  EXPECT_EQ(DiskInfoReader::DiskStandard("ata_piix", ""), "ATA");
  EXPECT_EQ(DiskInfoReader::DiskStandard("sr", ""), "SCSI");
  EXPECT_EQ(DiskInfoReader::DiskStandard(
                "sd", "/sys/devices/pci0000:00/ata1/host0/target0:0:0/0:0:0:0"),
            "ATA");
}

TEST(DiskInfo, RotationRateFormatting) {
  EXPECT_EQ(DiskInfoReader::FormatRotationRate(7200), "7200 RPM");
  EXPECT_TRUE(DiskInfoReader::FormatRotationRate(0).empty());
  EXPECT_TRUE(DiskInfoReader::FormatRotationRate(-1).empty());
}

TEST(DiskInfo, LiveReaderWellFormed) {
  const std::vector<std::string> kDisks = DiskInfoReader::ListWholeDisks();
  const tauriel::DiskInfo kInfo = DiskInfoReader::GetDiskInfo();
  if (kDisks.empty()) {
    EXPECT_TRUE(kInfo.device.empty());
    return;
  }
  EXPECT_EQ(kInfo.device, kDisks.front());
  EXPECT_FALSE(kInfo.standard.empty());
  EXPECT_FALSE(kInfo.features.empty());
  EXPECT_TRUE(kInfo.nand_type.empty() || kInfo.nand_type == "SLC" ||
              kInfo.nand_type == "MLC" || kInfo.nand_type == "TLC" ||
              kInfo.nand_type == "QLC" || kInfo.nand_type == "PLC");
  for (const std::string* field :
       {&kInfo.driver, &kInfo.serial, &kInfo.firmware, &kInfo.standard,
        &kInfo.features, &kInfo.nand_type}) {
    if (field->empty()) {
      continue;
    }
    EXPECT_EQ(field->find_first_not_of(" \t\r\n"), 0U) << *field;
    EXPECT_EQ(field->find_last_not_of(" \t\r\n"), field->size() - 1) << *field;
  }
}

TEST(DiskInfo, UnknownDeviceYieldsEmptyInfoAndHealth) {
  const tauriel::DiskInfo kInfo = DiskInfoReader::GetDiskInfo("tauriel-nope");
  EXPECT_TRUE(kInfo.device.empty());
  EXPECT_TRUE(kInfo.standard.empty());
  EXPECT_TRUE(kInfo.features.empty());

  const tauriel::DiskHealth kHealth =
      DiskHealthReader::GetDiskHealth("tauriel-nope");
  EXPECT_FALSE(kHealth.available);
  EXPECT_EQ(kHealth.status, "n/a");
  EXPECT_TRUE(kHealth.kind.empty());

  const std::vector<std::string> kDisks = DiskInfoReader::ListWholeDisks();
  if (!kDisks.empty()) {
    EXPECT_EQ(DiskInfoReader::GetDiskInfo(kDisks.front()).device,
              kDisks.front());
  }
}

}  // namespace
