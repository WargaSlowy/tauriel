#include "tauriel/monitoring/storage/storage_monitor.hpp"

#include <dirent.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "tauriel/hardware/disk_info.hpp"

namespace tauriel {

namespace {

constexpr double kBytesPerMb = 1024.0 * 1024.0;
constexpr double kSectorBytes = 512.0;

double ElapsedSeconds(std::chrono::steady_clock::time_point then) {
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - then)
      .count();
}

}  // namespace

DiskUsage StorageMonitor::GetDiskUsage(const std::string& path) {
  struct statvfs fs{};
  if (statvfs(path.c_str(), &fs) != 0 || fs.f_blocks == 0) {
    return {};
  }

  const auto kBlocks = static_cast<double>(fs.f_blocks);
  const double kUsed = kBlocks - static_cast<double>(fs.f_bfree);
  const auto kUserFree = static_cast<double>(fs.f_bavail);
  const double kReserved = static_cast<double>(fs.f_bfree) - kUserFree;

  DiskUsage usage;
  usage.used_percent = 100.0 * kUsed / kBlocks;
  usage.free_percent = 100.0 * kUserFree / kBlocks;
  usage.system_percent = 100.0 * kReserved / kBlocks;

  // Total size in GB from block count * block size.
  usage.total_gb =
      static_cast<std::int64_t>((kBlocks * static_cast<double>(fs.f_frsize)) /
                                (1024.0 * 1024.0 * 1024.0));

  // Filesystem type via /proc/mounts lookup.
  usage.fstype = FilesystemType(path);
  if (usage.fstype.empty()) {
    usage.fstype = "n/a";
  }

  return usage;
}

std::string StorageMonitor::FilesystemType(const std::string& path) {
  // Resolve the mount point for this path by scanning /proc/mounts. The
  // longest matching mount prefix wins (nested mounts shadow their parent).
  std::string best_mount;
  std::string best_type;
  std::ifstream mounts("/proc/mounts");
  std::string line;
  while (std::getline(mounts, line)) {
    std::istringstream ss(line);
    std::string device;
    std::string mount;
    std::string fstype;
    if (!(ss >> device >> mount >> fstype)) {
      continue;
    }
    // path must be under this mount: exact match or mount is a prefix followed
    // by '/'. Skip "/" special-cased as prefix of everything.
    bool matches = (path == mount) ||
                   (path.size() > mount.size() && path.starts_with(mount) &&
                    path[mount.size()] == '/');
    if (matches && mount.size() > best_mount.size()) {
      best_mount = mount;
      best_type = fstype;
    }
  }
  return best_type;
}

namespace {

struct DirectoryTotals {
  std::int64_t bytes = 0;
  std::size_t files = 0;
  std::size_t skipped = 0;
};

bool ScanCancelled(const std::atomic_bool* cancel) {
  return cancel != nullptr && cancel->load();
}

std::int64_t EntryBytes(const struct stat& st) {
  if (st.st_blocks > 0) {
    return static_cast<std::int64_t>(st.st_blocks) * 512;
  }
  return st.st_size > 0 ? static_cast<std::int64_t>(st.st_size) : 0;
}

// Walks one directory on the same filesystem as its root. Directories that
// cannot be opened are counted as skipped; cancellation stops at the next
// entry.
void WalkDirectory(const std::string& path, dev_t root_dev,
                   const std::atomic_bool* cancel, DirectoryTotals& totals) {
  if (ScanCancelled(cancel)) {
    return;
  }
  DIR* dir = opendir(path.c_str());
  if (dir == nullptr) {
    ++totals.skipped;
    return;
  }
  while (const dirent* entry = readdir(dir)) {
    if (ScanCancelled(cancel)) {
      break;
    }
    const std::string_view kName = entry->d_name;
    if (kName == "." || kName == "..") {
      continue;
    }
    const std::string kChild = path + "/" + std::string(kName);
    struct stat st{};
    if (lstat(kChild.c_str(), &st) != 0) {
      ++totals.skipped;
      continue;
    }
    if (S_ISREG(st.st_mode)) {
      totals.bytes += EntryBytes(st);
      ++totals.files;
    } else if (S_ISDIR(st.st_mode) && st.st_dev == root_dev) {
      WalkDirectory(kChild, root_dev, cancel, totals);
    }
  }
  closedir(dir);
}

}  // namespace

