#include "system_info.hpp"

#include <fstream>
#include <sstream>

#include <sys/statvfs.h>

namespace tauriel {

namespace {

constexpr double kBytesPerGiB = 1024.0 * 1024.0 * 1024.0;
constexpr double kBytesPerMiB = 1024.0 * 1024.0;

} // namespace

Usage SystemInfo::GetCpuUsage() {
  std::ifstream stat("/proc/stat");
  std::string line;
  std::getline(stat, line);

  std::istringstream ss(line);
  std::string cpu;
  ss >> cpu;

  CpuJiffies current{0, 0};
  std::uint64_t user = 0, nice = 0, system = 0, idle = 0, iowait = 0;
  ss >> user >> nice >> system >> idle >> iowait;

  current.idle = idle + iowait;
  current.total = user + nice + system + current.idle;

  const std::uint64_t total_delta = current.total - previous_.total;
  const std::uint64_t idle_delta = current.idle - previous_.idle;
  previous_ = current;

  double percent = 0.0;
  if (total_delta > 0) {
    percent = 100.0 * static_cast<double>(total_delta - idle_delta) /
              static_cast<double>(total_delta);
  }

  return {percent, ""};
}

Usage SystemInfo::GetMemoryUsage() {
  std::ifstream meminfo("/proc/meminfo");
  std::string line;
  std::uint64_t total_kb = 0, available_kb = 0;

  while (std::getline(meminfo, line)) {
    std::istringstream ls(line);
    std::string key;
    std::uint64_t value = 0;
    std::string unit;
    if (!(ls >> key >> value)) {
      continue;
    }
    if (key == "MemTotal:") {
      total_kb = value;
    } else if (key == "MemAvailable:") {
      available_kb = value;
    }
  }

  const double percent =
      total_kb > 0 ? 100.0 * static_cast<double>(total_kb - available_kb) /
                         static_cast<double>(total_kb)
                   : 0.0;

  std::ostringstream detail;
  detail << ((total_kb - available_kb) / 1024) << " / " << (total_kb / 1024)
         << " MB";
  return {percent, detail.str()};
}

Usage SystemInfo::GetDiskUsage(const std::string &path) {
  struct statvfs fs {};
  if (statvfs(path.c_str(), &fs) != 0 || fs.f_blocks == 0) {
    return {0.0, ""};
  }

  const double total = static_cast<double>(fs.f_blocks) * fs.f_frsize;
  const double free = static_cast<double>(fs.f_bfree) * fs.f_frsize;
  const double used = total - free;

  std::ostringstream detail;
  detail << static_cast<std::uint64_t>(used / kBytesPerGiB) << " / "
         << static_cast<std::uint64_t>(total / kBytesPerGiB) << " GB";
  (void)kBytesPerMiB;
  return {100.0 * used / total, detail.str()};
}

} // namespace tauriel
