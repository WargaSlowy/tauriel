// Assert-based tests for SystemInfo pure readers. No framework: a CHECK
// failure prints file:line and returns 1; NDEBUG must not disable checks.
#include <csignal>
#include <cstdio>
#include <set>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

#include "system_info.hpp"

#define CHECK(cond)                                          \
  do {                                                       \
    if (!(cond)) {                                           \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__,     \
                   __LINE__, #cond);                         \
      return 1;                                              \
    }                                                        \
  } while (0)

namespace {

using tauriel::DistroInfo;
using tauriel::SystemInfo;

int TestPackageManagerSelection() {
  CHECK(SystemInfo::SelectPackageManager("endeavouros", "arch") == "pacman");
  CHECK(SystemInfo::SelectPackageManager("manjaro", "") == "pacman");
  CHECK(SystemInfo::SelectPackageManager("ubuntu", "debian") == "dpkg");
  CHECK(SystemInfo::SelectPackageManager("linuxmint", "ubuntu debian") ==
        "dpkg");
  CHECK(SystemInfo::SelectPackageManager("fedora", "") == "rpm");
  CHECK(SystemInfo::SelectPackageManager("opensuse-leap", "suse opensuse") ==
        "rpm");
  CHECK(SystemInfo::SelectPackageManager("gentoo", "") == "");
  CHECK(SystemInfo::SelectPackageManager("", "") == "");
  return 0;
}

int TestParseOsRelease() {
  const DistroInfo d = SystemInfo::ParseOsRelease(
      "NAME=\"EndeavourOS\"\nID=endeavouros\nID_LIKE=arch\n"
      "PRETTY_NAME=\"EndeavourOS\"\n");
  CHECK(d.id == "endeavouros");
  CHECK(d.id_like == "arch");
  CHECK(d.pretty_name == "EndeavourOS");
  CHECK(d.package_tool.empty());
  return 0;
}

int TestInstalledPackages() {
  const DistroInfo distro = SystemInfo::GetDistro();
  CHECK(!distro.package_tool.empty());  // running on EndeavourOS
  CHECK(!distro.pretty_name.empty());

  const std::vector<tauriel::PackageInfo> pkgs =
      SystemInfo::GetInstalledPackages();
  CHECK(!pkgs.empty());
  CHECK(pkgs.size() > 100);
  for (const auto& p : pkgs) {
    CHECK(!p.name.empty());
    CHECK(!p.version.empty());
  }
  // Second call must hit the static cache, not re-run the query.
  CHECK(SystemInfo::GetInstalledPackages().size() == pkgs.size());
  return 0;
}

int TestProcesses() {
  tauriel::ProcStat ps{};
  CHECK(SystemInfo::ParseProcStat(
      "1234 (web content) S 1 1 1 0 -1 4194304 100 0 0 0 10 20 0 0 20 0 "
      "1 0 1 1000000 500 0 0 0 0 0 0 0 0 0 0 0 0 0",
      ps));
  CHECK(ps.comm == "web content");
  CHECK(ps.utime == 10);
  CHECK(ps.stime == 20);
  CHECK(!SystemInfo::ParseProcStat("garbage", ps));

  std::vector<tauriel::ProcessInfo> first = SystemInfo::GetProcesses();
  CHECK(!first.empty());
  // First call primes deltas: every row reports 0, not a since-boot fake.
  for (const auto& p : first) {
    CHECK(p.cpu_percent == 0.0);
  }
  std::set<int> pids;
  for (const auto& p : first) {
    CHECK(pids.insert(p.pid).second);
    CHECK(!p.name.empty());
    CHECK(p.mem_percent >= 0.0 && p.mem_percent <= 100.0);
  }
  CHECK(pids.count(getpid()) == 1);
  CHECK(first.size() <= 200);

  usleep(150000);
  std::vector<tauriel::ProcessInfo> second = SystemInfo::GetProcesses();
  CHECK(!second.empty());
  for (const auto& p : second) {
    CHECK(p.cpu_percent >= 0.0);
  }

  // Third call immediately after the second: every window is a few
  // milliseconds, so the floor must report all-zero instead of a
  // tiny-window explosion.
  std::vector<tauriel::ProcessInfo> third = SystemInfo::GetProcesses();
  CHECK(!third.empty());
  for (const auto& p : third) {
    CHECK(p.cpu_percent == 0.0);
  }

  bool saw_self = false;
  for (const auto& p : third) {
    if (p.pid == getpid()) {
      saw_self = true;
      CHECK(p.ppid == getppid());
    }
  }
  CHECK(saw_self);

  const tauriel::ProcessDetail kSelf = SystemInfo::GetProcessDetail(getpid());
  CHECK(kSelf.exists);
  CHECK(kSelf.cmdline_readable);
  CHECK(kSelf.cmdline.find("system_info_test") != std::string::npos);
  CHECK(!kSelf.state.empty());
  CHECK(kSelf.vm_rss_kb > 0);

  const tauriel::ProcessDetail kGone = SystemInfo::GetProcessDetail(0);
  CHECK(!kGone.exists);

  const tauriel::ProcessDetail kThread = SystemInfo::GetProcessDetail(2);
  CHECK(kThread.exists);
  CHECK(kThread.cmdline.empty());

  bool found_self = false;
  for (const tauriel::ProcessChild& child :
       SystemInfo::GetChildren(getppid())) {
    if (child.pid == getpid()) {
      found_self = true;
    }
  }
  CHECK(found_self);
  return 0;
}

int TestCpuReaders() {
  // Static info is always present on Linux; sensors may be absent (VM)
  // and must return empty/unavailable, never fake numbers.
  const tauriel::CpuStaticInfo kCpu = SystemInfo::GetCpuStaticInfo();
  CHECK(!kCpu.model.empty());
  CHECK(!kCpu.vendor.empty());
  CHECK(!kCpu.architecture.empty());
  CHECK(kCpu.max_freq_mhz >= 0);
  // Static info caches: second call returns the same values.
  CHECK(SystemInfo::GetCpuStaticInfo().model == kCpu.model);
  CHECK(SystemInfo::GetCpuStaticInfo().max_freq_mhz == kCpu.max_freq_mhz);

  const std::vector<tauriel::CpuTemperature> kTemps =
      SystemInfo::GetCpuTemperature();
  for (const tauriel::CpuTemperature& t : kTemps) {
    CHECK(!t.label.empty());
    CHECK(t.celsius > -100.0 && t.celsius < 200.0);
  }

  const std::vector<double> kFreqs = SystemInfo::GetPerCoreFrequency();
  for (double mhz : kFreqs) {
    CHECK(mhz > 0.0);
  }

  const tauriel::ThrottlingInfo kThrottle = SystemInfo::GetThrottling();
  // Sensor availability is stable between two immediate calls.
  CHECK(SystemInfo::GetThrottling().available == kThrottle.available);
  return 0;
}

int TestKill() {
  // pid 0 would signal our own process group: the guard must refuse first.
  CHECK(SystemInfo::KillProcess(0, SIGTERM) == "pid invalid");

  // SIGTERM: our child dies from the signal, waitpid proves it.
  const pid_t kChild = fork();
  if (kChild == 0) {
    execlp("sleep", "sleep", "30", static_cast<char*>(nullptr));
    _exit(127);
  }
  CHECK(kChild > 0);
  CHECK(SystemInfo::KillProcess(kChild, SIGTERM).empty());
  int status = 0;
  CHECK(waitpid(kChild, &status, 0) == kChild);
  CHECK(WIFSIGNALED(status));
  CHECK(WTERMSIG(status) == SIGTERM);

  // Reaped pid: ESRCH mapped to the pinned reason string.
  CHECK(SystemInfo::KillProcess(kChild, SIGTERM) == "process gone");

  // SIGKILL: separate child, separate signal.
  const pid_t kChild2 = fork();
  if (kChild2 == 0) {
    execlp("sleep", "sleep", "30", static_cast<char*>(nullptr));
    _exit(127);
  }
  CHECK(kChild2 > 0);
  CHECK(SystemInfo::KillProcess(kChild2, SIGKILL).empty());
  CHECK(waitpid(kChild2, &status, 0) == kChild2);
  CHECK(WIFSIGNALED(status));
  CHECK(WTERMSIG(status) == SIGKILL);
  return 0;
}

}  // namespace

int main() {
  if (const int kRc = TestPackageManagerSelection()) {
    return kRc;
  }
  if (const int kRc = TestParseOsRelease()) {
    return kRc;
  }
  if (const int kRc = TestInstalledPackages()) {
    return kRc;
  }
  if (const int kRc = TestProcesses()) {
    return kRc;
  }
  if (const int kRc = TestCpuReaders()) {
    return kRc;
  }
  if (const int kRc = TestKill()) {
    return kRc;
  }
  return 0;
}