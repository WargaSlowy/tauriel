#ifndef TAURIEL_MONITORING_STORAGE_STORAGE_MONITOR_HPP
#define TAURIEL_MONITORING_STORAGE_STORAGE_MONITOR_HPP

#include <atomic>
#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace tauriel {

struct DiskUsage {
  double used_percent = 0;
  double free_percent = 0;
  double system_percent = 0;
  std::string fstype = "n/a";  // filesystem type, "n/a" when unreadable
  std::int64_t total_gb = 0;
};

// One entry of /proc/mounts with byte sizes from statvfs. Pseudo
// filesystems (proc, sysfs, cgroup2, ...) are filtered out by the reader.
struct MountedFilesystem {
  std::string device;
  std::string mount;
  std::string fstype;
  std::int64_t total_bytes = 0;
  std::int64_t used_bytes = 0;
  std::int64_t avail_bytes = 0;
};

struct DirectoryUsage {
  std::string path;
  std::int64_t bytes = 0;
  std::size_t files = 0;
};

// Result of walking one root directory without following symlinks.
struct DirectoryScanResult {
  bool readable = false;
  bool cancelled = false;
  std::string error;
  std::vector<DirectoryUsage> directories;  // sorted, capped at limit
  std::int64_t total_bytes = 0;
  std::size_t total_files = 0;
  std::size_t skipped = 0;  // unreadable directories
};

struct IoRate {
  double read_mb_s = 0;
  double write_mb_s = 0;
  double util_percent = 0;
  std::string device;
};

// Raw /proc/diskstats counters for one block device. Kernel sectors are
// 512 bytes regardless of the filesystem block size.
struct DiskCounters {
  std::uint64_t read_sectors = 0;
  std::uint64_t written_sectors = 0;
  std::uint64_t io_ms = 0;
};

class StorageMonitor {
 public:
  void SetDiskDevice(const std::string& name);
  IoRate GetDiskIo();

  static DiskUsage GetDiskUsage(const std::string& path = "/");
  static std::vector<MountedFilesystem> ListMountedFilesystems();
  // Immediate subdirectories of root sorted by recursive byte usage.
  // Symlinks and other filesystems are skipped; unreadable subdirectories
  // are counted in skipped and do not abort the walk. cancel may be null.
  static DirectoryScanResult ScanLargestDirectories(
      const std::string& root, std::size_t limit = 10,
      const std::atomic_bool* cancel = nullptr);
  // All block devices in /proc/diskstats, keyed by kernel name (sda,
  // nvme0n1p6, dm-0, ...). Empty when the file is unreadable.
  static std::map<std::string, DiskCounters> ListDiskCounters();
  // Pure diskstats parser for one line; nullopt when the device does not
  // match or the line is short.
  static std::optional<DiskCounters> ParseDiskstatsLine(
      const std::string& line, const std::string& device);

 private:
  // Longest matching /proc/mounts prefix for path; empty when unreadable.
  static std::string FilesystemType(const std::string& path);

  struct IoPrev {
    std::uint64_t sectors_read = 0;
    std::uint64_t sectors_written = 0;
    std::uint64_t ms_io = 0;
    std::chrono::steady_clock::time_point time;
  };

  IoPrev disk_prev_{};
  bool disk_primed_ = false;
  std::string disk_name_;
};

}  // namespace tauriel

#endif  // TAURIEL_MONITORING_STORAGE_STORAGE_MONITOR_HPP