std::vector<MountedFilesystem> StorageMonitor::ListMountedFilesystems() {
  // /proc/mounts and statvfs are the kernel interface, identical on every
  // distro; no df/lsblk subprocess or localized output involved.
  static const std::array<std::string_view, 21> kPseudoFs = {
      "proc",        "sysfs",      "devtmpfs",   "devpts",  "cgroup",
      "cgroup2",     "securityfs", "debugfs",    "tracefs", "pstore",
      "bpf",         "configfs",   "fusectl",    "mqueue",  "hugetlbfs",
      "binfmt_misc", "autofs",     "rpc_pipefs", "nsfs",    "selinuxfs",
      "efivarfs",
  };
  auto decode = [](std::string s) {
    const auto kReplaceAll = [](std::string& text, std::string_view from,
                                char to) {
      std::size_t pos = 0;
      while ((pos = text.find(from, pos)) != std::string::npos) {
        text.replace(pos, from.size(), 1, to);
        ++pos;
      }
    };
    kReplaceAll(s, "\\040", ' ');
    kReplaceAll(s, "\\011", '\t');
    kReplaceAll(s, "\\012", '\n');
    kReplaceAll(s, "\\134", '\\');
    return s;
  };
  std::vector<MountedFilesystem> result;
  std::ifstream mounts("/proc/mounts");
  std::string line;
  while (std::getline(mounts, line)) {
    std::istringstream ss(line);
    std::string device;
    std::string mount;
    std::string fstype;
    if (!(ss >> device >> mount >> fstype)) {
      continue;
    }
    if (std::ranges::find(kPseudoFs, std::string_view(fstype)) !=
        kPseudoFs.end()) {
      continue;
    }
    struct statvfs fs{};
    const std::string kMount = decode(mount);
    if (statvfs(kMount.c_str(), &fs) != 0) {
      continue;
    }
    const auto kBlockSize = static_cast<std::int64_t>(fs.f_frsize);
    MountedFilesystem entry;
    entry.device = decode(device);
    entry.mount = kMount;
    entry.fstype = fstype;
    entry.total_bytes = static_cast<std::int64_t>(fs.f_blocks) * kBlockSize;
    entry.used_bytes =
        static_cast<std::int64_t>(fs.f_blocks - fs.f_bfree) * kBlockSize;
    entry.avail_bytes = static_cast<std::int64_t>(fs.f_bavail) * kBlockSize;
    result.push_back(std::move(entry));
  }
  return result;
}

DirectoryScanResult StorageMonitor::ScanLargestDirectories(
    const std::string& root, std::size_t limit,
    const std::atomic_bool* cancel) {
  DirectoryScanResult result;
  struct stat root_st{};
  if (stat(root.c_str(), &root_st) != 0) {
    result.error = "cannot read " + root + ": " + std::strerror(errno);
    return result;
  }
  if (!S_ISDIR(root_st.st_mode)) {
    result.error = root + " is not a directory";
    return result;
  }
  if (ScanCancelled(cancel)) {
    result.cancelled = true;
    return result;
  }
  DIR* dir = opendir(root.c_str());
  if (dir == nullptr) {
    result.error = "cannot read " + root + ": " + std::strerror(errno);
    return result;
  }
  result.readable = true;
  DirectoryTotals totals;
  std::vector<DirectoryUsage> directories;
  while (const dirent* entry = readdir(dir)) {
    if (ScanCancelled(cancel)) {
      closedir(dir);
      result.cancelled = true;
      result.directories.clear();
      return result;
    }
    const std::string_view kName = entry->d_name;
    if (kName == "." || kName == "..") {
      continue;
    }
    const std::string kChild = root + "/" + std::string(kName);
    struct stat st{};
    if (lstat(kChild.c_str(), &st) != 0) {
      ++totals.skipped;
      continue;
    }
    if (S_ISREG(st.st_mode)) {
      totals.bytes += EntryBytes(st);
      ++totals.files;
    } else if (S_ISDIR(st.st_mode) && st.st_dev == root_st.st_dev) {
      DirectoryTotals child;
      WalkDirectory(kChild, root_st.st_dev, cancel, child);
      if (ScanCancelled(cancel)) {
        closedir(dir);
        result.cancelled = true;
        result.directories.clear();
        return result;
      }
      totals.bytes += child.bytes;
      totals.files += child.files;
      totals.skipped += child.skipped;
      directories.push_back(DirectoryUsage{
          .path = kChild,
          .bytes = child.bytes,
          .files = child.files,
      });
    }
  }
  closedir(dir);
  std::ranges::sort(directories,
                    [](const DirectoryUsage& a, const DirectoryUsage& b) {
                      if (a.bytes != b.bytes) {
                        return a.bytes > b.bytes;
                      }
                      return a.path < b.path;
                    });
  if (limit > 0 && directories.size() > limit) {
    directories.resize(limit);
  }
  result.directories = std::move(directories);
  result.total_bytes = totals.bytes;
  result.total_files = totals.files;
  result.skipped = totals.skipped;
  return result;
}

