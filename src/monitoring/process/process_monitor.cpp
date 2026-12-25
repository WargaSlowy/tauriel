#include "tauriel/monitoring/process/process_monitor.hpp"

#include <dirent.h>
#include <pwd.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace tauriel {

bool ProcessMonitor::ParseProcStat(const std::string& line, ProcStat& out) {
  // "pid (comm) state ppid ...": comm may contain spaces and parens, so it
  // runs from the first '(' to the last ')'.
  const auto kOpen = line.find('(');
  const auto kClose = line.rfind(')');
  if (kOpen == std::string::npos || kClose == std::string::npos ||
      kClose <= kOpen) {
    return false;
  }
  out.comm = line.substr(kOpen + 1, kClose - kOpen - 1);

  // After ')': state(3) ppid(4) ... cmajflt(13) = 11 tokens, then
  // utime(14) stime(15).
  std::istringstream ss(line.substr(kClose + 1));
  std::string token;
  for (int i = 0; i < 11; ++i) {
    if (!(ss >> token)) {
      return false;
    }
    if (i == 1) {
      // The kernel writes ppid as a plain number; a malformed token degrades
      // to 0 instead of failing the parse.
      char* end = nullptr;
      const auto kPpid = std::strtol(token.c_str(), &end, 10);
      if (end != token.c_str() && *end == '\0') {
        out.ppid = static_cast<int>(kPpid);
      }
    }
  }
  if (!(ss >> out.utime >> out.stime)) {
    return false;
  }
  // Fields 16..21 are not read; field 22 is starttime. Short synthetic
  // lines that stop after stime remain valid with start_time 0.
  out.start_time = 0;
  for (int i = 0; i < 6; ++i) {
    if (!(ss >> token)) {
      return true;
    }
  }
  if (!(ss >> out.start_time)) {
    out.start_time = 0;
  }
  return true;
}

bool ReadProcStat(const std::string& base, ProcStat& out) {
  std::ifstream stat_file(base + "/stat");
  std::string line;
  if (!std::getline(stat_file, line)) {
    return false;
  }
  return ProcessMonitor::ParseProcStat(line, out);
}

// Numeric /proc directory entry to a validated pid, nullopt otherwise.
std::optional<int> ParsePidEntry(const char* name) {
  if (name == nullptr || name[0] < '1' || name[0] > '9') {
    return std::nullopt;
  }
  errno = 0;
  char* end = nullptr;
  const std::int64_t kPid = std::strtol(name, &end, 10);
  if (errno != 0 || end == nullptr || *end != '\0' || kPid <= 0 ||
      kPid > std::numeric_limits<int>::max()) {
    return std::nullopt;
  }
  return static_cast<int>(kPid);
}

// MemTotal in bytes from <proc_root>/meminfo; 0 when unreadable.
double MemTotalBytes(const std::string& proc_root) {
  std::ifstream meminfo(proc_root + "/meminfo");
  std::string line;
  while (std::getline(meminfo, line)) {
    if (line.starts_with("MemTotal:")) {
      std::uint64_t kb = 0;
      std::istringstream ss(line.substr(9));
      ss >> kb;
      return static_cast<double>(kb) * 1024.0;
    }
  }
  return 0.0;
}

// Login name for /proc/<pid> via the Uid line in status, "?" when unknown,
// nullopt when the status file vanished before or during the scan.
std::optional<std::string> ProcessUser(const std::string& base) {
  std::ifstream status(base + "/status");
  if (!status.is_open()) {
    return std::nullopt;
  }
  std::string line;
  while (std::getline(status, line)) {
    if (!line.starts_with("Uid:")) {
      continue;
    }
    std::istringstream ss(line.substr(4));
    std::int64_t uid = 0;
    if (ss >> uid) {
      if (const passwd* pw = getpwuid(static_cast<uid_t>(uid))) {
        return std::string(pw->pw_name);
      }
      return std::to_string(uid);
    }
    break;
  }
  return std::string("?");
}

