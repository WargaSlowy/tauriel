#include "tauriel/monitoring/storage/storage_monitor.hpp"

#include <gtest/gtest.h>

#include "tauriel/hardware/disk_info.hpp"
#include "tauriel/monitoring/network/network_monitor.hpp"
#include "test_helpers.hpp"

namespace {

using tauriel::DiskInfoReader;
using tauriel::StorageMonitor;
using tauriel_test::MakeTempRoot;
using tauriel_test::WriteTextFile;

TEST(StatefulIo, RatesPrimeToZeroThenNonNegative) {
  tauriel::StorageMonitor storage;
  tauriel::NetworkMonitor network;
  const tauriel::IoRate kDiskFirst = storage.GetDiskIo();
  EXPECT_EQ(kDiskFirst.read_mb_s, 0.0);
  EXPECT_EQ(kDiskFirst.write_mb_s, 0.0);
  EXPECT_EQ(kDiskFirst.util_percent, 0.0);
  const tauriel::NetRate kNetFirst = network.GetNetworkIo();
  EXPECT_EQ(kNetFirst.rx_mb_s, 0.0);
  EXPECT_EQ(kNetFirst.tx_mb_s, 0.0);

  usleep(150000);
  const tauriel::IoRate kDiskSecond = storage.GetDiskIo();
  EXPECT_EQ(kDiskSecond.device, kDiskFirst.device);
  EXPECT_GE(kDiskSecond.read_mb_s, 0.0);
  EXPECT_GE(kDiskSecond.write_mb_s, 0.0);
  EXPECT_GE(kDiskSecond.util_percent, 0.0);
  EXPECT_LE(kDiskSecond.util_percent, 100.0);
  if (kDiskFirst.device.empty()) {
    // No whole disk visible (VM): rates stay zero, never invented.
    EXPECT_EQ(kDiskSecond.read_mb_s, 0.0);
    EXPECT_EQ(kDiskSecond.write_mb_s, 0.0);
  }

  const tauriel::NetRate kNetSecond = network.GetNetworkIo();
  EXPECT_EQ(kNetSecond.interface, kNetFirst.interface);
  EXPECT_GE(kNetSecond.rx_mb_s, 0.0);
  EXPECT_GE(kNetSecond.tx_mb_s, 0.0);
  if (kNetFirst.interface.empty()) {
    EXPECT_EQ(kNetSecond.rx_mb_s, 0.0);
    EXPECT_EQ(kNetSecond.tx_mb_s, 0.0);
  }
}

TEST(StatefulIo, DiskDeviceSwitchRePrimes) {
  tauriel::StorageMonitor info;
  const std::vector<std::string> kDisks = DiskInfoReader::ListWholeDisks();
  if (kDisks.empty()) {
    return;  // VM without a whole disk: nothing to switch to
  }
  info.SetDiskDevice(kDisks.front());
  const tauriel::IoRate kFirst = info.GetDiskIo();
  EXPECT_EQ(kFirst.device, kDisks.front());
  EXPECT_EQ(kFirst.read_mb_s, 0.0);   // re-primed, never a cross-device
  EXPECT_EQ(kFirst.write_mb_s, 0.0);  // delta

  info.SetDiskDevice("zzz_not_a_real_disk");
  const tauriel::IoRate kInvalid = info.GetDiskIo();
  EXPECT_EQ(kInvalid.device, kDisks.front());  // invalid falls back to auto
  EXPECT_EQ(kInvalid.read_mb_s, 0.0);          // re-primed again

  info.SetDiskDevice("");
  const tauriel::IoRate kAuto = info.GetDiskIo();
  EXPECT_EQ(kAuto.device, kDisks.front());
  EXPECT_EQ(kAuto.read_mb_s, 0.0);
}

TEST(DiskUsage, RootSplitAddsUpAndBadPathIsZero) {
  const tauriel::DiskUsage kRoot = StorageMonitor::GetDiskUsage("/");
  EXPECT_GE(kRoot.used_percent, 0.0);
  EXPECT_LE(kRoot.used_percent, 100.0);
  EXPECT_GE(kRoot.free_percent, 0.0);
  EXPECT_GE(kRoot.system_percent, 0.0);
  EXPECT_NEAR(kRoot.used_percent + kRoot.free_percent + kRoot.system_percent,
              100.0, 0.5);
  EXPECT_FALSE(kRoot.fstype.empty());
  EXPECT_GE(kRoot.total_gb, 0);

  const tauriel::DiskUsage kBad = StorageMonitor::GetDiskUsage("/no/such/path");
  EXPECT_EQ(kBad.used_percent, 0.0);
  EXPECT_EQ(kBad.free_percent, 0.0);
  EXPECT_EQ(kBad.system_percent, 0.0);
  EXPECT_EQ(kBad.fstype, "n/a");
  EXPECT_EQ(kBad.total_gb, 0);
}

TEST(DiskstatsParser, ParsesCountersAndRejectsGarbage) {
  const std::string kLine =
      " 259       0 nvme0n1 123 0 4567 89 10 0 8901 23 0 100 200";
  const auto kParsed = StorageMonitor::ParseDiskstatsLine(kLine, "nvme0n1");
  ASSERT_TRUE(kParsed.has_value());
  EXPECT_EQ(kParsed->read_sectors, 4567U);
  EXPECT_EQ(kParsed->written_sectors, 8901U);
  EXPECT_EQ(kParsed->io_ms, 100U);

  EXPECT_FALSE(StorageMonitor::ParseDiskstatsLine(kLine, "sda").has_value());
  EXPECT_FALSE(
      StorageMonitor::ParseDiskstatsLine("short line", "sda").has_value());
  EXPECT_FALSE(StorageMonitor::ParseDiskstatsLine("", "sda").has_value());
}

TEST(DiskstatsParser, ListContainsEveryWholeDisk) {
  const auto kCounters = StorageMonitor::ListDiskCounters();
  ASSERT_FALSE(kCounters.empty());
  for (const std::string& disk : DiskInfoReader::ListWholeDisks()) {
    EXPECT_TRUE(kCounters.contains(disk)) << disk;
  }
}

TEST(LargeDirectories, SortsImmediateSubdirsAndAggregatesRecursive) {
  const std::string kRoot = MakeTempRoot();
  ASSERT_FALSE(kRoot.empty());
  std::filesystem::create_directories(kRoot + "/big/nested");
  std::filesystem::create_directories(kRoot + "/small");
  std::filesystem::create_directories(kRoot + "/empty");
  WriteTextFile(kRoot + "/big/a.bin", std::string(2 * 1024 * 1024, 'a'));
  WriteTextFile(kRoot + "/big/nested/b.bin", std::string(1024 * 1024, 'b'));
  WriteTextFile(kRoot + "/small/c.bin", std::string(64 * 1024, 'c'));
  WriteTextFile(kRoot + "/root-file.bin", std::string(32 * 1024, 'd'));
  std::filesystem::create_symlink(kRoot + "/big", kRoot + "/link-to-big");

  const tauriel::DirectoryScanResult kScan =
      StorageMonitor::ScanLargestDirectories(kRoot, 2);
  EXPECT_TRUE(kScan.readable);
  EXPECT_FALSE(kScan.cancelled);
  EXPECT_TRUE(kScan.error.empty());
  ASSERT_EQ(kScan.directories.size(), 2U);
  EXPECT_EQ(kScan.directories[0].path, kRoot + "/big");
  EXPECT_EQ(kScan.directories[0].files, 2U);
  EXPECT_GE(kScan.directories[0].bytes, 3 * 1024 * 1024);
  EXPECT_EQ(kScan.directories[1].path, kRoot + "/small");
  EXPECT_EQ(kScan.directories[1].files, 1U);
  EXPECT_GT(kScan.directories[0].bytes, kScan.directories[1].bytes);
  EXPECT_GE(kScan.total_bytes,
            kScan.directories[0].bytes + kScan.directories[1].bytes);
  EXPECT_EQ(kScan.total_files, 4U);
  EXPECT_EQ(kScan.skipped, 0U);
  std::filesystem::remove_all(kRoot);
}

TEST(LargeDirectories, UnreadableAndCancelled) {
  const tauriel::DirectoryScanResult kBad =
      StorageMonitor::ScanLargestDirectories("/no/such/tauriel-directory");
  EXPECT_FALSE(kBad.readable);
  EXPECT_FALSE(kBad.error.empty());
  EXPECT_TRUE(kBad.directories.empty());

  const std::string kRoot = MakeTempRoot();
  ASSERT_FALSE(kRoot.empty());
  WriteTextFile(kRoot + "/f.bin", "x");
  std::atomic_bool cancel{true};
  const tauriel::DirectoryScanResult kCancelled =
      StorageMonitor::ScanLargestDirectories(kRoot, 10, &cancel);
  EXPECT_TRUE(kCancelled.cancelled);
  EXPECT_TRUE(kCancelled.directories.empty());
  std::filesystem::remove_all(kRoot);
}

TEST(LargeDirectories, FileRootAndPreCancelled) {
  const std::string kRoot = MakeTempRoot();
  ASSERT_FALSE(kRoot.empty());
  const std::string kFile = kRoot + "/file.txt";
  WriteTextFile(kFile, "x");

  const tauriel::DirectoryScanResult kNotDir =
      StorageMonitor::ScanLargestDirectories(kFile);
  EXPECT_FALSE(kNotDir.readable);
  EXPECT_NE(kNotDir.error.find("is not a directory"), std::string::npos);

  std::atomic_bool cancel{true};
  const tauriel::DirectoryScanResult kCancelled =
      StorageMonitor::ScanLargestDirectories(kRoot, 10, &cancel);
  EXPECT_TRUE(kCancelled.cancelled);
  EXPECT_TRUE(kCancelled.directories.empty());
  std::filesystem::remove_all(kRoot);
}

TEST(LargeDirectories, TiesSortByPathAndZeroLimitKeepsAll) {
  const std::string kRoot = MakeTempRoot();
  ASSERT_FALSE(kRoot.empty());
  std::filesystem::create_directories(kRoot + "/zeta");
  std::filesystem::create_directories(kRoot + "/alpha");
  WriteTextFile(kRoot + "/zeta/a.bin", std::string(4096, 'z'));
  WriteTextFile(kRoot + "/alpha/a.bin", std::string(4096, 'a'));

  const tauriel::DirectoryScanResult kAll =
      StorageMonitor::ScanLargestDirectories(kRoot, 0);
  ASSERT_EQ(kAll.directories.size(), 2U);
  EXPECT_EQ(kAll.directories[0].path, kRoot + "/alpha");
  EXPECT_EQ(kAll.directories[1].path, kRoot + "/zeta");
  EXPECT_EQ(kAll.total_files, 2U);
  std::filesystem::remove_all(kRoot);
}

TEST(MountedFilesystems, RootPresentAndPseudoFiltered) {
  const std::vector<tauriel::MountedFilesystem> kMounts =
      StorageMonitor::ListMountedFilesystems();
  ASSERT_FALSE(kMounts.empty());
  bool saw_root = false;
  for (const tauriel::MountedFilesystem& m : kMounts) {
    EXPECT_FALSE(m.device.empty());
    EXPECT_FALSE(m.mount.empty());
    EXPECT_FALSE(m.fstype.empty());
    EXPECT_GE(m.total_bytes, 0);
    EXPECT_GE(m.used_bytes, 0);
    EXPECT_GE(m.avail_bytes, 0);
    EXPECT_FALSE(m.mount.starts_with("/proc/")) << m.mount;
    EXPECT_FALSE(m.mount.starts_with("/sys/")) << m.mount;
    EXPECT_NE(m.fstype, "proc");
    EXPECT_NE(m.fstype, "sysfs");
    EXPECT_NE(m.fstype, "cgroup2");
    if (m.mount == "/") {
      saw_root = true;
      EXPECT_GT(m.total_bytes, 0);
      EXPECT_GT(m.avail_bytes, 0);
    }
  }
  EXPECT_TRUE(saw_root);
}

}  // namespace