std::optional<DiskCounters> StorageMonitor::ParseDiskstatsLine(
    const std::string& line, const std::string& device) {
  std::istringstream ss(line);
  std::string major;
  std::string minor;
  std::string name;
  if (!(ss >> major >> minor >> name) || name != device) {
    return std::nullopt;
  }
  // Fields after the name: reads completed, reads merged, sectors read,
  // ms reading, writes completed, writes merged, sectors written, ms
  // writing, ios in flight, ms doing io.
  std::uint64_t skip = 0;
  DiskCounters counters;
  if (!(ss >> skip >> skip >> counters.read_sectors >> skip)) {
    return std::nullopt;
  }
  if (!(ss >> skip >> skip >> counters.written_sectors >> skip >> skip >>
        counters.io_ms)) {
    return std::nullopt;
  }
  return counters;
}

std::map<std::string, DiskCounters> StorageMonitor::ListDiskCounters() {
  std::map<std::string, DiskCounters> counters;
  std::ifstream diskstats("/proc/diskstats");
  std::string line;
  while (std::getline(diskstats, line)) {
    std::istringstream ss(line);
    std::string major;
    std::string minor;
    std::string name;
    if (!(ss >> major >> minor >> name)) {
      continue;
    }
    const auto kParsed = ParseDiskstatsLine(line, name);
    if (kParsed.has_value()) {
      counters[name] = *kParsed;
    }
  }
  return counters;
}

void StorageMonitor::SetDiskDevice(const std::string& name) {
  disk_name_ = name;
  if (!disk_name_.empty()) {
    const auto kNames = DiskInfoReader::ListWholeDisks();
    if (std::ranges::find(kNames, disk_name_) == kNames.end()) {
      disk_name_.clear();  // gone or mistyped: fall back to the auto pick
    }
  }
  disk_primed_ = false;
  disk_prev_ = {};
}

IoRate StorageMonitor::GetDiskIo() {
  IoRate rate;
  if (disk_name_.empty()) {
    const auto kNames = DiskInfoReader::ListWholeDisks();
    if (kNames.empty()) {
      return rate;
    }
    disk_name_ = kNames.front();
  }
  rate.device = disk_name_;

  const auto kAllCounters = ListDiskCounters();
  const auto kIt = kAllCounters.find(disk_name_);
  if (kIt == kAllCounters.end()) {
    return rate;
  }
  const DiskCounters& counters = kIt->second;

  const auto kNow = std::chrono::steady_clock::now();
  if (disk_primed_) {
    const double kElapsed = ElapsedSeconds(disk_prev_.time);
    if (kElapsed > 0 && counters.read_sectors >= disk_prev_.sectors_read &&
        counters.written_sectors >= disk_prev_.sectors_written) {
      rate.read_mb_s =
          static_cast<double>(counters.read_sectors - disk_prev_.sectors_read) *
          kSectorBytes / kElapsed / kBytesPerMb;
      rate.write_mb_s = static_cast<double>(counters.written_sectors -
                                            disk_prev_.sectors_written) *
                        kSectorBytes / kElapsed / kBytesPerMb;
      const auto kBusyMs =
          static_cast<double>(counters.io_ms - disk_prev_.ms_io);
      rate.util_percent = 100.0 * kBusyMs / (kElapsed * 1000.0);
      rate.util_percent = std::max<double>(rate.util_percent, 0);
      rate.util_percent = std::min<double>(rate.util_percent, 100);
    }
  }
  disk_prev_ = {
      .sectors_read = counters.read_sectors,
      .sectors_written = counters.written_sectors,
      .ms_io = counters.io_ms,
      .time = kNow,
  };
  disk_primed_ = true;
  return rate;
}

}  // namespace tauriel