// Resident share of RAM for /proc/<pid>/statm (field 2), clamped 0-100;
// nullopt when statm vanished or is unparsable mid-scan.
std::optional<double> ProcessMemPercent(const std::string& base,
                                        double total_bytes) {
  std::ifstream statm(base + "/statm");
  if (!statm.is_open()) {
    return std::nullopt;
  }
  std::uint64_t total_pages = 0;
  std::uint64_t resident_pages = 0;
  if (!(statm >> total_pages >> resident_pages)) {
    return std::nullopt;
  }
  if (total_bytes <= 0) {
    return 0.0;
  }
  const std::int64_t kPageSize = sysconf(_SC_PAGESIZE);
  if (kPageSize <= 0) {
    return 0.0;
  }
  const auto kPercent = 100.0 * static_cast<double>(resident_pages) *
                        static_cast<double>(kPageSize) / total_bytes;
  return std::clamp(kPercent, 0.0, 100.0);
}

// CPU% between two samples of one pid; 0 when not comparable (first
// sighting, pid reuse, clock anomaly). Windows below 50 ms report 0 - a
// sub-jiffy window would otherwise explode into a huge percentage.
double DeltaCpuPercent(std::uint64_t prev_ticks,
                       std::chrono::steady_clock::time_point prev_time,
                       std::uint64_t ticks,
                       std::chrono::steady_clock::time_point now) {
  const auto kElapsed = std::chrono::duration<double>(now - prev_time).count();
  const auto kClockTicks = static_cast<double>(sysconf(_SC_CLK_TCK));
  constexpr double kMinWindowSec = 0.05;
  if (kElapsed < kMinWindowSec || ticks < prev_ticks || kClockTicks <= 0) {
    return 0.0;
  }
  return 100.0 * static_cast<double>(ticks - prev_ticks) / kClockTicks /
         kElapsed;
}

std::vector<ProcessInfo> ProcessMonitor::GetProcesses(
    const std::string& proc_root) {
  constexpr std::size_t kProcessLimit = 200;
  struct PrevProcess {
    std::uint64_t start_time = 0;
    std::uint64_t ticks = 0;
    std::chrono::steady_clock::time_point time;
  };
  using PrevSample = std::unordered_map<int, PrevProcess>;
  // Previous process instance per pid. Rebuilt from the live set on every
  // scan so exited pids are pruned; start_time rejects reused pids.
  static PrevSample previous;
  PrevSample current;
  const auto kNow = std::chrono::steady_clock::now();
  const double kMemTotal = MemTotalBytes(proc_root);

  std::vector<ProcessInfo> processes;
  DIR* proc = opendir(proc_root.c_str());
  if (proc == nullptr) {
    return processes;
  }
  for (dirent* entry = readdir(proc); entry != nullptr; entry = readdir(proc)) {
    const auto kParsedPid = ParsePidEntry(entry->d_name);
    if (!kParsedPid) {
      continue;
    }
    const int kPid = *kParsedPid;
    const std::string kBase = proc_root + "/" + entry->d_name;
    ProcStat proc_stat;
    if (!ReadProcStat(kBase, proc_stat)) {
      continue;  // process exited mid-scan
    }
    const auto kUser = ProcessUser(kBase);
    const auto kMem = ProcessMemPercent(kBase, kMemTotal);
    if (!kUser || !kMem) {
      continue;  // process exited between stat and status/statm reads
    }

    ProcessInfo info;
    info.pid = kPid;
    info.ppid = proc_stat.ppid;
    info.name = proc_stat.comm;
    info.user = *kUser;
    info.mem_percent = *kMem;
    info.start_time = proc_stat.start_time;

    const std::uint64_t kTicks = proc_stat.utime + proc_stat.stime;
    const auto kPrev = previous.find(kPid);
    if (kPrev != previous.end() &&
        kPrev->second.start_time == proc_stat.start_time) {
      info.cpu_percent = DeltaCpuPercent(kPrev->second.ticks,
                                         kPrev->second.time, kTicks, kNow);
    }
    current[kPid] = PrevProcess{
        .start_time = proc_stat.start_time,
        .ticks = kTicks,
        .time = kNow,
    };

    processes.push_back(std::move(info));
  }
  closedir(proc);
  previous = std::move(current);

  std::ranges::sort(processes, [](const ProcessInfo& a, const ProcessInfo& b) {
    return a.cpu_percent > b.cpu_percent;
  });
  if (processes.size() > kProcessLimit) {
    processes.resize(kProcessLimit);
  }
  return processes;
}

