// GoogleTest suite for SystemInfo: pure parsers, delta/prime invariants,
// and real /proc|/sys readers. Absent hardware must yield empty/unavailable
// values, never fabricated numbers. Provided by GTest::gtest_main.
#include "system_info.hpp"

#include <gtest/gtest.h>
#include <sys/wait.h>
#include <unistd.h>

#include <csignal>
#include <set>
#include <string>
#include <vector>

namespace {

using tauriel::DistroInfo;
using tauriel::SystemInfo;

TEST(SelectPackageManager, FamilyMapping) {
  struct Case {
    std::string id;
    std::string id_like;
    std::string_view want;
  };
  const std::vector<Case> kCases = {
      {"arch", "", "pacman"},
      {"endeavouros", "arch", "pacman"},
      {"manjaro", "", "pacman"},
      {"artix", "arch", "pacman"},
      {"debian", "", "dpkg"},
      {"ubuntu", "debian", "dpkg"},
      {"linuxmint", "ubuntu debian", "dpkg"},
      {"pop", "ubuntu debian", "dpkg"},
      {"fedora", "", "rpm"},
      {"rhel", "fedora", "rpm"},
      {"centos", "rhel fedora", "rpm"},
      {"opensuse-leap", "suse opensuse", "rpm"},
      {"opensuse-tumbleweed", "", "rpm"},
      {"gentoo", "", ""},
      {"alpine", "", ""},  // apk unsupported: honest empty, not a guess
      {"", "", ""},
  };
  for (const Case& c : kCases) {
    EXPECT_EQ(SystemInfo::SelectPackageManager(c.id, c.id_like), c.want)
        << "id=" << c.id << " id_like=" << c.id_like;
  }
}

TEST(ParseOsRelease, QuotedValues) {
  const DistroInfo d = SystemInfo::ParseOsRelease(
      "NAME=\"EndeavourOS\"\nID=endeavouros\nID_LIKE=arch\n"
      "PRETTY_NAME=\"EndeavourOS\"\n");
  EXPECT_EQ(d.id, "endeavouros");
  EXPECT_EQ(d.id_like, "arch");
  EXPECT_EQ(d.pretty_name, "EndeavourOS");
  EXPECT_TRUE(d.package_tool.empty());
}

TEST(ParseOsRelease, UnquotedAndPartial) {
  const DistroInfo d =
      SystemInfo::ParseOsRelease("ID=ubuntu\nPRETTY_NAME=Ubuntu 24.04 LTS\n");
  EXPECT_EQ(d.id, "ubuntu");
  EXPECT_EQ(d.pretty_name, "Ubuntu 24.04 LTS");
  EXPECT_TRUE(d.id_like.empty());
}

TEST(ParseOsRelease, GarbageYieldsEmpty) {
  const DistroInfo empty = SystemInfo::ParseOsRelease("");
  EXPECT_TRUE(empty.id.empty());
  EXPECT_TRUE(empty.pretty_name.empty());
  const DistroInfo noise = SystemInfo::ParseOsRelease("no equals\n# comment\n");
  EXPECT_TRUE(noise.id.empty());
  EXPECT_TRUE(noise.id_like.empty());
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

TEST(MemoryUsage, PercentagesAreConsistent) {
  const tauriel::MemoryUsage m = SystemInfo::GetMemoryUsage();
  EXPECT_GT(m.total_gb, 0.0);
  EXPECT_GE(m.used_percent, 0.0);
  EXPECT_LE(m.used_percent, 100.0);
  EXPECT_GE(m.free_percent, 0.0);
  EXPECT_LE(m.free_percent, 100.0);
  EXPECT_GE(m.cached_percent, 0.0);
  EXPECT_LE(m.cached_percent, 100.0);
  EXPECT_GE(m.buffers_percent, 0.0);
  EXPECT_LE(m.buffers_percent, 100.0);
  EXPECT_GE(m.swap_percent, 0.0);
  EXPECT_LE(m.swap_percent, 100.0);
  EXPECT_NEAR(m.used_percent + m.free_percent + m.cached_percent, 100.0, 0.5);
}

TEST(DiskUsage, RootSplitAddsUpAndBadPathIsZero) {
  const tauriel::DiskUsage root = SystemInfo::GetDiskUsage("/");
  EXPECT_GE(root.used_percent, 0.0);
  EXPECT_LE(root.used_percent, 100.0);
  EXPECT_GE(root.free_percent, 0.0);
  EXPECT_GE(root.system_percent, 0.0);
  EXPECT_NEAR(root.used_percent + root.free_percent + root.system_percent,
              100.0, 0.5);
  EXPECT_FALSE(root.fstype.empty());
  EXPECT_GE(root.total_gb, 0);

  const tauriel::DiskUsage bad = SystemInfo::GetDiskUsage("/no/such/path");
  EXPECT_EQ(bad.used_percent, 0.0);
  EXPECT_EQ(bad.free_percent, 0.0);
  EXPECT_EQ(bad.system_percent, 0.0);
  EXPECT_EQ(bad.fstype, "n/a");
  EXPECT_EQ(bad.total_gb, 0);
}

TEST(KernelReaders, UptimeLoadAndKernelPresent) {
  EXPECT_FALSE(SystemInfo::GetUptime().empty());
  EXPECT_FALSE(SystemInfo::GetKernel().empty());
  const tauriel::LoadAverage load = SystemInfo::GetLoad();
  EXPECT_GE(load.m1, 0.0);
  EXPECT_GE(load.m5, 0.0);
  EXPECT_GE(load.m15, 0.0);
}

TEST(Distro, DetectsToolAndPackages) {
  const DistroInfo distro = SystemInfo::GetDistro();
  EXPECT_FALSE(distro.package_tool.empty());  // running on a known distro
  EXPECT_FALSE(distro.pretty_name.empty());

  const std::vector<tauriel::PackageInfo> pkgs =
      SystemInfo::GetInstalledPackages();
  ASSERT_FALSE(pkgs.empty());
  EXPECT_GT(pkgs.size(), 100U);
  for (const tauriel::PackageInfo& p : pkgs) {
    EXPECT_FALSE(p.name.empty());
    EXPECT_FALSE(p.version.empty());
  }
  // Second call must hit the static cache, not re-run the query.
  EXPECT_EQ(SystemInfo::GetInstalledPackages().size(), pkgs.size());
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
  std::vector<tauriel::ProcessInfo> second = SystemInfo::GetProcesses();
  ASSERT_FALSE(second.empty());
  for (const tauriel::ProcessInfo& p : second) {
    EXPECT_GE(p.cpu_percent, 0.0);
    EXPECT_LE(p.cpu_percent, 100.0);
  }

  // Third call immediately after the second: every window is a few
  // milliseconds, so the floor must report all-zero instead of a
  // tiny-window explosion.
  std::vector<tauriel::ProcessInfo> third = SystemInfo::GetProcesses();
  ASSERT_FALSE(third.empty());
  for (const tauriel::ProcessInfo& p : third) {
    EXPECT_EQ(p.cpu_percent, 0.0);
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
  const tauriel::ProcessDetail self = SystemInfo::GetProcessDetail(getpid());
  EXPECT_TRUE(self.exists);
  EXPECT_TRUE(self.cmdline_readable);
  EXPECT_NE(self.cmdline.find("system_info_test"), std::string::npos);
  EXPECT_FALSE(self.state.empty());
  EXPECT_GT(self.vm_rss_kb, 0);

  EXPECT_FALSE(SystemInfo::GetProcessDetail(0).exists);
  EXPECT_FALSE(SystemInfo::GetProcessDetail(-1).exists);

  const tauriel::ProcessDetail kthread = SystemInfo::GetProcessDetail(2);
  EXPECT_TRUE(kthread.exists);
  EXPECT_TRUE(kthread.cmdline.empty());

  bool found_self = false;
  for (const tauriel::ProcessChild& child :
       SystemInfo::GetChildren(getppid())) {
    if (child.pid == getpid()) {
      found_self = true;
    }
  }
  EXPECT_TRUE(found_self);
}

TEST(CpuStaticInfo, ParsesValuesAndSkipsColonTerminatedLines) {
  // A colon as the last character (seen on CI runners' cpuinfo) must be
  // skipped, never a substr() out_of_range crash.
  const tauriel::CpuStaticInfo info = SystemInfo::ParseCpuInfo(
      "processor\t: 0\n"
      "bugs\t\t:\n"
      "vendor_id\t: GenuineIntel\n"
      "model name\t: Test CPU 9000\n");
  EXPECT_EQ(info.model, "Test CPU 9000");
  EXPECT_EQ(info.vendor, "GenuineIntel");
}

TEST(CpuStaticInfo, MissingVendorIsUnknown) {
  const tauriel::CpuStaticInfo info =
      SystemInfo::ParseCpuInfo("model name : ARMv8 Processor rev 4\n");
  EXPECT_EQ(info.model, "ARMv8 Processor rev 4");
  EXPECT_EQ(info.vendor, "unknown");
}

TEST(CpuStaticInfo, CountsLogicalCores) {
  const tauriel::CpuStaticInfo info = SystemInfo::ParseCpuInfo(
      "processor\t: 0\n"
      "model name\t: Test CPU\n"
      "processor\t: 1\n"
      "processor\t: 2\n"
      "processor\t: 3\n");
  EXPECT_EQ(info.core_count, 4);
}

TEST(CpuStaticInfo, ZeroCoresWhenNoProcessorLines) {
  const tauriel::CpuStaticInfo info =
      SystemInfo::ParseCpuInfo("model name : Test CPU\n");
  EXPECT_EQ(info.core_count, 0);
}

TEST(SystemReaders, ShellFromEnvOrNA) {
  const std::string shell = SystemInfo::GetShell();
  // Either a basename from $SHELL or "n/a" when unset.
  EXPECT_FALSE(shell.empty());
  EXPECT_EQ(shell.find('/'), std::string::npos);  // basename only
}

TEST(CpuReaders, StaticInfoCachesSensorsHonest) {
  const tauriel::CpuStaticInfo cpu = SystemInfo::GetCpuStaticInfo();
  EXPECT_FALSE(cpu.model.empty());
  EXPECT_FALSE(cpu.vendor.empty());
  EXPECT_FALSE(cpu.architecture.empty());
  EXPECT_GE(cpu.max_freq_mhz, 0);
  // Static info caches: second call returns the same values.
  EXPECT_EQ(SystemInfo::GetCpuStaticInfo().model, cpu.model);
  EXPECT_EQ(SystemInfo::GetCpuStaticInfo().max_freq_mhz, cpu.max_freq_mhz);

  const std::vector<tauriel::CpuTemperature> temps =
      SystemInfo::GetCpuTemperature();
  for (const tauriel::CpuTemperature& t : temps) {
    EXPECT_FALSE(t.label.empty());
    EXPECT_GT(t.celsius, -100.0);
    EXPECT_LT(t.celsius, 200.0);
  }

  const std::vector<double> freqs = SystemInfo::GetPerCoreFrequency();
  for (double mhz : freqs) {
    EXPECT_GT(mhz, 0.0);
  }

  const tauriel::ThrottlingInfo throttle = SystemInfo::GetThrottling();
  // Sensor availability is stable between two immediate calls.
  EXPECT_EQ(SystemInfo::GetThrottling().available, throttle.available);
}

TEST(Kill, GuardsAndSignals) {
  // pid 0 would signal our own process group: the guard must refuse first.
  EXPECT_EQ(SystemInfo::KillProcess(0, SIGTERM), "pid invalid");

  // SIGTERM: our child dies from the signal, waitpid proves it.
  const pid_t child = fork();
  if (child == 0) {
    execlp("sleep", "sleep", "30", static_cast<char*>(nullptr));
    _exit(127);
  }
  ASSERT_GT(child, 0);
  EXPECT_TRUE(SystemInfo::KillProcess(child, SIGTERM).empty());
  int status = 0;
  ASSERT_EQ(waitpid(child, &status, 0), child);
  EXPECT_TRUE(WIFSIGNALED(status));
  EXPECT_EQ(WTERMSIG(status), SIGTERM);

  // Reaped pid: ESRCH mapped to the pinned reason string.
  EXPECT_EQ(SystemInfo::KillProcess(child, SIGTERM), "process gone");

  // SIGKILL: separate child, separate signal.
  const pid_t child2 = fork();
  if (child2 == 0) {
    execlp("sleep", "sleep", "30", static_cast<char*>(nullptr));
    _exit(127);
  }
  ASSERT_GT(child2, 0);
  EXPECT_TRUE(SystemInfo::KillProcess(child2, SIGKILL).empty());
  ASSERT_EQ(waitpid(child2, &status, 0), child2);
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
  const tauriel::GpuInfo gpu = SystemInfo::GetGpuInfo();
  if (!gpu.available) {
    // No sysfs gpu_busy_percent (e.g. Intel iGPU): everything is n/a.
    EXPECT_DOUBLE_EQ(gpu.util_percent, -1.0);
    EXPECT_TRUE(gpu.driver.empty());
    return;
  }
  EXPECT_GE(gpu.util_percent, 0.0);
  EXPECT_LE(gpu.util_percent, 100.0);
  for (const double pct : {gpu.vram_percent, gpu.gtt_percent}) {
    if (pct >= 0) {
      EXPECT_GE(pct, 0.0);
      EXPECT_LE(pct, 100.0);
    }
  }
  if (gpu.temp_c >= 0) {
    EXPECT_GT(gpu.temp_c, -50.0);
    EXPECT_LT(gpu.temp_c, 150.0);
  }
  if (gpu.clock_mhz >= 0) {
    EXPECT_GT(gpu.clock_mhz, 0.0);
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

}  // namespace