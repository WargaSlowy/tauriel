#ifndef TAURIEL_MONITORING_PROCESS_PROCESS_MONITOR_HPP
#define TAURIEL_MONITORING_PROCESS_PROCESS_MONITOR_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace tauriel {

struct ProcStat {
  std::string comm;
  int ppid = 0;
  std::uint64_t utime = 0;
  std::uint64_t stime = 0;
  std::uint64_t start_time = 0;  // field 22: process instance identity
};

// Apps-page red highlight thresholds (percent of one core / total RAM).
inline constexpr double kHeavyProcessCpuPercent = 50.0;
inline constexpr double kHeavyProcessMemPercent = 10.0;

struct ProcessInfo {
  int pid = 0;
  int ppid = 0;
  std::string user;
  std::string name;
  double cpu_percent = 0;
  double mem_percent = 0;
  std::uint64_t start_time = 0;
};

struct ProcessChild {
  int pid = 0;
  std::string name;
};

struct ProcessDetail {
  bool exists = false;
  bool cmdline_readable = false;
  bool status_readable = false;
  std::string cmdline;
  std::string state;
  std::int64_t vm_rss_kb = 0;
  std::int64_t vm_size_kb = 0;
  std::uint64_t start_time = 0;
};

class ProcessMonitor {
 public:
  // Sorts by CPU% desc, caps at 200 rows, and returns all-zero cpu_percent
  // on the first call (delta baseline primed). proc_root exists so fixture
  // tests can point at a temporary proc tree.
  static std::vector<ProcessInfo> GetProcesses(
      const std::string& proc_root = "/proc");

  static bool ParseProcStat(const std::string& line, ProcStat& out);
  static bool IsResourceHeavy(const ProcessInfo& process);
  static ProcessDetail GetProcessDetail(int pid,
                                        const std::string& proc_root = "/proc");
  static std::vector<ProcessChild> GetChildren(
      int ppid, const std::string& proc_root = "/proc");
  // Sends only SIGTERM or SIGKILL, to a valid pid other than init or this
  // process, after confirming start_time still identifies the same
  // process instance. "" = sent, otherwise the reason string.
  static std::string_view KillProcess(int pid, int sig,
                                      std::uint64_t expected_start_time);
};

}  // namespace tauriel

#endif  // TAURIEL_MONITORING_PROCESS_PROCESS_MONITOR_HPP
