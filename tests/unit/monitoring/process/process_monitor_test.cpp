#include "tauriel/monitoring/process/process_monitor.hpp"

#include <gtest/gtest.h>

#include "test_helpers.hpp"

namespace {

using tauriel::ProcessMonitor;
using tauriel_test::MakeTempRoot;
using tauriel_test::ProcStatLine;
using tauriel_test::WriteFakeProcEntry;
using tauriel_test::WriteTextFile;

TEST(ParseProcStat, ValidLine) {
  tauriel::ProcStat ps{};
  EXPECT_TRUE(ProcessMonitor::ParseProcStat(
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
  EXPECT_TRUE(ProcessMonitor::ParseProcStat(
      "42 (a (b)) R 7 0 0 0 -1 4194592 0 0 0 0 900000 100", ps));
  EXPECT_EQ(ps.comm, "a (b)");
  EXPECT_EQ(ps.ppid, 7);
  EXPECT_EQ(ps.utime, 900000);
  EXPECT_EQ(ps.stime, 100);
}

TEST(ParseProcStat, RejectsMalformed) {
  tauriel::ProcStat ps{};
  EXPECT_FALSE(ProcessMonitor::ParseProcStat("garbage", ps));
  EXPECT_FALSE(ProcessMonitor::ParseProcStat("", ps));
  EXPECT_FALSE(ProcessMonitor::ParseProcStat("1 (x) S 1 1", ps));
}

TEST(ParseProcStat, NonNumericPpidDegradesToZero) {
  tauriel::ProcStat ps{};
  EXPECT_TRUE(
      ProcessMonitor::ParseProcStat("1 (n) S x 0 0 0 0 0 0 0 0 0 100 200", ps));
  EXPECT_EQ(ps.ppid, 0);
  EXPECT_EQ(ps.utime, 100);
  EXPECT_EQ(ps.stime, 200);
}

TEST(Processes, DeltaFloorUniquePidsAndSelf) {
  std::vector<tauriel::ProcessInfo> first = ProcessMonitor::GetProcesses();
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
  std::vector<tauriel::ProcessInfo> second = ProcessMonitor::GetProcesses();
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
  std::vector<tauriel::ProcessInfo> third = ProcessMonitor::GetProcesses();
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
  const tauriel::ProcessDetail kSelf =
      ProcessMonitor::GetProcessDetail(getpid());
  EXPECT_TRUE(kSelf.exists);
  EXPECT_TRUE(kSelf.cmdline_readable);
  EXPECT_TRUE(kSelf.status_readable);
  EXPECT_GT(kSelf.start_time, 0U);
  EXPECT_NE(kSelf.cmdline.find("system_info_test"), std::string::npos);
  EXPECT_FALSE(kSelf.state.empty());
  EXPECT_GT(kSelf.vm_rss_kb, 0);

  EXPECT_FALSE(ProcessMonitor::GetProcessDetail(0).exists);
  EXPECT_FALSE(ProcessMonitor::GetProcessDetail(-1).exists);

  const tauriel::ProcessDetail kThread = ProcessMonitor::GetProcessDetail(2);
  EXPECT_TRUE(kThread.exists);
  EXPECT_TRUE(kThread.cmdline.empty());

  bool found_self = false;
  for (const tauriel::ProcessChild& child :
       ProcessMonitor::GetChildren(getppid())) {
    if (child.pid == getpid()) {
      found_self = true;
    }
  }
  EXPECT_TRUE(found_self);
}

TEST(Processes, DetailForMissingPositivePidIsGone) {
  const tauriel::ProcessDetail kGone =
      ProcessMonitor::GetProcessDetail(2147483647);
  EXPECT_FALSE(kGone.exists);
  EXPECT_FALSE(kGone.cmdline_readable);
  EXPECT_TRUE(ProcessMonitor::GetChildren(2147483647).empty());
}

TEST(Processes, ResourceHeavyThresholds) {
  auto is_heavy = [](double cpu, double mem) {
    tauriel::ProcessInfo process;
    process.cpu_percent = cpu;
    process.mem_percent = mem;
    return ProcessMonitor::IsResourceHeavy(process);
  };
  EXPECT_FALSE(is_heavy(0.0, 0.0));
  EXPECT_FALSE(is_heavy(tauriel::kHeavyProcessCpuPercent - 0.1,
                        tauriel::kHeavyProcessMemPercent - 0.1));
  EXPECT_TRUE(is_heavy(tauriel::kHeavyProcessCpuPercent, 0.0));
  EXPECT_TRUE(is_heavy(0.0, tauriel::kHeavyProcessMemPercent));
  EXPECT_TRUE(is_heavy(150.0, 0.0));
}

TEST(Kill, GuardsAndSignals) {
  // pid 0 would signal our own process group, pid 1 is init and self-kill
  // would take down the monitor: every guard refuses before the signal.
  EXPECT_EQ(ProcessMonitor::KillProcess(0, SIGTERM, 0), "pid invalid");
  EXPECT_EQ(ProcessMonitor::KillProcess(-1, SIGTERM, 0), "pid invalid");
  EXPECT_EQ(ProcessMonitor::KillProcess(1, SIGTERM, 0), "pid invalid");
  EXPECT_EQ(ProcessMonitor::KillProcess(getpid(), SIGTERM, 0), "pid invalid");
  EXPECT_EQ(ProcessMonitor::KillProcess(2147483647, SIGTERM, 1),
            "process gone");

  const pid_t kChild = fork();
  if (kChild == 0) {
    execlp("sleep", "sleep", "30", static_cast<char*>(nullptr));
    _exit(127);
  }
  ASSERT_GT(kChild, 0);
  const tauriel::ProcessDetail kDetail =
      ProcessMonitor::GetProcessDetail(kChild);
  ASSERT_TRUE(kDetail.exists);
  ASSERT_GT(kDetail.start_time, 0U);

  // Only SIGTERM and SIGKILL are accepted; other signals never reach kill().
  EXPECT_EQ(ProcessMonitor::KillProcess(kChild, SIGUSR1, kDetail.start_time),
            "signal invalid");
  // Zero start_time means the caller has no verified process instance.
  EXPECT_EQ(ProcessMonitor::KillProcess(kChild, SIGTERM, 0), "process changed");
  // A different process instance at the same pid must not be signalled.
  EXPECT_EQ(
      ProcessMonitor::KillProcess(kChild, SIGTERM, kDetail.start_time + 1),
      "process changed");
  int status = 0;
  EXPECT_EQ(waitpid(kChild, &status, WNOHANG), 0);  // still alive

  // SIGTERM: our child dies from the signal, waitpid proves it.
  EXPECT_TRUE(
      ProcessMonitor::KillProcess(kChild, SIGTERM, kDetail.start_time).empty());
  ASSERT_EQ(waitpid(kChild, &status, 0), kChild);
  EXPECT_TRUE(WIFSIGNALED(status));
  EXPECT_EQ(WTERMSIG(status), SIGTERM);

  // Reaped pid: ESRCH mapped to the pinned reason string.
  EXPECT_EQ(ProcessMonitor::KillProcess(kChild, SIGTERM, kDetail.start_time),
            "process gone");

  // SIGKILL: separate child, separate signal.
  const pid_t kChild2 = fork();
  if (kChild2 == 0) {
    execlp("sleep", "sleep", "30", static_cast<char*>(nullptr));
    _exit(127);
  }
  ASSERT_GT(kChild2, 0);
  const tauriel::ProcessDetail kDetail2 =
      ProcessMonitor::GetProcessDetail(kChild2);
  ASSERT_TRUE(kDetail2.exists);
  EXPECT_TRUE(ProcessMonitor::KillProcess(kChild2, SIGKILL, kDetail2.start_time)
                  .empty());
  ASSERT_EQ(waitpid(kChild2, &status, 0), kChild2);
  EXPECT_TRUE(WIFSIGNALED(status));
  EXPECT_EQ(WTERMSIG(status), SIGKILL);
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
      ProcessMonitor::GetProcesses(kRoot);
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
  ASSERT_EQ(ProcessMonitor::GetProcesses(kRoot).size(), 1U);

  usleep(60000);
  // Same pid, different start time and higher ticks: that is a reused pid,
  // not the previous process burning CPU.
  WriteTextFile(kDir + "/stat", ProcStatLine(kPid, "new", 1, 200, 110, 20));
  const std::vector<tauriel::ProcessInfo> kRows =
      ProcessMonitor::GetProcesses(kRoot);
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
      ProcessMonitor::GetProcesses(kRoot);
  ASSERT_EQ(kFirst.size(), 1U);
  EXPECT_EQ(kFirst[0].cpu_percent, 0.0);

  usleep(70000);
  WriteTextFile(kDir + "/stat",
                ProcStatLine(kPid, "busy", 1, 500, 10 + kClkTck / 10, 20));
  const std::vector<tauriel::ProcessInfo> kBusy =
      ProcessMonitor::GetProcesses(kRoot);
  ASSERT_EQ(kBusy.size(), 1U);
  EXPECT_GT(kBusy[0].cpu_percent, 0.0);
  EXPECT_EQ(kBusy[0].start_time, 500U);

  usleep(70000);
  // Same ticks over a real window: zero, not accumulated stale CPU.
  const std::vector<tauriel::ProcessInfo> kIdle =
      ProcessMonitor::GetProcesses(kRoot);
  ASSERT_EQ(kIdle.size(), 1U);
  EXPECT_EQ(kIdle[0].cpu_percent, 0.0);

  // Counter regression is rejected instead of underflowing.
  WriteTextFile(kDir + "/stat", ProcStatLine(kPid, "busy", 1, 500, 5, 5));
  usleep(70000);
  const std::vector<tauriel::ProcessInfo> kRegressed =
      ProcessMonitor::GetProcesses(kRoot);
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
      ProcessMonitor::GetProcesses(kRoot);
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
      ProcessMonitor::GetProcesses(kRoot);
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
      ProcessMonitor::GetProcessDetail(kPid, kRoot);
  const std::vector<tauriel::ProcessInfo> kRows =
      ProcessMonitor::GetProcesses(kRoot);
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
      ProcessMonitor::GetChildren(kParent, kRoot);
  ASSERT_EQ(kChildren.size(), 1U);
  EXPECT_EQ(kChildren[0].pid, kChild);
  EXPECT_EQ(kChildren[0].name, "child");
  EXPECT_TRUE(ProcessMonitor::GetChildren(0, kRoot).empty());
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
      ProcessMonitor::GetProcessDetail(kPid, kRoot);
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
      ProcessMonitor::GetProcessDetail(kNoTail, kRoot);
  EXPECT_TRUE(kPartial.exists);
  EXPECT_FALSE(kPartial.cmdline_readable);
  EXPECT_FALSE(kPartial.status_readable);

  EXPECT_FALSE(ProcessMonitor::GetProcessDetail(0, kRoot).exists);
  EXPECT_FALSE(ProcessMonitor::GetProcessDetail(2147483032, kRoot).exists);
  std::filesystem::remove_all(kRoot);
}

TEST(Processes, MissingProcRootYieldsEmpty) {
  const std::string kMissing = "/no/such/tauriel-proc-root";
  EXPECT_TRUE(ProcessMonitor::GetProcesses(kMissing).empty());
  EXPECT_TRUE(ProcessMonitor::GetChildren(1, kMissing).empty());
  const tauriel::ProcessDetail kDetail =
      ProcessMonitor::GetProcessDetail(1, kMissing);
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
      ProcessMonitor::GetProcessDetail(kPid, kRoot);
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
      ProcessMonitor::GetProcesses(kRoot);
  ASSERT_EQ(kRows.size(), 200U);
  for (const tauriel::ProcessInfo& row : kRows) {
    EXPECT_GE(row.pid, kFirstPid);
    EXPECT_LT(row.pid, kFirstPid + kCount);
  }
  std::filesystem::remove_all(kRoot);
}

// Captures XDG_CONFIG_HOME/XDG_CONFIG_DIRS on the way in, restores or

}  // namespace