std::int64_t StatusKb(const std::string& line) {
  const auto kColon = line.find(':');
  if (kColon == std::string::npos) {
    return 0;
  }
  std::istringstream ss(line.substr(kColon + 1));
  std::int64_t kb = 0;
  ss >> kb;
  return kb;
}

bool ProcessMonitor::IsResourceHeavy(const ProcessInfo& process) {
  return process.cpu_percent >= kHeavyProcessCpuPercent ||
         process.mem_percent >= kHeavyProcessMemPercent;
}

ProcessDetail ProcessMonitor::GetProcessDetail(int pid,
                                               const std::string& proc_root) {
  ProcessDetail detail;
  if (pid <= 0) {
    return detail;
  }
  const std::string kBase = proc_root + "/" + std::to_string(pid);
  ProcStat proc_stat;
  if (!ReadProcStat(kBase, proc_stat)) {
    return detail;  // no such pid, or it exited before we read it
  }
  detail.exists = true;
  detail.start_time = proc_stat.start_time;

  std::ifstream cmdline_file(kBase + "/cmdline");
  if (cmdline_file.is_open()) {
    std::ostringstream buffer;
    buffer << cmdline_file.rdbuf();
    detail.cmdline = buffer.str();
    std::ranges::replace(detail.cmdline, '\0', ' ');
    while (!detail.cmdline.empty() && detail.cmdline.back() == ' ') {
      detail.cmdline.pop_back();
    }
    detail.cmdline_readable = true;
  }

  std::ifstream status_file(kBase + "/status");
  detail.status_readable = status_file.is_open();
  std::string line;
  while (std::getline(status_file, line)) {
    if (line.starts_with("State:")) {
      // Value is the rest of the line, e.g. "R (running)".
      std::istringstream ss(line.substr(6));
      std::getline(ss >> std::ws, detail.state);
    } else if (line.starts_with("VmRSS:")) {
      detail.vm_rss_kb = StatusKb(line);
    } else if (line.starts_with("VmSize:")) {
      detail.vm_size_kb = StatusKb(line);
    }
  }

  // Recheck the process instance after the per-file reads so a pid that
  // vanished or was reused mid-read reports gone, not partial zeros.
  ProcStat after;
  if (!ReadProcStat(kBase, after) || after.start_time != proc_stat.start_time) {
    return ProcessDetail{};
  }
  return detail;
}

std::vector<ProcessChild> ProcessMonitor::GetChildren(
    int ppid, const std::string& proc_root) {
  std::vector<ProcessChild> children;
  if (ppid <= 0) {
    return children;
  }
  DIR* proc = opendir(proc_root.c_str());
  if (proc == nullptr) {
    return children;
  }
  for (dirent* entry = readdir(proc); entry != nullptr; entry = readdir(proc)) {
    const auto kPid = ParsePidEntry(entry->d_name);
    if (!kPid) {
      continue;
    }
    const std::string kBase = proc_root + "/" + entry->d_name;
    ProcStat proc_stat;
    if (!ReadProcStat(kBase, proc_stat) || proc_stat.ppid != ppid) {
      continue;  // process exited mid-scan or has another parent
    }
    children.push_back(ProcessChild{
        .pid = *kPid,
        .name = proc_stat.comm,
    });
  }
  closedir(proc);
  return children;
}

std::string_view ProcessMonitor::KillProcess(
    int pid, int sig, std::uint64_t expected_start_time) {
  if (pid <= 1 || pid == getpid()) {
    return "pid invalid";
  }
  if (sig != SIGTERM && sig != SIGKILL) {
    return "signal invalid";
  }
  // Zero is the kernel-thread/boot identity value and means the caller has
  // no verified instance to match against.
  if (expected_start_time == 0) {
    return "process changed";
  }
  // ponytail: rechecking stat narrows but cannot close the PID reuse window
  // before kill(); switch to pidfd_send_signal if the kernel floor allows.
  ProcStat current;
  if (!ReadProcStat("/proc/" + std::to_string(pid), current)) {
    return "process gone";
  }
  if (current.start_time != expected_start_time) {
    return "process changed";
  }
  if (::kill(pid, sig) == 0) {
    return "";
  }
  switch (errno) {
    case EPERM:
      return "permission denied";
    case ESRCH:
      return "process gone";
    default:
      return "unknown error";
  }
}

}  // namespace tauriel
