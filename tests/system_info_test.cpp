// GoogleTest suite for SystemInfo: pure parsers, delta/prime invariants,
// and real /proc|/sys readers. Absent hardware must yield empty/unavailable
// values, never fabricated numbers. Provided by GTest::gtest_main.
#include "system_info.hpp"

#include <gtest/gtest.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace {

using tauriel::DistroInfo;
using tauriel::StartupApp;
using tauriel::SystemInfo;

std::string MakeTempRoot();
void WriteTextFile(const std::string& path, const std::string& content);

TEST(SelectPackageManager, FamilyMapping) {
  struct Case {
    std::string id;
    std::string id_like;
    std::string_view want;
  };
  const std::vector<Case> kCases = {
      {.id = "arch", .id_like = "", .want = "pacman"},
      {.id = "endeavouros", .id_like = "arch", .want = "pacman"},
      {.id = "manjaro", .id_like = "", .want = "pacman"},
      {.id = "artix", .id_like = "arch", .want = "pacman"},
      {.id = "debian", .id_like = "", .want = "dpkg"},
      {.id = "ubuntu", .id_like = "debian", .want = "dpkg"},
      {.id = "linuxmint", .id_like = "ubuntu debian", .want = "dpkg"},
      {.id = "pop", .id_like = "ubuntu debian", .want = "dpkg"},
      {.id = "fedora", .id_like = "", .want = "rpm"},
      {.id = "rhel", .id_like = "fedora", .want = "rpm"},
      {.id = "centos", .id_like = "rhel fedora", .want = "rpm"},
      {.id = "opensuse-leap", .id_like = "suse opensuse", .want = "rpm"},
      {.id = "opensuse-tumbleweed", .id_like = "", .want = "rpm"},
      {.id = "gentoo", .id_like = "", .want = ""},
      {
          .id = "alpine",
          .id_like = "",
          .want = "",
      },  // apk unsupported: honest empty, not a guess
      {.id = "", .id_like = "", .want = ""},
  };
  for (const Case& c : kCases) {
    EXPECT_EQ(SystemInfo::SelectPackageManager(c.id, c.id_like), c.want)
        << "id=" << c.id << " id_like=" << c.id_like;
  }
}

TEST(ParseOsRelease, QuotedValues) {
  const DistroInfo kD = SystemInfo::ParseOsRelease(
      "NAME=\"EndeavourOS\"\nID=endeavouros\nID_LIKE=arch\n"
      "PRETTY_NAME=\"EndeavourOS\"\n");
  EXPECT_EQ(kD.id, "endeavouros");
  EXPECT_EQ(kD.id_like, "arch");
  EXPECT_EQ(kD.pretty_name, "EndeavourOS");
  EXPECT_TRUE(kD.package_tool.empty());
}

TEST(ParseOsRelease, UnquotedAndPartial) {
  const DistroInfo kD =
      SystemInfo::ParseOsRelease("ID=ubuntu\nPRETTY_NAME=Ubuntu 24.04 LTS\n");
  EXPECT_EQ(kD.id, "ubuntu");
  EXPECT_EQ(kD.pretty_name, "Ubuntu 24.04 LTS");
  EXPECT_TRUE(kD.id_like.empty());
}

TEST(ParseOsRelease, GarbageYieldsEmpty) {
  const DistroInfo kEmpty = SystemInfo::ParseOsRelease("");
  EXPECT_TRUE(kEmpty.id.empty());
  EXPECT_TRUE(kEmpty.pretty_name.empty());
  const DistroInfo kNoise =
      SystemInfo::ParseOsRelease("no equals\n# comment\n");
  EXPECT_TRUE(kNoise.id.empty());
  EXPECT_TRUE(kNoise.id_like.empty());
}

TEST(ParseProcStat, ValidLine) {
  tauriel::ProcStat ps{};
  EXPECT_TRUE(SystemInfo::ParseProcStat(
      "1234 (web content) S 1 1 1 0 -1 4194304 100 0 0 0 10 20 0 0 20 0 "
      "1 0 1 1000000 500 0 0 0 0 0 0 0 0 0 0 0 0 0",
      ps));
  EXPECT_EQ(ps.comm, "web content");
  EXPECT_EQ(ps.ppid, 1);
  EXPECT_EQ(ps.utime, 10);
  EXPECT_EQ(ps.stime, 20);
  EXPECT_EQ(ps.start_time, 1U);
}

TEST(ParseProcStat, CommKeepsInnerParens) {
  tauriel::ProcStat ps{};
  EXPECT_TRUE(SystemInfo::ParseProcStat(
      "42 (a (b)) R 7 0 0 0 -1 4194592 0 0 0 0 900000 100", ps));
  EXPECT_EQ(ps.comm, "a (b)");
  EXPECT_EQ(ps.ppid, 7);
  EXPECT_EQ(ps.utime, 900000);
  EXPECT_EQ(ps.stime, 100);
}

TEST(ParseProcStat, RejectsMalformed) {
  tauriel::ProcStat ps{};
  EXPECT_FALSE(SystemInfo::ParseProcStat("garbage", ps));
  EXPECT_FALSE(SystemInfo::ParseProcStat("", ps));
  EXPECT_FALSE(SystemInfo::ParseProcStat("1 (x) S 1 1", ps));
}

TEST(ParseProcStat, NonNumericPpidDegradesToZero) {
  tauriel::ProcStat ps{};
  EXPECT_TRUE(
      SystemInfo::ParseProcStat("1 (n) S x 0 0 0 0 0 0 0 0 0 100 200", ps));
  EXPECT_EQ(ps.ppid, 0);
  EXPECT_EQ(ps.utime, 100);
  EXPECT_EQ(ps.stime, 200);
}

TEST(StatefulCpu, FirstSampleIsZeroThenBounded) {
  tauriel::SystemInfo info;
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

TEST(StatefulIo, RatesPrimeToZeroThenNonNegative) {
  tauriel::SystemInfo info;
  const tauriel::IoRate kDiskFirst = info.GetDiskIo();
  EXPECT_EQ(kDiskFirst.read_mb_s, 0.0);
  EXPECT_EQ(kDiskFirst.write_mb_s, 0.0);
  EXPECT_EQ(kDiskFirst.util_percent, 0.0);
  const tauriel::NetRate kNetFirst = info.GetNetworkIo();
  EXPECT_EQ(kNetFirst.rx_mb_s, 0.0);
  EXPECT_EQ(kNetFirst.tx_mb_s, 0.0);

  usleep(150000);
  const tauriel::IoRate kDiskSecond = info.GetDiskIo();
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

  const tauriel::NetRate kNetSecond = info.GetNetworkIo();
  EXPECT_EQ(kNetSecond.interface, kNetFirst.interface);
  EXPECT_GE(kNetSecond.rx_mb_s, 0.0);
  EXPECT_GE(kNetSecond.tx_mb_s, 0.0);
  if (kNetFirst.interface.empty()) {
    EXPECT_EQ(kNetSecond.rx_mb_s, 0.0);
    EXPECT_EQ(kNetSecond.tx_mb_s, 0.0);
  }
}

TEST(StatefulIo, DiskDeviceSwitchRePrimes) {
  tauriel::SystemInfo info;
  const std::vector<std::string> kDisks = tauriel::SystemInfo::ListWholeDisks();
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

TEST(MemoryUsage, PercentagesAreConsistent) {
  const tauriel::MemoryUsage kM = SystemInfo::GetMemoryUsage();
  EXPECT_GT(kM.total_gb, 0.0);
  EXPECT_GE(kM.used_percent, 0.0);
  EXPECT_LE(kM.used_percent, 100.0);
  EXPECT_GE(kM.free_percent, 0.0);
  EXPECT_LE(kM.free_percent, 100.0);
  EXPECT_GE(kM.cached_percent, 0.0);
  EXPECT_LE(kM.cached_percent, 100.0);
  EXPECT_GE(kM.buffers_percent, 0.0);
  EXPECT_LE(kM.buffers_percent, 100.0);
  EXPECT_GE(kM.swap_percent, 0.0);
  EXPECT_LE(kM.swap_percent, 100.0);
  EXPECT_NEAR(kM.used_percent + kM.free_percent + kM.cached_percent, 100.0,
              0.5);
}

TEST(DiskUsage, RootSplitAddsUpAndBadPathIsZero) {
  const tauriel::DiskUsage kRoot = SystemInfo::GetDiskUsage("/");
  EXPECT_GE(kRoot.used_percent, 0.0);
  EXPECT_LE(kRoot.used_percent, 100.0);
  EXPECT_GE(kRoot.free_percent, 0.0);
  EXPECT_GE(kRoot.system_percent, 0.0);
  EXPECT_NEAR(kRoot.used_percent + kRoot.free_percent + kRoot.system_percent,
              100.0, 0.5);
  EXPECT_FALSE(kRoot.fstype.empty());
  EXPECT_GE(kRoot.total_gb, 0);

  const tauriel::DiskUsage kBad = SystemInfo::GetDiskUsage("/no/such/path");
  EXPECT_EQ(kBad.used_percent, 0.0);
  EXPECT_EQ(kBad.free_percent, 0.0);
  EXPECT_EQ(kBad.system_percent, 0.0);
  EXPECT_EQ(kBad.fstype, "n/a");
  EXPECT_EQ(kBad.total_gb, 0);
}

TEST(KernelReaders, UptimeLoadAndKernelPresent) {
  EXPECT_FALSE(SystemInfo::GetUptime().empty());
  EXPECT_FALSE(SystemInfo::GetKernel().empty());
  const tauriel::LoadAverage kLoad = SystemInfo::GetLoad();
  EXPECT_GE(kLoad.m1, 0.0);
  EXPECT_GE(kLoad.m5, 0.0);
  EXPECT_GE(kLoad.m15, 0.0);
}

TEST(Distro, DetectsToolAndPackages) {
  const DistroInfo kDistro = SystemInfo::GetDistro();
  EXPECT_FALSE(kDistro.package_tool.empty());  // running on a known distro
  EXPECT_FALSE(kDistro.pretty_name.empty());

  const std::vector<tauriel::PackageInfo> kPkgs =
      SystemInfo::GetInstalledPackages();
  ASSERT_FALSE(kPkgs.empty());
  EXPECT_GT(kPkgs.size(), 100U);
  for (const tauriel::PackageInfo& p : kPkgs) {
    EXPECT_FALSE(p.name.empty());
    EXPECT_FALSE(p.version.empty());
  }
  // Second call must hit the static cache, not re-run the query.
  EXPECT_EQ(SystemInfo::GetInstalledPackages().size(), kPkgs.size());
}

TEST(Processes, DeltaFloorUniquePidsAndSelf) {
  std::vector<tauriel::ProcessInfo> first = SystemInfo::GetProcesses();
  ASSERT_FALSE(first.empty());
  // First call primes deltas: every row reports 0, not a since-boot fake.
  for (const tauriel::ProcessInfo& p : first) {
    EXPECT_EQ(p.cpu_percent, 0.0);
  }
  std::set<int> pids;
  for (const tauriel::ProcessInfo& p : first) {
    EXPECT_TRUE(pids.insert(p.pid).second) << "duplicate pid " << p.pid;
    EXPECT_FALSE(p.name.empty());
    EXPECT_GE(p.mem_percent, 0.0);
    EXPECT_LE(p.mem_percent, 100.0);
  }
  EXPECT_EQ(pids.count(getpid()), 1U);
  EXPECT_LE(first.size(), 200U);

  usleep(150000);
  const auto kBeforeSecond = std::chrono::steady_clock::now();
  std::vector<tauriel::ProcessInfo> second = SystemInfo::GetProcesses();
  ASSERT_FALSE(second.empty());
  // Per-process CPU% is per-core (htop semantics), so one busy process can
  // reach 100 * core count, not 100.
  const double kMaxCpu =
      100.0 * static_cast<double>(sysconf(_SC_NPROCESSORS_ONLN));
  for (const tauriel::ProcessInfo& p : second) {
    EXPECT_GE(p.cpu_percent, 0.0);
    EXPECT_LE(p.cpu_percent, kMaxCpu);
  }

  // Third call immediately after the second: when the whole gap stays under
  // the 50 ms floor, every row must report zero instead of a tiny-window
  // explosion. A loaded runner can exceed the floor legitimately.
  const auto kBeforeThird = std::chrono::steady_clock::now();
  std::vector<tauriel::ProcessInfo> third = SystemInfo::GetProcesses();
  ASSERT_FALSE(third.empty());
  const double kGapMs =
      std::chrono::duration<double, std::milli>(kBeforeThird - kBeforeSecond)
          .count();
  if (kGapMs < 45.0) {
    for (const tauriel::ProcessInfo& p : third) {
      EXPECT_EQ(p.cpu_percent, 0.0);
    }
  }

  bool saw_self = false;
  for (const tauriel::ProcessInfo& p : third) {
    if (p.pid == getpid()) {
      saw_self = true;
      EXPECT_EQ(p.ppid, getppid());
    }
  }
  EXPECT_TRUE(saw_self);
}

TEST(Processes, DetailForSelfGoneAndKernelThread) {
  const tauriel::ProcessDetail kSelf = SystemInfo::GetProcessDetail(getpid());
  EXPECT_TRUE(kSelf.exists);
  EXPECT_TRUE(kSelf.cmdline_readable);
  EXPECT_TRUE(kSelf.status_readable);
  EXPECT_GT(kSelf.start_time, 0U);
  EXPECT_NE(kSelf.cmdline.find("system_info_test"), std::string::npos);
  EXPECT_FALSE(kSelf.state.empty());
  EXPECT_GT(kSelf.vm_rss_kb, 0);

  EXPECT_FALSE(SystemInfo::GetProcessDetail(0).exists);
  EXPECT_FALSE(SystemInfo::GetProcessDetail(-1).exists);

  const tauriel::ProcessDetail kThread = SystemInfo::GetProcessDetail(2);
  EXPECT_TRUE(kThread.exists);
  EXPECT_TRUE(kThread.cmdline.empty());

  bool found_self = false;
  for (const tauriel::ProcessChild& child :
       SystemInfo::GetChildren(getppid())) {
    if (child.pid == getpid()) {
      found_self = true;
    }
  }
  EXPECT_TRUE(found_self);
}

TEST(Processes, DetailForMissingPositivePidIsGone) {
  const tauriel::ProcessDetail kGone = SystemInfo::GetProcessDetail(2147483647);
  EXPECT_FALSE(kGone.exists);
  EXPECT_FALSE(kGone.cmdline_readable);
  EXPECT_TRUE(SystemInfo::GetChildren(2147483647).empty());
}

TEST(Processes, ResourceHeavyThresholds) {
  auto is_heavy = [](double cpu, double mem) {
    tauriel::ProcessInfo process;
    process.cpu_percent = cpu;
    process.mem_percent = mem;
    return SystemInfo::IsResourceHeavy(process);
  };
  EXPECT_FALSE(is_heavy(0.0, 0.0));
  EXPECT_FALSE(is_heavy(tauriel::kHeavyProcessCpuPercent - 0.1,
                        tauriel::kHeavyProcessMemPercent - 0.1));
  EXPECT_TRUE(is_heavy(tauriel::kHeavyProcessCpuPercent, 0.0));
  EXPECT_TRUE(is_heavy(0.0, tauriel::kHeavyProcessMemPercent));
  EXPECT_TRUE(is_heavy(150.0, 0.0));
}

TEST(CpuStaticInfo, ParsesValuesAndSkipsColonTerminatedLines) {
  // A colon as the last character (seen on CI runners' cpuinfo) must be
  // skipped, never a substr() out_of_range crash.
  const tauriel::CpuStaticInfo kInfo = SystemInfo::ParseCpuInfo(
      "processor\t: 0\n"
      "bugs\t\t:\n"
      "vendor_id\t: GenuineIntel\n"
      "model name\t: Test CPU 9000\n");
  EXPECT_EQ(kInfo.model, "Test CPU 9000");
  EXPECT_EQ(kInfo.vendor, "GenuineIntel");
}

TEST(CpuStaticInfo, MissingVendorIsUnknown) {
  const tauriel::CpuStaticInfo kInfo =
      SystemInfo::ParseCpuInfo("model name : ARMv8 Processor rev 4\n");
  EXPECT_EQ(kInfo.model, "ARMv8 Processor rev 4");
  EXPECT_EQ(kInfo.vendor, "unknown");
}

TEST(CpuStaticInfo, CountsLogicalCores) {
  const tauriel::CpuStaticInfo kInfo = SystemInfo::ParseCpuInfo(
      "processor\t: 0\n"
      "model name\t: Test CPU\n"
      "processor\t: 1\n"
      "processor\t: 2\n"
      "processor\t: 3\n");
  EXPECT_EQ(kInfo.core_count, 4);
}

TEST(CpuStaticInfo, ZeroCoresWhenNoProcessorLines) {
  const tauriel::CpuStaticInfo kInfo =
      SystemInfo::ParseCpuInfo("model name : Test CPU\n");
  EXPECT_EQ(kInfo.core_count, 0);
}

TEST(CpuStaticInfo, ArmFallbackKeysAndFirstWins) {
  const tauriel::CpuStaticInfo kHardware = SystemInfo::ParseCpuInfo(
      "processor\t: 0\n"
      "Hardware\t: BCM2835\n"
      "model name\t: Later Model\n");
  EXPECT_EQ(kHardware.model, "BCM2835");
  EXPECT_EQ(kHardware.core_count, 1);

  const tauriel::CpuStaticInfo kProcessor = SystemInfo::ParseCpuInfo(
      "Processor\t: ARMv7 Processor rev 4\n"
      "processor\t: 0\n"
      "processor\t: 1\n");
  EXPECT_EQ(kProcessor.model, "ARMv7 Processor rev 4");
  EXPECT_EQ(kProcessor.core_count, 2);
}

TEST(SystemReaders, ShellFromEnvOrNA) {
  const std::string kShell = SystemInfo::GetShell();
  // Either a basename from $SHELL or "n/a" when unset.
  EXPECT_FALSE(kShell.empty());
  EXPECT_EQ(kShell.find('/'), std::string::npos);  // basename only
}

TEST(CpuReaders, StaticInfoCachesSensorsHonest) {
  const tauriel::CpuStaticInfo kCpu = SystemInfo::GetCpuStaticInfo();
  EXPECT_FALSE(kCpu.model.empty());
  EXPECT_FALSE(kCpu.vendor.empty());
  EXPECT_FALSE(kCpu.architecture.empty());
  EXPECT_GE(kCpu.max_freq_mhz, 0);
  // Static info caches: second call returns the same values.
  EXPECT_EQ(SystemInfo::GetCpuStaticInfo().model, kCpu.model);
  EXPECT_EQ(SystemInfo::GetCpuStaticInfo().max_freq_mhz, kCpu.max_freq_mhz);

  const std::vector<tauriel::CpuTemperature> kTemps =
      SystemInfo::GetCpuTemperature();
  for (const tauriel::CpuTemperature& t : kTemps) {
    EXPECT_FALSE(t.label.empty());
    EXPECT_GT(t.celsius, -100.0);
    EXPECT_LT(t.celsius, 200.0);
  }

  const std::vector<double> kFreqs = SystemInfo::GetPerCoreFrequency();
  for (double mhz : kFreqs) {
    EXPECT_GT(mhz, 0.0);
  }

  const tauriel::ThrottlingInfo kThrottle = SystemInfo::GetThrottling();
  // Sensor availability is stable between two immediate calls.
  EXPECT_EQ(SystemInfo::GetThrottling().available, kThrottle.available);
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
      SystemInfo::GetCpuTemperature(kRoot);
  ASSERT_EQ(kTemps.size(), 2U);
  EXPECT_EQ(kTemps[0].label, "pkg");
  EXPECT_DOUBLE_EQ(kTemps[0].celsius, 45.5);
  EXPECT_EQ(kTemps[1].label, "hwmon1");
  EXPECT_DOUBLE_EQ(kTemps[1].celsius, 50.0);
  EXPECT_TRUE(SystemInfo::GetCpuTemperature(kRoot + "/missing").empty());
  std::filesystem::remove_all(kRoot);
}

TEST(Kill, GuardsAndSignals) {
  // pid 0 would signal our own process group, pid 1 is init and self-kill
  // would take down the monitor: every guard refuses before the signal.
  EXPECT_EQ(SystemInfo::KillProcess(0, SIGTERM, 0), "pid invalid");
  EXPECT_EQ(SystemInfo::KillProcess(-1, SIGTERM, 0), "pid invalid");
  EXPECT_EQ(SystemInfo::KillProcess(1, SIGTERM, 0), "pid invalid");
  EXPECT_EQ(SystemInfo::KillProcess(getpid(), SIGTERM, 0), "pid invalid");
  EXPECT_EQ(SystemInfo::KillProcess(2147483647, SIGTERM, 1), "process gone");

  const pid_t kChild = fork();
  if (kChild == 0) {
    execlp("sleep", "sleep", "30", static_cast<char*>(nullptr));
    _exit(127);
  }
  ASSERT_GT(kChild, 0);
  const tauriel::ProcessDetail kDetail = SystemInfo::GetProcessDetail(kChild);
  ASSERT_TRUE(kDetail.exists);
  ASSERT_GT(kDetail.start_time, 0U);

  // Only SIGTERM and SIGKILL are accepted; other signals never reach kill().
  EXPECT_EQ(SystemInfo::KillProcess(kChild, SIGUSR1, kDetail.start_time),
            "signal invalid");
  // Zero start_time means the caller has no verified process instance.
  EXPECT_EQ(SystemInfo::KillProcess(kChild, SIGTERM, 0), "process changed");
  // A different process instance at the same pid must not be signalled.
  EXPECT_EQ(SystemInfo::KillProcess(kChild, SIGTERM, kDetail.start_time + 1),
            "process changed");
  int status = 0;
  EXPECT_EQ(waitpid(kChild, &status, WNOHANG), 0);  // still alive

  // SIGTERM: our child dies from the signal, waitpid proves it.
  EXPECT_TRUE(
      SystemInfo::KillProcess(kChild, SIGTERM, kDetail.start_time).empty());
  ASSERT_EQ(waitpid(kChild, &status, 0), kChild);
  EXPECT_TRUE(WIFSIGNALED(status));
  EXPECT_EQ(WTERMSIG(status), SIGTERM);

  // Reaped pid: ESRCH mapped to the pinned reason string.
  EXPECT_EQ(SystemInfo::KillProcess(kChild, SIGTERM, kDetail.start_time),
            "process gone");

  // SIGKILL: separate child, separate signal.
  const pid_t kChild2 = fork();
  if (kChild2 == 0) {
    execlp("sleep", "sleep", "30", static_cast<char*>(nullptr));
    _exit(127);
  }
  ASSERT_GT(kChild2, 0);
  const tauriel::ProcessDetail kDetail2 = SystemInfo::GetProcessDetail(kChild2);
  ASSERT_TRUE(kDetail2.exists);
  EXPECT_TRUE(
      SystemInfo::KillProcess(kChild2, SIGKILL, kDetail2.start_time).empty());
  ASSERT_EQ(waitpid(kChild2, &status, 0), kChild2);
  EXPECT_TRUE(WIFSIGNALED(status));
  EXPECT_EQ(WTERMSIG(status), SIGKILL);
}

TEST(GpuInfo, ParsesSysfsNumbers) {
  EXPECT_DOUBLE_EQ(SystemInfo::ParseGpuNumber("42\n"), 42.0);
  EXPECT_DOUBLE_EQ(SystemInfo::ParseGpuNumber("1900000000"), 1900000000.0);
  // Absent/garbage content means "n/a", never a fabricated zero.
  EXPECT_DOUBLE_EQ(SystemInfo::ParseGpuNumber(""), -1.0);
  EXPECT_DOUBLE_EQ(SystemInfo::ParseGpuNumber("\n"), -1.0);
  EXPECT_DOUBLE_EQ(SystemInfo::ParseGpuNumber("busy"), -1.0);
}

TEST(GpuInfo, RatioPercentFromByteCounts) {
  EXPECT_DOUBLE_EQ(SystemInfo::ParseGpuRatio("536870912\n", "1073741824\n"),
                   50.0);
  // Zero/missing total would divide by zero: report n/a.
  EXPECT_DOUBLE_EQ(SystemInfo::ParseGpuRatio("100", "0"), -1.0);
  EXPECT_DOUBLE_EQ(SystemInfo::ParseGpuRatio("", "1073741824"), -1.0);
  EXPECT_DOUBLE_EQ(SystemInfo::ParseGpuRatio("1", ""), -1.0);
}

TEST(GpuInfo, LiveReaderNeverFakes) {
  const tauriel::GpuInfo kGpu = SystemInfo::GetGpuInfo();
  if (!kGpu.available) {
    // No sysfs gpu_busy_percent (e.g. Intel iGPU): everything is n/a.
    EXPECT_DOUBLE_EQ(kGpu.util_percent, -1.0);
    EXPECT_TRUE(kGpu.driver.empty());
    return;
  }
  EXPECT_GE(kGpu.util_percent, 0.0);
  EXPECT_LE(kGpu.util_percent, 100.0);
  for (const double kPct : {kGpu.vram_percent, kGpu.gtt_percent}) {
    if (kPct >= 0) {
      EXPECT_GE(kPct, 0.0);
      EXPECT_LE(kPct, 100.0);
    }
  }
  if (kGpu.temp_c >= 0) {
    EXPECT_GT(kGpu.temp_c, -50.0);
    EXPECT_LT(kGpu.temp_c, 150.0);
  }
  if (kGpu.clock_mhz >= 0) {
    EXPECT_GT(kGpu.clock_mhz, 0.0);
  }
}

TEST(ParseNetTypeLabel, Mapping) {
  EXPECT_EQ(SystemInfo::ParseNetTypeLabel("1", false), "Ethernet");
  EXPECT_EQ(SystemInfo::ParseNetTypeLabel("772", false), "Loopback");
  EXPECT_EQ(SystemInfo::ParseNetTypeLabel("1", true), "Wi-Fi");
  EXPECT_EQ(SystemInfo::ParseNetTypeLabel("801", false), "801");
  EXPECT_EQ(SystemInfo::ParseNetTypeLabel("", false), "");
  EXPECT_EQ(SystemInfo::ParseNetTypeLabel("", true), "Wi-Fi");
}

TEST(ParseProcNetDev, ParsesValidLinesAndSkipsMalformed) {
  const std::string kContent =
      "Inter-|   Receive                                                |  "
      "Transmit\n"
      " face |bytes    packets errs drop fifo frame compressed multicast|bytes "
      "   packets errs drop fifo colls carrier compressed\n"
      "    lo: 100 1 0 0 0 0 0 0 200 2 0 0 0 0 0 0\n"
      "  eth0: 1000 10 0 0 0 0 0 0 2000 20 0 0 0 0 0 0\n"
      "  short: 1 2 3\n"
      "  bad: abc 1 0 0 0 0 0 0 2000 20 0 0 0 0 0 0\n";
  const std::vector<tauriel::NetCounters> kRows =
      SystemInfo::ParseProcNetDev(kContent);
  ASSERT_EQ(kRows.size(), 2U);
  EXPECT_EQ(kRows[0].interface, "lo");
  EXPECT_EQ(kRows[0].rx_bytes, 100U);
  EXPECT_EQ(kRows[0].tx_bytes, 200U);
  EXPECT_EQ(kRows[1].interface, "eth0");
  EXPECT_EQ(kRows[1].rx_bytes, 1000U);
  EXPECT_EQ(kRows[1].tx_bytes, 2000U);
  EXPECT_TRUE(SystemInfo::ParseProcNetDev("").empty());
}

TEST(ParseProcNetRoute, DefaultRouteAndUnavailableStates) {
  const std::string kHeader =
      "Iface\tDestination\tGateway \tFlags\tRefCnt\tUse\tMetric\tMask\t"
      "MTU\tWindow\tIRTT\n";
  EXPECT_FALSE(SystemInfo::ParseProcNetRoute("").available);

  const tauriel::NetConnectionStatus kConnected = SystemInfo::ParseProcNetRoute(
      kHeader +
      "wlan0\t00000000\t0101A8C0\t0003\t0\t0\t600\t00000000\t0\t0\t0\n");
  EXPECT_TRUE(kConnected.available);
  EXPECT_TRUE(kConnected.connected);
  EXPECT_EQ(kConnected.interface, "wlan0");
  EXPECT_EQ(kConnected.gateway, "192.168.1.1");

  const tauriel::NetConnectionStatus kNoDefault = SystemInfo::ParseProcNetRoute(
      kHeader +
      "wlan0\t0001A8C0\t00000000\t0001\t0\t0\t600\t00FFFFFF\t0\t0\t0\n");
  EXPECT_TRUE(kNoDefault.available);
  EXPECT_FALSE(kNoDefault.connected);
  EXPECT_TRUE(kNoDefault.interface.empty());
  EXPECT_TRUE(kNoDefault.gateway.empty());

  const tauriel::NetConnectionStatus kZeroGateway =
      SystemInfo::ParseProcNetRoute(
          kHeader +
          "eth0\t00000000\t00000000\t0001\t0\t0\t0\t00000000\t0\t0\t0\n");
  EXPECT_TRUE(kZeroGateway.available);
  EXPECT_TRUE(kZeroGateway.connected);
  EXPECT_EQ(kZeroGateway.interface, "eth0");
  EXPECT_TRUE(kZeroGateway.gateway.empty());
}

TEST(NetworkInterfaces, FixtureSamplingDeltasAndVanishedFallback) {
  const std::string kRoot = MakeTempRoot();
  ASSERT_FALSE(kRoot.empty());
  const std::string kNetDev = kRoot + "/net_dev";
  const std::string kHeader =
      "Inter-|   Receive                                                |  "
      "Transmit\n"
      " face |bytes    packets errs drop fifo frame compressed multicast|bytes "
      "   packets errs drop fifo colls carrier compressed\n";
  auto line = [](const std::string& name, std::uint64_t rx, std::uint64_t tx) {
    return "  " + name + ": " + std::to_string(rx) + " 1 0 0 0 0 0 0 " +
           std::to_string(tx) + " 1 0 0 0 0 0 0\n";
  };
  WriteTextFile(kNetDev,
                kHeader + line("eth0", 1000, 2000) + line("eth1", 5000, 6000));

  tauriel::SystemInfo info;
  info.SetNetworkInterface("eth1");
  const std::vector<tauriel::NetInterfaceInfo> kFirst =
      info.GetNetworkInterfaces(kNetDev);
  ASSERT_EQ(kFirst.size(), 2U);
  EXPECT_EQ(kFirst[0].interface, "eth0");
  EXPECT_EQ(kFirst[0].rx_bytes, 1000U);
  EXPECT_EQ(kFirst[0].tx_bytes, 2000U);
  EXPECT_EQ(kFirst[0].rx_mb_s, 0.0);
  EXPECT_EQ(kFirst[0].tx_mb_s, 0.0);
  EXPECT_EQ(kFirst[1].interface, "eth1");
  EXPECT_EQ(kFirst[1].rx_bytes, 5000U);
  EXPECT_EQ(kFirst[1].tx_bytes, 6000U);
  EXPECT_EQ(info.SelectedNetworkInterface(), "eth1");

  usleep(60000);
  WriteTextFile(kNetDev, kHeader +
                             line("eth0", 1000 + 1048576, 2000 + 2 * 1048576) +
                             line("eth1", 5000, 6000));
  const std::vector<tauriel::NetInterfaceInfo> kSecond =
      info.GetNetworkInterfaces(kNetDev);
  ASSERT_EQ(kSecond.size(), 2U);
  EXPECT_GT(kSecond[0].rx_mb_s, 0.0);
  EXPECT_GT(kSecond[0].tx_mb_s, kSecond[0].rx_mb_s);
  EXPECT_EQ(kSecond[1].rx_mb_s, 0.0);
  EXPECT_EQ(kSecond[1].tx_mb_s, 0.0);
  EXPECT_EQ(info.SelectedNetworkInterface(), "eth1");

  WriteTextFile(kNetDev,
                kHeader + line("eth0", 500, 600) + line("eth1", 5000, 6000));
  const std::vector<tauriel::NetInterfaceInfo> kReset =
      info.GetNetworkInterfaces(kNetDev);
  ASSERT_EQ(kReset.size(), 2U);
  EXPECT_EQ(kReset[0].rx_bytes, 500U);
  EXPECT_EQ(kReset[0].tx_bytes, 600U);
  EXPECT_EQ(kReset[0].rx_mb_s, 0.0);
  EXPECT_EQ(kReset[0].tx_mb_s, 0.0);

  WriteTextFile(kNetDev, kHeader + line("eth0", 1500, 1600));
  const std::vector<tauriel::NetInterfaceInfo> kVanished =
      info.GetNetworkInterfaces(kNetDev);
  ASSERT_EQ(kVanished.size(), 1U);
  EXPECT_EQ(kVanished[0].interface, "eth0");
  EXPECT_EQ(info.SelectedNetworkInterface(), "eth0");
  std::filesystem::remove_all(kRoot);
}

TEST(NetworkInterfaces, EmptyFixtureYieldsNoRows) {
  const std::string kRoot = MakeTempRoot();
  ASSERT_FALSE(kRoot.empty());
  const std::string kNetDev = kRoot + "/net_dev";
  WriteTextFile(kNetDev, "");
  tauriel::SystemInfo info;
  EXPECT_TRUE(info.GetNetworkInterfaces(kNetDev).empty());
  EXPECT_TRUE(info.SelectedNetworkInterface().empty());
  std::filesystem::remove_all(kRoot);
}

TEST(NetworkInterfaces, LiveListIncludesLoopbackWithAddress) {
  tauriel::SystemInfo info;
  const std::vector<tauriel::NetInterfaceInfo> kRows =
      info.GetNetworkInterfaces();
  ASSERT_FALSE(kRows.empty());
  bool found_lo = false;
  for (const tauriel::NetInterfaceInfo& row : kRows) {
    if (row.interface != "lo") {
      continue;
    }
    found_lo = true;
    EXPECT_FALSE(row.operstate.empty());
    bool has_loopback_ip = false;
    for (const std::string& addr : row.addresses) {
      if (addr == "127.0.0.1") {
        has_loopback_ip = true;
      }
    }
    EXPECT_TRUE(has_loopback_ip);
  }
  EXPECT_TRUE(found_lo);
}

TEST(NetworkRoute, LiveRouteReadableOnLinux) {
  EXPECT_TRUE(SystemInfo::GetNetworkRoute().available);
}

TEST(PathBase, BasenameExtraction) {
  EXPECT_EQ(SystemInfo::PathBase("../../../../bus/pci/drivers/rtw89_8852be"),
            "rtw89_8852be");
  EXPECT_EQ(SystemInfo::PathBase("../../../0000:02:00.0"), "0000:02:00.0");
  EXPECT_EQ(SystemInfo::PathBase("eth0"), "eth0");
  EXPECT_EQ(SystemInfo::PathBase(""), "");
  EXPECT_EQ(SystemInfo::PathBase("/"), "");
}

TEST(GetNetStaticInfo, LoopbackHasNoDevice) {
  const tauriel::NetStaticInfo kInfo = SystemInfo::GetNetStaticInfo("lo");
  EXPECT_EQ(kInfo.interface, "lo");
  EXPECT_EQ(kInfo.type, "Loopback");
  EXPECT_TRUE(kInfo.driver.empty());
  EXPECT_TRUE(kInfo.bus.empty());
  EXPECT_TRUE(kInfo.vendor_id.empty());
  EXPECT_TRUE(kInfo.device_id.empty());
  EXPECT_FALSE(kInfo.mac.empty());
  EXPECT_FALSE(kInfo.mtu.empty());
  EXPECT_FALSE(kInfo.operstate.empty());
}

TEST(GetNetStaticInfo, MissingInterfaceYieldsEmpty) {
  const tauriel::NetStaticInfo kInfo =
      SystemInfo::GetNetStaticInfo("tauriel-nope0");
  EXPECT_EQ(kInfo.interface, "tauriel-nope0");
  EXPECT_TRUE(kInfo.driver.empty());
  EXPECT_TRUE(kInfo.type.empty());
  EXPECT_TRUE(kInfo.bus.empty());
  EXPECT_TRUE(kInfo.mac.empty());
  EXPECT_TRUE(kInfo.speed.empty());
}

// Startup Apps fixtures. Every test gets its own temp world and puts the
// XDG env back afterwards, they all share this one process.

std::string MakeTempRoot() {
  // mkdtemp rewrites the six X's in place; a string buffer is writable
  // since C++17, so no C array is needed.
  std::string tmpl = "/tmp/tauriel-startup-XXXXXX";
  const char* made = mkdtemp(tmpl.data());
  return made == nullptr ? std::string{} : std::string{made};
}

void WriteTextFile(const std::string& path, const std::string& content) {
  std::ofstream out(path, std::ios::binary);
  ASSERT_TRUE(out) << "cannot write " << path;
  out << content;
}

std::string ReadTextFile(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream buf;
  buf << in.rdbuf();
  return buf.str();
}

// Minimal /proc/<pid>/stat line with every field the reader parses filled.
std::string ProcStatLine(int pid, const std::string& comm, int ppid,
                         std::uint64_t start_time, std::uint64_t utime = 10,
                         std::uint64_t stime = 20) {
  return std::to_string(pid) + " (" + comm + ") S " + std::to_string(ppid) +
         " 1 1 0 -1 4194304 100 0 0 0 " + std::to_string(utime) + " " +
         std::to_string(stime) + " 0 0 20 0 1 0 " + std::to_string(start_time) +
         " 1000000 500 0 0 0 0";
}

void WriteFakeProcEntry(const std::string& root, int pid,
                        const std::string& comm, int ppid,
                        std::uint64_t start_time, bool with_tail = true) {
  const std::string kDir = root + "/" + std::to_string(pid);
  std::filesystem::create_directories(kDir);
  WriteTextFile(kDir + "/stat", ProcStatLine(pid, comm, ppid, start_time));
  if (!with_tail) {
    return;
  }
  const std::string kUid = std::to_string(getuid());
  WriteTextFile(kDir + "/status", "Name:\t" + comm + "\nUid:\t" + kUid + "\t" +
                                      kUid + "\t" + kUid + "\t" + kUid + "\n");
  WriteTextFile(kDir + "/statm", "1000000 1000000 0 0 0 0 0\n");
}

TEST(Processes, EnumerationSkipsVanishedEntries) {
  const std::string kRoot = MakeTempRoot();
  ASSERT_FALSE(kRoot.empty());
  const int kAlive = 2147483001;
  const int kVanishedMidRead = 2147483002;
  const int kVanishedBeforeStat = 2147483003;
  const int kMalformedStat = 2147483004;
  WriteFakeProcEntry(kRoot, kAlive, "alive", 1, 424242);

  // stat was readable, then the process exited before status/statm: the
  // row must be dropped instead of reporting "?" and 0.0.
  std::filesystem::create_directories(kRoot + "/" +
                                      std::to_string(kVanishedMidRead));
  WriteTextFile(kRoot + "/" + std::to_string(kVanishedMidRead) + "/stat",
                ProcStatLine(kVanishedMidRead, "vanishing", 1, 7));

  // The pid vanished before stat itself could be opened.
  std::filesystem::create_directories(kRoot + "/" +
                                      std::to_string(kVanishedBeforeStat));
  // Malformed stat and non-numeric or out-of-range entry names are ignored.
  std::filesystem::create_directories(kRoot + "/" +
                                      std::to_string(kMalformedStat));
  WriteTextFile(kRoot + "/" + std::to_string(kMalformedStat) + "/stat",
                "garbage\n");
  std::filesystem::create_directories(kRoot + "/notapid");
  std::filesystem::create_directories(kRoot + "/99999999999999999999");

  const std::vector<tauriel::ProcessInfo> kRows =
      SystemInfo::GetProcesses(kRoot);
  ASSERT_EQ(kRows.size(), 1U);
  EXPECT_EQ(kRows[0].pid, kAlive);
  EXPECT_EQ(kRows[0].ppid, 1);
  EXPECT_EQ(kRows[0].name, "alive");
  EXPECT_FALSE(kRows[0].user.empty());
  EXPECT_NE(kRows[0].user, "?");
  EXPECT_EQ(kRows[0].start_time, 424242U);
  EXPECT_GE(kRows[0].mem_percent, 0.0);
  EXPECT_LE(kRows[0].mem_percent, 100.0);
  std::filesystem::remove_all(kRoot);
}

TEST(Processes, ReusedPidDoesNotCarryCpuDelta) {
  const std::string kRoot = MakeTempRoot();
  ASSERT_FALSE(kRoot.empty());
  const int kPid = 2147483010;
  const std::string kDir = kRoot + "/" + std::to_string(kPid);
  WriteFakeProcEntry(kRoot, kPid, "old", 1, 100);
  ASSERT_EQ(SystemInfo::GetProcesses(kRoot).size(), 1U);

  usleep(60000);
  // Same pid, different start time and higher ticks: that is a reused pid,
  // not the previous process burning CPU.
  WriteTextFile(kDir + "/stat", ProcStatLine(kPid, "new", 1, 200, 110, 20));
  const std::vector<tauriel::ProcessInfo> kRows =
      SystemInfo::GetProcesses(kRoot);
  ASSERT_EQ(kRows.size(), 1U);
  EXPECT_EQ(kRows[0].start_time, 200U);
  EXPECT_EQ(kRows[0].cpu_percent, 0.0);
  std::filesystem::remove_all(kRoot);
}

TEST(Processes, CpuDeltaUsesSameInstanceAndElapsedWindow) {
  const std::string kRoot = MakeTempRoot();
  ASSERT_FALSE(kRoot.empty());
  const int kPid = 2147483011;
  const std::string kDir = kRoot + "/" + std::to_string(kPid);
  WriteFakeProcEntry(kRoot, kPid, "busy", 1, 500);
  WriteTextFile(kDir + "/stat", ProcStatLine(kPid, "busy", 1, 500, 10, 20));
  const auto kClkTck = static_cast<std::uint64_t>(sysconf(_SC_CLK_TCK));
  ASSERT_GT(kClkTck, 0U);

  const std::vector<tauriel::ProcessInfo> kFirst =
      SystemInfo::GetProcesses(kRoot);
  ASSERT_EQ(kFirst.size(), 1U);
  EXPECT_EQ(kFirst[0].cpu_percent, 0.0);

  usleep(70000);
  WriteTextFile(kDir + "/stat",
                ProcStatLine(kPid, "busy", 1, 500, 10 + kClkTck / 10, 20));
  const std::vector<tauriel::ProcessInfo> kBusy =
      SystemInfo::GetProcesses(kRoot);
  ASSERT_EQ(kBusy.size(), 1U);
  EXPECT_GT(kBusy[0].cpu_percent, 0.0);
  EXPECT_EQ(kBusy[0].start_time, 500U);

  usleep(70000);
  // Same ticks over a real window: zero, not accumulated stale CPU.
  const std::vector<tauriel::ProcessInfo> kIdle =
      SystemInfo::GetProcesses(kRoot);
  ASSERT_EQ(kIdle.size(), 1U);
  EXPECT_EQ(kIdle[0].cpu_percent, 0.0);

  // Counter regression is rejected instead of underflowing.
  WriteTextFile(kDir + "/stat", ProcStatLine(kPid, "busy", 1, 500, 5, 5));
  usleep(70000);
  const std::vector<tauriel::ProcessInfo> kRegressed =
      SystemInfo::GetProcesses(kRoot);
  ASSERT_EQ(kRegressed.size(), 1U);
  EXPECT_EQ(kRegressed[0].cpu_percent, 0.0);
  std::filesystem::remove_all(kRoot);
}

TEST(Processes, MemoryPercentUsesProcRootMeminfo) {
  const std::string kRoot = MakeTempRoot();
  ASSERT_FALSE(kRoot.empty());
  const std::int64_t kPageSize = sysconf(_SC_PAGESIZE);
  ASSERT_GT(kPageSize, 0);
  WriteTextFile(kRoot + "/meminfo", "MemTotal:       16384 kB\n");
  constexpr std::uint64_t kTotalBytes = 16384ULL * 1024ULL;
  const auto kHalfPages =
      kTotalBytes / (2ULL * static_cast<std::uint64_t>(kPageSize));

  const int kHalf = 2147483012;
  const int kOver = 2147483013;
  const int kZero = 2147483014;
  WriteFakeProcEntry(kRoot, kHalf, "half", 1, 1);
  WriteTextFile(kRoot + "/" + std::to_string(kHalf) + "/statm",
                "1000000 " + std::to_string(kHalfPages) + " 0 0 0 0 0\n");
  WriteFakeProcEntry(kRoot, kOver, "over", 1, 2);
  WriteTextFile(kRoot + "/" + std::to_string(kOver) + "/statm",
                "1000000 999999999 0 0 0 0 0\n");
  WriteFakeProcEntry(kRoot, kZero, "zero", 1, 3);
  WriteTextFile(kRoot + "/" + std::to_string(kZero) + "/statm",
                "1000000 0 0 0 0 0 0\n");

  const std::vector<tauriel::ProcessInfo> kRows =
      SystemInfo::GetProcesses(kRoot);
  ASSERT_EQ(kRows.size(), 3U);
  for (const tauriel::ProcessInfo& row : kRows) {
    if (row.pid == kHalf) {
      EXPECT_DOUBLE_EQ(row.mem_percent, 50.0);
    } else if (row.pid == kOver) {
      EXPECT_DOUBLE_EQ(row.mem_percent, 100.0);
    } else if (row.pid == kZero) {
      EXPECT_DOUBLE_EQ(row.mem_percent, 0.0);
    } else {
      ADD_FAILURE() << "unexpected pid " << row.pid;
    }
  }

  // Missing MemTotal cannot divide by zero or invent a share.
  std::filesystem::remove(kRoot + "/meminfo");
  const std::vector<tauriel::ProcessInfo> kNoTotal =
      SystemInfo::GetProcesses(kRoot);
  ASSERT_EQ(kNoTotal.size(), 3U);
  for (const tauriel::ProcessInfo& row : kNoTotal) {
    EXPECT_EQ(row.mem_percent, 0.0);
  }
  std::filesystem::remove_all(kRoot);
}

TEST(Processes, PermissionDeniedFieldsAreUnreadable) {
  const std::string kRoot = MakeTempRoot();
  ASSERT_FALSE(kRoot.empty());
  const int kPid = 2147483015;
  const std::string kDir = kRoot + "/" + std::to_string(kPid);
  WriteFakeProcEntry(kRoot, kPid, "locked", 1, 77);
  const std::string kCmdline = kDir + "/cmdline";
  const std::string kStatus = kDir + "/status";
  WriteTextFile(kCmdline, std::string("secret\0arg", 10));
  ASSERT_EQ(::chmod(kRoot.c_str(), 0755), 0);
  ASSERT_EQ(::chmod(kDir.c_str(), 0755), 0);
  ASSERT_EQ(::chmod((kDir + "/stat").c_str(), 0644), 0);
  ASSERT_EQ(::chmod(kCmdline.c_str(), 0), 0);
  ASSERT_EQ(::chmod(kStatus.c_str(), 0), 0);

  const uid_t kOldEuid = geteuid();
  bool switched = false;
  if (kOldEuid == 0) {
    if (::seteuid(65534) != 0) {
      ::chmod(kCmdline.c_str(), 0644);
      ::chmod(kStatus.c_str(), 0644);
      std::filesystem::remove_all(kRoot);
      GTEST_SKIP() << "cannot drop effective uid for permission test";
    }
    switched = true;
  }
  const tauriel::ProcessDetail kDetail =
      SystemInfo::GetProcessDetail(kPid, kRoot);
  const std::vector<tauriel::ProcessInfo> kRows =
      SystemInfo::GetProcesses(kRoot);
  if (switched) {
    ASSERT_EQ(::seteuid(kOldEuid), 0);
  }
  ::chmod(kCmdline.c_str(), 0644);
  ::chmod(kStatus.c_str(), 0644);

  EXPECT_TRUE(kDetail.exists);
  EXPECT_EQ(kDetail.start_time, 77U);
  EXPECT_FALSE(kDetail.cmdline_readable);
  EXPECT_FALSE(kDetail.status_readable);
  EXPECT_TRUE(kDetail.cmdline.empty());
  // Unreadable status/statm drops the enumeration row instead of
  // fabricating a user or memory share.
  EXPECT_TRUE(kRows.empty());
  std::filesystem::remove_all(kRoot);
}

TEST(Processes, ChildrenSkipsVanishedEntries) {
  const std::string kRoot = MakeTempRoot();
  ASSERT_FALSE(kRoot.empty());
  const int kParent = 2147483020;
  const int kChild = 2147483021;
  WriteFakeProcEntry(kRoot, kParent, "parent", 1, 1);
  WriteFakeProcEntry(kRoot, kChild, "child", kParent, 2);
  // A directory whose stat vanished mid-scan, plus an unrelated process.
  std::filesystem::create_directories(kRoot + "/2147483022");
  WriteFakeProcEntry(kRoot, 2147483023, "other", 1, 3);

  const std::vector<tauriel::ProcessChild> kChildren =
      SystemInfo::GetChildren(kParent, kRoot);
  ASSERT_EQ(kChildren.size(), 1U);
  EXPECT_EQ(kChildren[0].pid, kChild);
  EXPECT_EQ(kChildren[0].name, "child");
  EXPECT_TRUE(SystemInfo::GetChildren(0, kRoot).empty());
  std::filesystem::remove_all(kRoot);
}

TEST(Processes, DetailFixtureReadsAndUnreadableFields) {
  const std::string kRoot = MakeTempRoot();
  ASSERT_FALSE(kRoot.empty());
  const int kPid = 2147483030;
  const std::string kDir = kRoot + "/" + std::to_string(kPid);
  std::filesystem::create_directories(kDir);
  WriteTextFile(kDir + "/stat", ProcStatLine(kPid, "detail", 7, 987654));
  WriteTextFile(kDir + "/cmdline", std::string("arg0\0arg1", 9));
  WriteTextFile(kDir + "/status",
                "Name:\tdetail\nState:\tS (sleeping)\nUid:\t" +
                    std::to_string(getuid()) +
                    "\nVmRSS:\t 123 kB\nVmSize:\t 456 kB\n");

  const tauriel::ProcessDetail kDetail =
      SystemInfo::GetProcessDetail(kPid, kRoot);
  EXPECT_TRUE(kDetail.exists);
  EXPECT_TRUE(kDetail.cmdline_readable);
  EXPECT_TRUE(kDetail.status_readable);
  EXPECT_EQ(kDetail.start_time, 987654U);
  EXPECT_EQ(kDetail.cmdline, "arg0 arg1");
  EXPECT_EQ(kDetail.state, "S (sleeping)");
  EXPECT_EQ(kDetail.vm_rss_kb, 123);
  EXPECT_EQ(kDetail.vm_size_kb, 456);

  // stat present but cmdline/status gone: still exists, fields unreadable
  // instead of silently zeroed and claimed readable.
  const int kNoTail = 2147483031;
  const std::string kNoTailDir = kRoot + "/" + std::to_string(kNoTail);
  std::filesystem::create_directories(kNoTailDir);
  WriteTextFile(kNoTailDir + "/stat", ProcStatLine(kNoTail, "partial", 1, 5));
  const tauriel::ProcessDetail kPartial =
      SystemInfo::GetProcessDetail(kNoTail, kRoot);
  EXPECT_TRUE(kPartial.exists);
  EXPECT_FALSE(kPartial.cmdline_readable);
  EXPECT_FALSE(kPartial.status_readable);

  EXPECT_FALSE(SystemInfo::GetProcessDetail(0, kRoot).exists);
  EXPECT_FALSE(SystemInfo::GetProcessDetail(2147483032, kRoot).exists);
  std::filesystem::remove_all(kRoot);
}

TEST(Processes, MissingProcRootYieldsEmpty) {
  const std::string kMissing = "/no/such/tauriel-proc-root";
  EXPECT_TRUE(SystemInfo::GetProcesses(kMissing).empty());
  EXPECT_TRUE(SystemInfo::GetChildren(1, kMissing).empty());
  const tauriel::ProcessDetail kDetail =
      SystemInfo::GetProcessDetail(1, kMissing);
  EXPECT_FALSE(kDetail.exists);
  EXPECT_FALSE(kDetail.cmdline_readable);
  EXPECT_FALSE(kDetail.status_readable);
}

TEST(Processes, MalformedStatDetailIsGone) {
  const std::string kRoot = MakeTempRoot();
  ASSERT_FALSE(kRoot.empty());
  const int kPid = 2147483040;
  const std::string kDir = kRoot + "/" + std::to_string(kPid);
  std::filesystem::create_directories(kDir);
  WriteTextFile(kDir + "/stat", "garbage\n");
  const tauriel::ProcessDetail kDetail =
      SystemInfo::GetProcessDetail(kPid, kRoot);
  EXPECT_FALSE(kDetail.exists);
  std::filesystem::remove_all(kRoot);
}

TEST(Processes, EnumerationCapsAtTwoHundredRows) {
  const std::string kRoot = MakeTempRoot();
  ASSERT_FALSE(kRoot.empty());
  constexpr int kFirstPid = 2147483100;
  constexpr int kCount = 205;
  for (int i = 0; i < kCount; ++i) {
    WriteFakeProcEntry(kRoot, kFirstPid + i, "p" + std::to_string(i), 1,
                       1000 + static_cast<std::uint64_t>(i));
  }
  const std::vector<tauriel::ProcessInfo> kRows =
      SystemInfo::GetProcesses(kRoot);
  ASSERT_EQ(kRows.size(), 200U);
  for (const tauriel::ProcessInfo& row : kRows) {
    EXPECT_GE(row.pid, kFirstPid);
    EXPECT_LT(row.pid, kFirstPid + kCount);
  }
  std::filesystem::remove_all(kRoot);
}

// Captures XDG_CONFIG_HOME/XDG_CONFIG_DIRS on the way in, restores or
// unsets them again on the way out.
struct XdgEnvGuard {
  std::string old_home;
  std::string old_dirs;
  bool had_home = false;
  bool had_dirs = false;

  XdgEnvGuard() {
    if (const char* value = std::getenv("XDG_CONFIG_HOME"); value != nullptr) {
      had_home = true;
      old_home = value;
    }
    if (const char* value = std::getenv("XDG_CONFIG_DIRS"); value != nullptr) {
      had_dirs = true;
      old_dirs = value;
    }
  }

  ~XdgEnvGuard() {
    if (had_home) {
      setenv("XDG_CONFIG_HOME", old_home.c_str(), 1);
    } else {
      unsetenv("XDG_CONFIG_HOME");
    }
    if (had_dirs) {
      setenv("XDG_CONFIG_DIRS", old_dirs.c_str(), 1);
    } else {
      unsetenv("XDG_CONFIG_DIRS");
    }
  }

  XdgEnvGuard(const XdgEnvGuard&) = delete;
  XdgEnvGuard& operator=(const XdgEnvGuard&) = delete;
};

// Same deal for PATH: the uninstall stub tests prepend their own bin dir
// and must put the real PATH back for whatever runs after them.
struct PathEnvGuard {
  std::string old_path;
  bool had_path = false;

  PathEnvGuard() {
    if (const char* value = std::getenv("PATH"); value != nullptr) {
      had_path = true;
      old_path = value;
    }
  }

  ~PathEnvGuard() {
    if (had_path) {
      setenv("PATH", old_path.c_str(), 1);
    } else {
      unsetenv("PATH");
    }
  }

  PathEnvGuard(const PathEnvGuard&) = delete;
  PathEnvGuard& operator=(const PathEnvGuard&) = delete;
};

// One test's isolated autostart world: user home at <root>/user_home,
// system autostart at <root>/system_root/autostart, gone with the test.
struct StartupFixture {
  XdgEnvGuard guard;
  const std::string kRoot = MakeTempRoot();
  const std::string kUserHome = kRoot + "/user_home";
  const std::string kUserAutostart = kUserHome + "/autostart";
  const std::string kSystemRoot = kRoot + "/system_root";
  const std::string kSystemAutostart = kSystemRoot + "/autostart";

  StartupFixture() {
    std::error_code ec;
    std::filesystem::create_directories(kUserAutostart, ec);
    std::filesystem::create_directories(kSystemAutostart, ec);
    setenv("XDG_CONFIG_HOME", kUserHome.c_str(), 1);
    setenv("XDG_CONFIG_DIRS", kSystemRoot.c_str(), 1);
  }

  ~StartupFixture() {
    if (!kRoot.empty()) {
      std::filesystem::remove_all(kRoot);
    }
  }

  StartupFixture(const StartupFixture&) = delete;
  StartupFixture& operator=(const StartupFixture&) = delete;

  [[nodiscard]] std::string UserFile(const std::string& filename) const {
    return kUserAutostart + "/" + filename;
  }
};

TEST(StartupApps, ParsesFields) {
  StartupFixture fx;
  const std::string kPath = fx.UserFile("tauriel-fx-a.desktop");
  WriteTextFile(kPath,
                "[Desktop Entry]\n"
                "Name=Tauriel FX\n"
                "GenericName=Effect Switcher\n"
                "Comment=Toggle the effects\n"
                "Icon=tux\n"
                "Exec=tauriel-fx --toggle\n"
                "X-Extra=keep\n"
                "[Desktop Action x]\n"
                "Name=Action Name\n");

  const std::vector<StartupApp> kRows = SystemInfo::GetStartupApps();
  ASSERT_EQ(kRows.size(), 1U);
  EXPECT_EQ(kRows[0].filename, "tauriel-fx-a.desktop");
  EXPECT_EQ(kRows[0].path, kPath);
  EXPECT_EQ(kRows[0].name, "Tauriel FX");
  EXPECT_EQ(kRows[0].generic_name, "Effect Switcher");
  EXPECT_EQ(kRows[0].comment, "Toggle the effects");
  EXPECT_EQ(kRows[0].icon, "tux");
  EXPECT_EQ(kRows[0].exec, "tauriel-fx --toggle");
  EXPECT_FALSE(kRows[0].hidden);
  EXPECT_FALSE(kRows[0].from_system);
  EXPECT_FALSE(kRows[0].system_default_hidden);
}

TEST(StartupApps, MissingKeysAreEmpty) {
  StartupFixture fx;
  WriteTextFile(fx.UserFile("tauriel-min.desktop"),
                "[Desktop Entry]\nName=Min\nExec=min-run\n");

  const std::vector<StartupApp> kRows = SystemInfo::GetStartupApps();
  ASSERT_EQ(kRows.size(), 1U);
  EXPECT_EQ(kRows[0].name, "Min");
  EXPECT_EQ(kRows[0].exec, "min-run");
  // Absent keys read as empty, never as a fabricated default.
  EXPECT_EQ(kRows[0].generic_name, "");
  EXPECT_EQ(kRows[0].comment, "");
  EXPECT_EQ(kRows[0].icon, "");
}

TEST(StartupApps, SystemMergeAndToggleRule) {
  StartupFixture fx;
  const std::string kSysPath = fx.kSystemAutostart + "/tauriel-fx-sys.desktop";
  WriteTextFile(kSysPath,
                "[Desktop Entry]\nName=Sys FX\nExec=sys-fx\nHidden=true\n");

  std::vector<StartupApp> rows = SystemInfo::GetStartupApps();
  ASSERT_EQ(rows.size(), 1U);
  EXPECT_TRUE(rows[0].from_system);
  EXPECT_TRUE(rows[0].hidden);
  EXPECT_TRUE(rows[0].system_default_hidden);
  EXPECT_EQ(rows[0].path, kSysPath);

  // Turning it on needs a user override, the system file stays read-only.
  EXPECT_EQ(SystemInfo::SetStartupEnabled(rows[0], true), "");
  const std::string kOverridePath = fx.UserFile("tauriel-fx-sys.desktop");
  ASSERT_TRUE(std::filesystem::exists(kOverridePath));
  EXPECT_NE(ReadTextFile(kOverridePath).find("Hidden=false"),
            std::string::npos);

  // The override governs now, so a fresh read shows the app enabled.
  rows = SystemInfo::GetStartupApps();
  ASSERT_EQ(rows.size(), 1U);
  EXPECT_FALSE(rows[0].from_system);
  EXPECT_FALSE(rows[0].hidden);
  EXPECT_EQ(rows[0].path, kOverridePath);

  // Back to the system default state: the override says nothing new,
  // so it gets dropped.
  EXPECT_EQ(SystemInfo::SetStartupEnabled(rows[0], false), "");
  EXPECT_FALSE(std::filesystem::exists(kOverridePath));
  EXPECT_TRUE(std::filesystem::exists(kSysPath));
}

TEST(StartupApps, SavePreservesOtherLinesAndSystemFile) {
  {
    // A user-owned file keeps every line except the five saved keys.
    StartupFixture fx;
    const std::string kPath = fx.UserFile("tauriel-fx-a.desktop");
    WriteTextFile(kPath,
                  "[Desktop Entry]\n"
                  "Name=Old Name\n"
                  "GenericName=Old GN\n"
                  "Comment=Old comment\n"
                  "Icon=old-icon\n"
                  "Exec=old-exec\n"
                  "X-Extra=keep\n");
    const std::vector<StartupApp> kRows = SystemInfo::GetStartupApps();
    ASSERT_EQ(kRows.size(), 1U);
    EXPECT_EQ(SystemInfo::SaveStartupApp(kRows[0], "New Name", "New GN",
                                         "New comment", "new-icon", "new-exec"),
              "");
    const std::string kSaved = ReadTextFile(kPath);
    EXPECT_NE(kSaved.find("Name=New Name\n"), std::string::npos);
    EXPECT_NE(kSaved.find("X-Extra=keep\n"), std::string::npos);
    EXPECT_EQ(kSaved.find("Old Name"), std::string::npos);
  }
  {
    // A system-owned file is never written: the user gets a copy.
    StartupFixture fx;
    const std::string kSysPath =
        fx.kSystemAutostart + "/tauriel-fx-sys.desktop";
    WriteTextFile(kSysPath,
                  "[Desktop Entry]\n"
                  "Name=Sys Name\n"
                  "Exec=sys-exec\n"
                  "Hidden=true\n");
    const std::string kBefore = ReadTextFile(kSysPath);
    const std::vector<StartupApp> kRows = SystemInfo::GetStartupApps();
    ASSERT_EQ(kRows.size(), 1U);
    EXPECT_TRUE(kRows[0].from_system);
    EXPECT_EQ(
        SystemInfo::SaveStartupApp(kRows[0], "Renamed", "", "", "", "sys-exec"),
        "");
    EXPECT_EQ(ReadTextFile(kSysPath), kBefore);
    const std::string kOverridePath = fx.UserFile("tauriel-fx-sys.desktop");
    ASSERT_TRUE(std::filesystem::exists(kOverridePath));
    const std::string kOverride = ReadTextFile(kOverridePath);
    EXPECT_NE(kOverride.find("Name=Renamed\n"), std::string::npos);
    EXPECT_NE(kOverride.find("Hidden=true\n"), std::string::npos);
  }
}

TEST(StartupApps, DeleteRefusesSystemEntries) {
  StartupFixture fx;
  const std::string kSysPath = fx.kSystemAutostart + "/tauriel-fx-sys.desktop";
  WriteTextFile(kSysPath,
                "[Desktop Entry]\nName=Sys FX\nExec=sys-fx\nHidden=true\n");
  WriteTextFile(fx.UserFile("tauriel-fx-a.desktop"),
                "[Desktop Entry]\nName=Own FX\nExec=own-fx\n");

  std::vector<StartupApp> rows = SystemInfo::GetStartupApps();
  ASSERT_EQ(rows.size(), 2U);
  // Rows come out sorted by filename, the UI and the probe lean on it.
  EXPECT_EQ(rows[0].filename, "tauriel-fx-a.desktop");
  EXPECT_EQ(rows[1].filename, "tauriel-fx-sys.desktop");
  EXPECT_TRUE(rows[1].from_system);

  EXPECT_FALSE(SystemInfo::DeleteStartupApp(rows[1]).empty());
  EXPECT_TRUE(std::filesystem::exists(kSysPath));

  EXPECT_EQ(SystemInfo::DeleteStartupApp(rows[0]), "");
  EXPECT_FALSE(std::filesystem::exists(fx.UserFile("tauriel-fx-a.desktop")));
}

TEST(StartupApps, WriteFailureReturnsError) {
  StartupFixture fx;
  WriteTextFile(fx.kSystemAutostart + "/tauriel-fx-sys.desktop",
                "[Desktop Entry]\nName=Sys FX\nExec=sys-fx\nHidden=true\n");

  // The user dir now sits below a plain file, mkdir has nowhere to go.
  const std::string kBlocker = fx.kRoot + "/autostart-blocker";
  WriteTextFile(kBlocker, "not a directory\n");
  ASSERT_NE(setenv("XDG_CONFIG_HOME", kBlocker.c_str(), 1), -1);

  const std::vector<StartupApp> kRows = SystemInfo::GetStartupApps();
  ASSERT_EQ(kRows.size(), 1U);
  EXPECT_TRUE(kRows[0].from_system);

  const std::string kErr = SystemInfo::SetStartupEnabled(kRows[0], true);
  EXPECT_FALSE(kErr.empty());
  // The message has to name the path that failed, that is the point.
  EXPECT_NE(kErr.find(kBlocker + "/autostart"), std::string::npos);
}

TEST(StartupApps, UserEntryToggleRewritesHidden) {
  StartupFixture fx;
  const std::string kPath = fx.UserFile("tauriel-fx-a.desktop");
  WriteTextFile(kPath, "[Desktop Entry]\nName=Own FX\nExec=own-fx\n");

  std::vector<StartupApp> rows = SystemInfo::GetStartupApps();
  ASSERT_EQ(rows.size(), 1U);
  EXPECT_FALSE(rows[0].from_system);
  EXPECT_FALSE(rows[0].hidden);  // no Hidden key means enabled

  // Disabling writes an explicit Hidden=true line, it was never there.
  EXPECT_EQ(SystemInfo::SetStartupEnabled(rows[0], false), "");
  EXPECT_NE(ReadTextFile(kPath).find("Hidden=true\n"), std::string::npos);

  // Re-enabling rewrites that same line to Hidden=false: the key stays,
  // it never gets deleted on the way back to enabled.
  rows = SystemInfo::GetStartupApps();
  ASSERT_EQ(rows.size(), 1U);
  EXPECT_TRUE(rows[0].hidden);
  EXPECT_EQ(SystemInfo::SetStartupEnabled(rows[0], true), "");
  const std::string kSaved = ReadTextFile(kPath);
  EXPECT_NE(kSaved.find("Hidden=false\n"), std::string::npos);
  EXPECT_EQ(kSaved.find("Hidden=true"), std::string::npos);
}

TEST(UninstallCommandPrefix, Mapping) {
  EXPECT_EQ(SystemInfo::UninstallCommandPrefix("pacman"),
            "pacman -Rns --noconfirm");
  EXPECT_EQ(SystemInfo::UninstallCommandPrefix("dpkg"), "apt-get remove -y");
  EXPECT_EQ(SystemInfo::UninstallCommandPrefix("rpm"), "rpm -e");
  EXPECT_EQ(SystemInfo::UninstallCommandPrefix("apk"), "");
  EXPECT_EQ(SystemInfo::UninstallCommandPrefix(""), "");
}

TEST(UninstallPackage, RejectsBadNames) {
  EXPECT_EQ(SystemInfo::UninstallPackage(""), "invalid package name");
  EXPECT_EQ(SystemInfo::UninstallPackage("foo; echo tauriel"),
            "invalid package name");
  EXPECT_EQ(SystemInfo::UninstallPackage("-Rns"), "invalid package name");
  EXPECT_EQ(SystemInfo::UninstallPackage("name with space"),
            "invalid package name");
  EXPECT_EQ(SystemInfo::UninstallCommandLine("foo; echo tauriel"), "");
}

TEST(UninstallCommandLine, ValidNameUsesDistroPrefix) {
  const tauriel::DistroInfo kDistro = SystemInfo::GetDistro();
  const std::string_view kPrefix =
      SystemInfo::UninstallCommandPrefix(kDistro.package_tool);
  ASSERT_FALSE(kPrefix.empty());
  const std::string kExpected =
      (geteuid() == 0 ? std::string{} : std::string{"pkexec "}) +
      std::string{kPrefix} + " tauriel-pkg";
  EXPECT_EQ(SystemInfo::UninstallCommandLine("tauriel-pkg"), kExpected);
  EXPECT_TRUE(SystemInfo::UninstallCommandLine("").empty());
  EXPECT_TRUE(SystemInfo::UninstallCommandLine("bad name").empty());
}

TEST(PackageDetail, RejectsInjectedName) {
  const tauriel::PackageDetail kDetail =
      SystemInfo::GetPackageDetail("foo; echo Name: injected");
  EXPECT_TRUE(kDetail.name.empty());  // guard held, nothing ran
}

TEST(PackageDetail, LiveParsesInstalledPackageAndMissing) {
  const std::vector<tauriel::PackageInfo> kPkgs =
      SystemInfo::GetInstalledPackages();
  ASSERT_FALSE(kPkgs.empty());
  const std::string kName = kPkgs.front().name;
  const tauriel::PackageDetail kDetail = SystemInfo::GetPackageDetail(kName);
  EXPECT_EQ(kDetail.name, kName);
  EXPECT_FALSE(kDetail.version.empty());
  EXPECT_FALSE(kDetail.description.empty());

  const tauriel::PackageDetail kMissing =
      SystemInfo::GetPackageDetail("tauriel-no-such-package-xyz");
  EXPECT_TRUE(kMissing.name.empty());
  EXPECT_TRUE(kMissing.version.empty());
  EXPECT_TRUE(kMissing.description.empty());
}

TEST(UninstallPackage, CommandOutcomePropagates) {
  // PATH stubs: the real package manager never runs, at any euid, no
  // polkit popup. Needs Distro.* to have primed the cache with the real
  // list first: the failure assert below only has teeth against a
  // non-empty cache.
  PathEnvGuard path_guard;
  const std::string kRoot = MakeTempRoot();
  ASSERT_FALSE(kRoot.empty());
  const std::string kBin = kRoot + "/bin";
  std::filesystem::create_directories(kBin);
  const std::string kOldPath =
      std::getenv("PATH") != nullptr ? std::getenv("PATH") : "";
  auto write_stub = [&kBin](const std::string& name, const std::string& body) {
    WriteTextFile(kBin + "/" + name, body);
    std::filesystem::permissions(
        kBin + "/" + name,
        std::filesystem::perms::owner_exec | std::filesystem::perms::owner_read,
        std::filesystem::perm_options::add);
  };
  // Same binary answers both roles: fails only when invoked as an
  // uninstall (first arg of each tool), stays silent for queries.
  const std::string kFailOnUninstall =
      "#!/bin/sh\n"
      "case \"$1\" in\n"
      "  -Rns|-e|remove) echo stub failure; exit 1 ;;\n"
      "esac\n"
      "exit 0\n";
  write_stub("pacman", kFailOnUninstall);
  write_stub("apt-get", kFailOnUninstall);
  write_stub("rpm", kFailOnUninstall);
  write_stub("dpkg", "#!/bin/sh\nexit 0\n");
  write_stub("dpkg-query", "#!/bin/sh\nexit 0\n");
  write_stub("pkexec", "#!/bin/sh\nexec \"$@\"\n");
  ASSERT_EQ(setenv("PATH", (kBin + ":" + kOldPath).c_str(), 1), 0);

  // Failed attempt: output propagates, and the attempt itself must drop
  // the cached real list so the next read re-queries through the stubbed
  // PATH and comes back empty (without invalidation the real list shows).
  const std::string kErr = SystemInfo::UninstallPackage("tauriel-stub-test");
  EXPECT_NE(kErr.find("stub failure"), std::string::npos) << kErr;
  EXPECT_TRUE(SystemInfo::GetInstalledPackages().empty());

  // Stub now succeeds: success returns "" and invalidates again, proven
  // by re-querying through the restored real PATH for the non-empty list
  // (a stale empty cache would fail this).
  write_stub("pacman", "#!/bin/sh\nexit 0\n");
  write_stub("apt-get", "#!/bin/sh\nexit 0\n");
  write_stub("rpm", "#!/bin/sh\nexit 0\n");
  EXPECT_EQ(SystemInfo::UninstallPackage("tauriel-stub-test"), "");
  ASSERT_EQ(setenv("PATH", kOldPath.c_str(), 1), 0);
  EXPECT_FALSE(SystemInfo::GetInstalledPackages().empty());
}

TEST(DiskstatsParser, ParsesCountersAndRejectsGarbage) {
  const std::string kLine =
      " 259       0 nvme0n1 123 0 4567 89 10 0 8901 23 0 100 200";
  const auto kParsed = SystemInfo::ParseDiskstatsLine(kLine, "nvme0n1");
  ASSERT_TRUE(kParsed.has_value());
  EXPECT_EQ(kParsed->read_sectors, 4567U);
  EXPECT_EQ(kParsed->written_sectors, 8901U);
  EXPECT_EQ(kParsed->io_ms, 100U);

  EXPECT_FALSE(SystemInfo::ParseDiskstatsLine(kLine, "sda").has_value());
  EXPECT_FALSE(SystemInfo::ParseDiskstatsLine("short line", "sda").has_value());
  EXPECT_FALSE(SystemInfo::ParseDiskstatsLine("", "sda").has_value());
}

TEST(DiskstatsParser, ListContainsEveryWholeDisk) {
  const auto kCounters = SystemInfo::ListDiskCounters();
  ASSERT_FALSE(kCounters.empty());
  for (const std::string& disk : SystemInfo::ListWholeDisks()) {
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
      SystemInfo::ScanLargestDirectories(kRoot, 2);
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
      SystemInfo::ScanLargestDirectories("/no/such/tauriel-directory");
  EXPECT_FALSE(kBad.readable);
  EXPECT_FALSE(kBad.error.empty());
  EXPECT_TRUE(kBad.directories.empty());

  const std::string kRoot = MakeTempRoot();
  ASSERT_FALSE(kRoot.empty());
  WriteTextFile(kRoot + "/f.bin", "x");
  std::atomic_bool cancel{true};
  const tauriel::DirectoryScanResult kCancelled =
      SystemInfo::ScanLargestDirectories(kRoot, 10, &cancel);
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
      SystemInfo::ScanLargestDirectories(kFile);
  EXPECT_FALSE(kNotDir.readable);
  EXPECT_NE(kNotDir.error.find("is not a directory"), std::string::npos);

  std::atomic_bool cancel{true};
  const tauriel::DirectoryScanResult kCancelled =
      SystemInfo::ScanLargestDirectories(kRoot, 10, &cancel);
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
      SystemInfo::ScanLargestDirectories(kRoot, 0);
  ASSERT_EQ(kAll.directories.size(), 2U);
  EXPECT_EQ(kAll.directories[0].path, kRoot + "/alpha");
  EXPECT_EQ(kAll.directories[1].path, kRoot + "/zeta");
  EXPECT_EQ(kAll.total_files, 2U);
  std::filesystem::remove_all(kRoot);
}

TEST(DiskTemperature, ChipFilter) {
  EXPECT_TRUE(SystemInfo::IsDiskTemperatureChip("nvme"));
  EXPECT_TRUE(SystemInfo::IsDiskTemperatureChip("drivetemp"));
  EXPECT_FALSE(SystemInfo::IsDiskTemperatureChip("k10temp"));
  EXPECT_FALSE(SystemInfo::IsDiskTemperatureChip("amdgpu"));
  EXPECT_FALSE(SystemInfo::IsDiskTemperatureChip("acpitz"));
  EXPECT_FALSE(SystemInfo::IsDiskTemperatureChip(""));
}

TEST(DiskTemperature, ParsesMillidegrees) {
  const auto kHot = SystemInfo::ParseMillidegreesCelsius("39850\n");
  ASSERT_TRUE(kHot.has_value());
  EXPECT_DOUBLE_EQ(*kHot, 39.85);
  const auto kCold = SystemInfo::ParseMillidegreesCelsius("-5000\n");
  ASSERT_TRUE(kCold.has_value());
  EXPECT_DOUBLE_EQ(*kCold, -5.0);
  EXPECT_FALSE(SystemInfo::ParseMillidegreesCelsius("").has_value());
  EXPECT_FALSE(SystemInfo::ParseMillidegreesCelsius("garbage").has_value());
  // Absolute zero is an unavailable-sensor sentinel, not a real reading.
  EXPECT_FALSE(SystemInfo::ParseMillidegreesCelsius("-273150\n").has_value());
  EXPECT_FALSE(SystemInfo::ParseMillidegreesCelsius("-300000\n").has_value());
}

TEST(DiskTemperature, LiveReaderSortedAndWellFormed) {
  const std::vector<tauriel::DiskTemperature> kTemps =
      SystemInfo::GetDiskTemperatures();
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
      SystemInfo::GetDiskTemperatures(kRoot);
  ASSERT_EQ(kTemps.size(), 2U);
  EXPECT_EQ(kTemps[0].device, "hwmon0");
  EXPECT_EQ(kTemps[0].label, "Composite");
  EXPECT_DOUBLE_EQ(kTemps[0].celsius, 42.0);
  EXPECT_EQ(kTemps[1].device, "hwmon2");
  EXPECT_EQ(kTemps[1].label, "Drive");
  EXPECT_DOUBLE_EQ(kTemps[1].celsius, 35.0);
  EXPECT_TRUE(SystemInfo::GetDiskTemperatures(kRoot + "/missing").empty());
  std::filesystem::remove_all(kRoot);
}

TEST(DiskInfo, StandardClassification) {
  EXPECT_EQ(SystemInfo::DiskStandard(
                "nvme", "/sys/devices/pci0000:00/0000:01:00.0/nvme/nvme0"),
            "NVMe");
  EXPECT_EQ(SystemInfo::DiskStandard(
                "sd",
                "/sys/devices/pci0000:00/0000:00:1f.2/ata1/host0/target0:0:0/"
                "0:0:0:0"),
            "ATA");
  EXPECT_EQ(SystemInfo::DiskStandard("ahci", ""), "ATA");
  EXPECT_EQ(SystemInfo::DiskStandard(
                "sd",
                "/sys/devices/pci0000:00/0000:00:14.0/usb1/1-1/1-1:1.0/"
                "host2/target2:0:0/2:0:0:0"),
            "SCSI");
  EXPECT_EQ(SystemInfo::DiskStandard("mmcblk", ""), "MMC");
  EXPECT_EQ(SystemInfo::DiskStandard("", ""), "n/a");
}

TEST(DiskInfo, FeatureList) {
  EXPECT_EQ(SystemInfo::FormatDiskFeatures("pcie", true, true, true),
            "PCIE · TRIM · WRITE CACHE · HMB");
  EXPECT_EQ(SystemInfo::FormatDiskFeatures("sata", true, false, false),
            "SATA · TRIM");
  EXPECT_EQ(SystemInfo::FormatDiskFeatures("", false, false, false), "");
  EXPECT_EQ(SystemInfo::FormatDiskFeatures("usb", false, true, false),
            "USB · WRITE CACHE");
  EXPECT_EQ(SystemInfo::FormatDiskFeatures("", false, false, true), "HMB");
}

TEST(DiskInfo, NandFlashTypeParsing) {
  const std::string kQlc =
      "Model      : KINGSTON SNV2S1000G\n"
      "Controller : SM2267XT\n"
      "Bank00: 0x89,0xd3,0xac,0x32 - Intel 144L(N38A) QLC  \n"
      "Bank01: 0x89,0xd3,0xac,0x32 - Intel 144L(N38A) QLC\n";
  EXPECT_EQ(SystemInfo::ParseNandFlashType(kQlc), "QLC");
  EXPECT_EQ(SystemInfo::ParseNandFlashType("Bank00: ... - Kioxia BiCS5 TLC\n"),
            "TLC");
  EXPECT_EQ(SystemInfo::ParseNandFlashType("Bank00: ... - Micron MLC\r\n"),
            "MLC");
  EXPECT_EQ(SystemInfo::ParseNandFlashType("Bank00: ... - unknown\n"), "");
  EXPECT_EQ(SystemInfo::ParseNandFlashType("Model: TLC SSD\n"), "");
  EXPECT_EQ(SystemInfo::ParseNandFlashType(""), "");
}

TEST(DiskInfo, MoreStandardClassifications) {
  EXPECT_EQ(SystemInfo::DiskStandard("virtio_blk", ""), "VirtIO");
  EXPECT_EQ(SystemInfo::DiskStandard("ata_piix", ""), "ATA");
  EXPECT_EQ(SystemInfo::DiskStandard("sr", ""), "SCSI");
  EXPECT_EQ(SystemInfo::DiskStandard(
                "sd", "/sys/devices/pci0000:00/ata1/host0/target0:0:0/0:0:0:0"),
            "ATA");
}

TEST(DiskInfo, RotationRateFormatting) {
  EXPECT_EQ(SystemInfo::FormatRotationRate(7200), "7200 RPM");
  EXPECT_TRUE(SystemInfo::FormatRotationRate(0).empty());
  EXPECT_TRUE(SystemInfo::FormatRotationRate(-1).empty());
}

TEST(DiskInfo, LiveReaderWellFormed) {
  const std::vector<std::string> kDisks = SystemInfo::ListWholeDisks();
  const tauriel::DiskInfo kInfo = SystemInfo::GetDiskInfo();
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
  const tauriel::DiskInfo kInfo = SystemInfo::GetDiskInfo("tauriel-nope");
  EXPECT_TRUE(kInfo.device.empty());
  EXPECT_TRUE(kInfo.standard.empty());
  EXPECT_TRUE(kInfo.features.empty());

  const tauriel::DiskHealth kHealth = SystemInfo::GetDiskHealth("tauriel-nope");
  EXPECT_FALSE(kHealth.available);
  EXPECT_EQ(kHealth.status, "n/a");
  EXPECT_TRUE(kHealth.kind.empty());

  const std::vector<std::string> kDisks = SystemInfo::ListWholeDisks();
  if (!kDisks.empty()) {
    EXPECT_EQ(SystemInfo::GetDiskInfo(kDisks.front()).device, kDisks.front());
  }
}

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
  const tauriel::DiskHealth kGood = SystemInfo::ParseNvmeSmartLog(log);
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
  EXPECT_EQ(SystemInfo::ParseNvmeSmartLog(caution).status, "CAUTION");
  caution = log;
  caution[5] = 100;  // endurance exhausted
  EXPECT_EQ(SystemInfo::ParseNvmeSmartLog(caution).status, "CAUTION");
  caution = log;
  write_le64(caution, 160, 2);  // media errors
  EXPECT_EQ(SystemInfo::ParseNvmeSmartLog(caution).status, "CAUTION");

  std::string bad = log;
  bad[0] = 0x04;  // reliability degraded
  EXPECT_EQ(SystemInfo::ParseNvmeSmartLog(bad).status, "BAD");
  bad[0] = 0x08;  // read-only mode
  EXPECT_EQ(SystemInfo::ParseNvmeSmartLog(bad).status, "BAD");

  const tauriel::DiskHealth kShort =
      SystemInfo::ParseNvmeSmartLog(std::string(16, '\0'));
  EXPECT_FALSE(kShort.available);
  EXPECT_EQ(kShort.status, "n/a");
  EXPECT_TRUE(SystemInfo::ParseNvmeSmartLog(log).wear_available);
}

TEST(DiskHealth, AtaWearPercentParsing) {
  EXPECT_EQ(SystemInfo::ParseAtaWearPercentUsed("attribute-233", 233, 100), 0);
  EXPECT_EQ(SystemInfo::ParseAtaWearPercentUsed("attribute-233", 233, 49), 51);
  EXPECT_EQ(SystemInfo::ParseAtaWearPercentUsed("wear-leveling-count", 177, 0),
            100);
  EXPECT_EQ(
      SystemInfo::ParseAtaWearPercentUsed("media-wearout-indicator", 0, 90),
      10);
  EXPECT_FALSE(SystemInfo::ParseAtaWearPercentUsed("attribute-169", 169, 50));
  EXPECT_FALSE(SystemInfo::ParseAtaWearPercentUsed("attribute-232", 232, 50));
  EXPECT_FALSE(SystemInfo::ParseAtaWearPercentUsed("attribute-233", 233, -1));
  EXPECT_FALSE(SystemInfo::ParseAtaWearPercentUsed("attribute-233", 233, 101));
}

TEST(DiskHealth, AtaCrcErrorParsing) {
  EXPECT_EQ(SystemInfo::ParseAtaCrcErrorCount("udma-crc-error-count", 199, 0),
            0U);
  EXPECT_EQ(SystemInfo::ParseAtaCrcErrorCount("attribute-199", 199, 42), 42U);
  EXPECT_EQ(SystemInfo::ParseAtaCrcErrorCount("sata-crc-error", 0, 7), 7U);
  EXPECT_FALSE(SystemInfo::ParseAtaCrcErrorCount("attribute-5", 5, 1));
  EXPECT_FALSE(SystemInfo::ParseAtaCrcErrorCount("attribute-199", 199, -1));
}

TEST(DiskHealth, LiveReaderConsistent) {
  const tauriel::DiskHealth kHealth = SystemInfo::GetDiskHealth();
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
      SystemInfo::ParseUdisksSmart({}, 311, 100, 10, 8, 11930, 0);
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
    return SystemInfo::ParseUdisksSmart(std::move(warnings), 311, spare,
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
  const tauriel::DiskHealth kGood = SystemInfo::ParseUdisksAtaSmart(
      true, 1700000000, false, 0, 0, 311.15, 7200);
  EXPECT_TRUE(kGood.available);
  EXPECT_EQ(kGood.kind, "ata");
  EXPECT_EQ(kGood.status, "GOOD");
  EXPECT_EQ(kGood.temperature_c, 38);
  EXPECT_EQ(kGood.power_on_hours, 2U);
  EXPECT_EQ(kGood.media_errors, 0U);
  EXPECT_FALSE(kGood.wear_available);
  EXPECT_FALSE(kGood.crc_available);

  const tauriel::DiskHealth kWear = SystemInfo::ParseUdisksAtaSmart(
      true, 1700000000, false, 0, 0, 311.15, 7200, 8);
  EXPECT_TRUE(kWear.wear_available);
  EXPECT_EQ(kWear.percent_used, 8);
  const tauriel::DiskHealth kCrc = SystemInfo::ParseUdisksAtaSmart(
      true, 1700000000, false, 0, 0, 311.15, 7200, 8, 3, true);
  EXPECT_TRUE(kCrc.crc_available);
  EXPECT_EQ(kCrc.crc_errors, 3U);
  const tauriel::DiskHealth kWorn = SystemInfo::ParseUdisksAtaSmart(
      true, 1700000000, false, 0, 0, 311.15, 7200, 100);
  EXPECT_EQ(kWorn.status, "CAUTION");
  EXPECT_FALSE(
      SystemInfo::ParseUdisksAtaSmart(false, 1, false, 0, 0, 311.15, 7200, 8)
          .wear_available);

  // No SMART support or no updated sample must stay unavailable, never GOOD.
  EXPECT_FALSE(
      SystemInfo::ParseUdisksAtaSmart(false, 1, false, 0, 0, 311.15, 7200)
          .available);
  EXPECT_FALSE(
      SystemInfo::ParseUdisksAtaSmart(true, 0, false, 0, 0, 311.15, 7200)
          .available);

  const auto status = [](bool failing, int failing_attrs,
                         std::int64_t bad_sectors) {
    return SystemInfo::ParseUdisksAtaSmart(true, 1, failing, failing_attrs,
                                           bad_sectors, 311.15, 3600)
        .status;
  };
  EXPECT_EQ(status(true, 0, 0), "BAD");
  EXPECT_EQ(status(false, 2, 0), "CAUTION");
  EXPECT_EQ(status(false, 0, 4), "CAUTION");
  EXPECT_EQ(status(false, -1, -1), "GOOD");
}

TEST(DiskHealth, UdisksBoundaryMapping) {
  const tauriel::DiskHealth kNvmeCaution =
      SystemInfo::ParseUdisksSmart({"unknown_warning"}, 273, 10, 10, 0, 0, 0);
  EXPECT_EQ(kNvmeCaution.temperature_c, 0);
  EXPECT_EQ(kNvmeCaution.status, "CAUTION");

  const tauriel::DiskHealth kGood =
      SystemInfo::ParseUdisksSmart({}, 274, 11, 10, 99, 0, 0);
  EXPECT_EQ(kGood.temperature_c, 1);
  EXPECT_EQ(kGood.status, "GOOD");

  const tauriel::DiskHealth kClamped =
      SystemInfo::ParseUdisksSmart({}, 300, 10, 10, 250, 0, 0);
  EXPECT_EQ(kClamped.percent_used, 100);
  EXPECT_EQ(kClamped.status, "CAUTION");

  const tauriel::DiskHealth kAta =
      SystemInfo::ParseUdisksAtaSmart(true, 1, false, 0, -1, 310.15, 3599);
  EXPECT_TRUE(kAta.available);
  EXPECT_EQ(kAta.temperature_c, 37);
  EXPECT_EQ(kAta.power_on_hours, 0U);
  EXPECT_EQ(kAta.media_errors, 0U);
  EXPECT_EQ(kAta.status, "GOOD");

  const tauriel::DiskHealth kCold =
      SystemInfo::ParseUdisksAtaSmart(true, 1, false, 0, 0, 0.0, 3600 * 5);
  EXPECT_EQ(kCold.temperature_c, 0);
  EXPECT_EQ(kCold.power_on_hours, 5U);
}

TEST(MountedFilesystems, RootPresentAndPseudoFiltered) {
  const std::vector<tauriel::MountedFilesystem> kMounts =
      SystemInfo::ListMountedFilesystems();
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