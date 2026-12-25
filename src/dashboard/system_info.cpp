#include "system_info.hpp"

#include <arpa/inet.h>
#include <dirent.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <linux/nvme_ioctl.h>
#include <netinet/in.h>
#include <pwd.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <systemd/sd-bus.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <system_error>
#include <unordered_map>
#include <utility>

namespace tauriel {

namespace {

constexpr double kBytesPerGiB = 1024.0 * 1024.0 * 1024.0;
constexpr double kBytesPerMb = 1024.0 * 1024.0;
constexpr double kSectorBytes = 512.0;

std::string TrimStr(std::string s) {
  while (!s.empty() &&
         std::isspace(static_cast<unsigned char>(s.back())) != 0) {
    s.pop_back();
  }
  while (!s.empty() &&
         std::isspace(static_cast<unsigned char>(s.front())) != 0) {
    s.erase(s.begin());
  }
  return s;
}

std::string LowerStr(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (char c : s) {
    out.push_back(
        static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
  }
  return out;
}

// Whole-disk names: sda, vda, nvme0n1, mmcblk0. Partitions (sda1, nvme0n1p1)
// and pseudo devices (loop, ram, dm-, zram) are rejected.
bool IsWholeDisk(const std::string& name) {
  if (name.starts_with("loop") || name.starts_with("ram") ||
      name.starts_with("dm-") || name.starts_with("zram")) {
    return false;
  }
  if (name.starts_with("nvme") || name.starts_with("mmcblk")) {
    return name.find('p') == std::string::npos;
  }
  return !name.empty() &&
         (std::isalpha(static_cast<unsigned char>(name.back())) != 0);
}

// Whole-disk names in /proc/diskstats order, or empty when unreadable.
std::vector<std::string> WholeDiskNames() {
  std::vector<std::string> names;
  std::ifstream diskstats("/proc/diskstats");
  std::string line;
  while (std::getline(diskstats, line)) {
    std::istringstream ss(line);
    std::string major;
    std::string minor;
    std::string name;
    ss >> major >> minor >> name;
    if (IsWholeDisk(name)) {
      names.push_back(name);
    }
  }
  return names;
}

std::string ReadSysfsLine(const std::string& path) {
  std::ifstream in(path);
  std::string line;
  if (!in || !std::getline(in, line)) {
    return {};
  }
  return line;
}

// Target of a symlink, or "" when unreadable/not a symlink.
std::string SymlinkTarget(const std::string& path) {
  std::array<char, 4096> buf{};
  const ssize_t kLen = readlink(path.c_str(), buf.data(), buf.size() - 1);
  if (kLen <= 0) {
    return {};
  }
  buf[static_cast<std::size_t>(kLen)] = '\0';
  return {buf.data()};
}

// First /sys/class/drm/cardN/device exposing gpu_busy_percent (amdgpu);
// "" when no GPU reports utilization (e.g. Intel iGPU).
std::string FindGpuDevice() {
  DIR* drm = opendir("/sys/class/drm");
  if (drm == nullptr) {
    return {};
  }
  std::vector<std::string> cards;
  for (dirent* entry = readdir(drm); entry != nullptr; entry = readdir(drm)) {
    const std::string kName = entry->d_name;
    // card0/card1/... but not card1-DP-1 connector entries.
    if (kName.starts_with("card") && kName.size() > 4 &&
        std::ranges::all_of(kName.substr(4), [](char c) {
          return std::isdigit(static_cast<unsigned char>(c)) != 0;
        })) {
      cards.push_back(kName);
    }
  }
  closedir(drm);
  std::ranges::sort(cards);
  for (const std::string& card : cards) {
    std::ifstream probe("/sys/class/drm/" + card + "/device/gpu_busy_percent");
    if (probe) {
      return "/sys/class/drm/" + card + "/device";
    }
  }
  return {};
}

// Driver name + edge temp + sclk clock from the device's hwmon chip.
void FillHwmonSensors(tauriel::GpuInfo& info, const std::string& device) {
  DIR* hwmon = opendir((device + "/hwmon").c_str());
  if (hwmon == nullptr) {
    return;
  }
  std::vector<std::string> chips;
  for (dirent* entry = readdir(hwmon); entry != nullptr;
       entry = readdir(hwmon)) {
    if (entry->d_name[0] != '.') {
      chips.emplace_back(entry->d_name);
    }
  }
  closedir(hwmon);
  std::ranges::sort(chips);
  if (chips.empty()) {
    return;
  }
  const std::string kBase = device + "/hwmon/" + chips.front();
  info.driver = ReadSysfsLine(kBase + "/name");
  const double kMilliDeg =
      SystemInfo::ParseGpuNumber(ReadSysfsLine(kBase + "/temp1_input"));
  if (kMilliDeg >= 0) {
    info.temp_c = kMilliDeg / 1000.0;
  }
  const double kHertz =
      SystemInfo::ParseGpuNumber(ReadSysfsLine(kBase + "/freq1_input"));
  if (kHertz >= 0) {
    info.clock_mhz = kHertz / 1000000.0;
  }
}

double ElapsedSeconds(std::chrono::steady_clock::time_point then) {
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - then)
      .count();
}

// Name part of a /proc/net/dev line, i.e. "  eth0: ..." -> "eth0".
std::string NetInterfaceName(const std::string& line, std::size_t colon) {
  const auto kFirst = line.find_first_not_of(' ');
  if (kFirst == std::string::npos || kFirst >= colon) {
    return {};
  }
  return line.substr(kFirst, colon - kFirst);
}

std::optional<std::uint64_t> ParseHexField(std::string_view text) {
  if (text.empty()) {
    return std::nullopt;
  }
  std::uint64_t value = 0;
  const auto [kPtr, kEc] =
      std::from_chars(text.data(), text.data() + text.size(), value, 16);
  if (kEc != std::errc{} || kPtr != text.data() + text.size() ||
      value > std::numeric_limits<std::uint32_t>::max()) {
    return std::nullopt;
  }
  return value;
}

std::string FormatRouteGateway(std::uint64_t value) {
  std::ostringstream out;
  out << (value & 0xFFU) << '.' << ((value >> 8U) & 0xFFU) << '.'
      << ((value >> 16U) & 0xFFU) << '.' << ((value >> 24U) & 0xFFU);
  return out.str();
}

// IPv4/IPv6 addresses per interface from getifaddrs; no fork or shell.
std::map<std::string, std::vector<std::string>> ReadInterfaceAddresses() {
  std::map<std::string, std::vector<std::string>> addrs;
  ifaddrs* list = nullptr;
  if (getifaddrs(&list) != 0) {
    return addrs;
  }
  for (ifaddrs* entry = list; entry != nullptr; entry = entry->ifa_next) {
    if (entry->ifa_addr == nullptr || entry->ifa_name == nullptr) {
      continue;
    }
    const int kFamily = entry->ifa_addr->sa_family;
    if (kFamily != AF_INET && kFamily != AF_INET6) {
      continue;
    }
    const void* raw = nullptr;
    if (kFamily == AF_INET) {
      raw = &reinterpret_cast<const sockaddr_in*>(entry->ifa_addr)->sin_addr;
    } else {
      raw = &reinterpret_cast<const sockaddr_in6*>(entry->ifa_addr)->sin6_addr;
    }
    std::array<char, INET6_ADDRSTRLEN> buf{};
    if (inet_ntop(kFamily, raw, buf.data(), buf.size()) == nullptr) {
      continue;
    }
    auto& list_for_iface = addrs[entry->ifa_name];
    const std::string kAddr(buf.data());
    if (std::ranges::find(list_for_iface, kAddr) == list_for_iface.end()) {
      list_for_iface.push_back(kAddr);
    }
  }
  freeifaddrs(list);
  return addrs;
}

// Whitespace-separated tokens of an os-release ID_LIKE value.
std::vector<std::string> Tokenize(std::string_view text) {
  std::vector<std::string> tokens;
  std::istringstream ss{std::string(text)};
  std::string token;
  while (ss >> token) {
    tokens.push_back(token);
  }
  return tokens;
}

bool Contains(const std::vector<std::string>& tokens,
              const std::string& wanted) {
  return std::ranges::find(tokens, wanted) != tokens.end();
}

}  // namespace

SystemInfo::CpuJiffies SystemInfo::ParseCpuLine(const std::string& line) {
  std::istringstream ss(line);
  std::string label;
  ss >> label;

  std::uint64_t user = 0;
  std::uint64_t nice = 0;
  std::uint64_t system = 0;
  std::uint64_t idle = 0;
  std::uint64_t iowait = 0;
  std::uint64_t irq = 0;
  std::uint64_t softirq = 0;
  std::uint64_t steal = 0;
  ss >> user >> nice >> system >> idle >> iowait >> irq >> softirq >> steal;

  CpuJiffies current;
  current.idle = idle + iowait;
  current.total = user + nice + system + idle + iowait + irq + softirq + steal;
  return current;
}

double SystemInfo::GetCpuUsage() {
  std::ifstream stat("/proc/stat");
  std::string line;
  std::getline(stat, line);

  const CpuJiffies kCurrent = ParseCpuLine(line);
  if (previous_.total == 0) {
    // First sample has no baseline; prime instead of reporting a
    // since-boot average as if it were a 1s delta.
    previous_ = kCurrent;
    return 0.0;
  }
  const std::uint64_t kTotalDelta = kCurrent.total - previous_.total;
  const std::uint64_t kIdleDelta = kCurrent.idle - previous_.idle;
  previous_ = kCurrent;

  if (kTotalDelta == 0) {
    return 0.0;
  }
  return 100.0 * static_cast<double>(kTotalDelta - kIdleDelta) /
         static_cast<double>(kTotalDelta);
}

std::vector<double> SystemInfo::GetPerCoreUsage() {
  std::ifstream stat("/proc/stat");
  std::string line;

  std::vector<CpuJiffies> current;
  while (std::getline(stat, line)) {
    if (line.size() > 3 && line.starts_with("cpu") &&
        (std::isdigit(static_cast<unsigned char>(line[3])) != 0)) {
      current.push_back(ParseCpuLine(line));
    }
  }

  if (previous_cores_.size() != current.size()) {
    // No baseline yet for this core set; prime and report zeros so the
    // heatmap's first column is not a fake since-boot average.
    previous_cores_ = current;
    return std::vector<double>(current.size(), 0.0);
  }

  std::vector<double> out(current.size(), 0.0);
  for (std::size_t i = 0; i < current.size(); ++i) {
    const std::uint64_t kTotalDelta =
        current[i].total - previous_cores_[i].total;
    const std::uint64_t kIdleDelta = current[i].idle - previous_cores_[i].idle;
    if (kTotalDelta > 0) {
      out[i] = 100.0 * static_cast<double>(kTotalDelta - kIdleDelta) /
               static_cast<double>(kTotalDelta);
    }
  }
  previous_cores_ = std::move(current);
  return out;
}

MemoryUsage SystemInfo::GetMemoryUsage() {
  std::ifstream meminfo("/proc/meminfo");
  std::string line;

  std::uint64_t total = 0;
  std::uint64_t avail = 0;
  std::uint64_t free = 0;
  std::uint64_t buffers = 0;
  std::uint64_t swap_total = 0;
  std::uint64_t swap_free = 0;

  while (std::getline(meminfo, line)) {
    std::istringstream ls(line);
    std::string key;
    std::uint64_t value = 0;
    if (!(ls >> key >> value)) {
      continue;
    }
    if (key == "MemTotal:") {
      total = value;
    } else if (key == "MemAvailable:") {
      avail = value;
    } else if (key == "MemFree:") {
      free = value;
    } else if (key == "Buffers:") {
      buffers = value;
    } else if (key == "SwapTotal:") {
      swap_total = value;
    } else if (key == "SwapFree:") {
      swap_free = value;
    }
  }

  MemoryUsage usage;
  if (total == 0) {
    return usage;
  }
  const auto kPct = [total](std::uint64_t kb) {
    return 100.0 * static_cast<double>(kb) / static_cast<double>(total);
  };
  usage.used_percent = 100.0 - kPct(avail);
  usage.free_percent = kPct(free);
  usage.cached_percent = 100.0 - usage.used_percent - usage.free_percent;
  usage.cached_percent = std::max<double>(usage.cached_percent, 0);
  usage.buffers_percent = kPct(buffers);
  usage.swap_percent =
      swap_total > 0 ? 100.0 * static_cast<double>(swap_total - swap_free) /
                           static_cast<double>(swap_total)
                     : 0.0;
  // MemTotal is reported in kB: kB -> bytes -> GiB.
  usage.total_gb = static_cast<double>(total) * 1024.0 / kBytesPerGiB;
  return usage;
}

DiskUsage SystemInfo::GetDiskUsage(const std::string& path) {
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

std::string SystemInfo::FilesystemType(const std::string& path) {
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

std::vector<MountedFilesystem> SystemInfo::ListMountedFilesystems() {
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

DirectoryScanResult SystemInfo::ScanLargestDirectories(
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

std::optional<DiskCounters> SystemInfo::ParseDiskstatsLine(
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

std::map<std::string, DiskCounters> SystemInfo::ListDiskCounters() {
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

std::vector<std::string> SystemInfo::ListWholeDisks() {
  return WholeDiskNames();
}

void SystemInfo::SetDiskDevice(const std::string& name) {
  disk_name_ = name;
  if (!disk_name_.empty()) {
    const auto kNames = WholeDiskNames();
    if (std::ranges::find(kNames, disk_name_) == kNames.end()) {
      disk_name_.clear();  // gone or mistyped: fall back to the auto pick
    }
  }
  disk_primed_ = false;
  disk_prev_ = {};
}

IoRate SystemInfo::GetDiskIo() {
  IoRate rate;
  if (disk_name_.empty()) {
    const auto kNames = WholeDiskNames();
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

std::vector<NetCounters> SystemInfo::ParseProcNetDev(
    const std::string& content) {
  std::vector<NetCounters> rows;
  std::istringstream stream(content);
  std::string line;
  while (std::getline(stream, line)) {
    const auto kColon = line.find(':');
    if (kColon == std::string::npos) {
      continue;
    }
    const std::string kName = NetInterfaceName(line, kColon);
    if (kName.empty()) {
      continue;
    }
    std::istringstream fields_stream(line.substr(kColon + 1));
    // rx: bytes packets errs drop fifo frame compressed multicast
    // tx: bytes packets errs drop fifo colls carrier compressed
    std::array<std::uint64_t, 16> fields{};
    bool complete = true;
    for (std::uint64_t& field : fields) {
      if (!(fields_stream >> field)) {
        complete = false;
        break;
      }
    }
    if (!complete) {
      continue;
    }
    rows.push_back({
        .interface = kName,
        .rx_bytes = fields[0],
        .tx_bytes = fields[8],
    });
  }
  return rows;
}

NetInterfaceInfo SystemInfo::SampleNetInterface(
    const NetCounters& counter,
    const std::map<std::string, std::vector<std::string>>& addresses,
    std::chrono::steady_clock::time_point now) {
  NetInterfaceInfo info;
  info.interface = counter.interface;
  const NetStaticInfo kStatic = GetNetStaticInfo(counter.interface);
  info.type = kStatic.type;
  info.operstate = kStatic.operstate;
  info.speed = kStatic.speed;
  const auto kAddrIt = addresses.find(counter.interface);
  if (kAddrIt != addresses.end()) {
    info.addresses = kAddrIt->second;
  }
  info.rx_bytes = counter.rx_bytes;
  info.tx_bytes = counter.tx_bytes;

  const auto kPrevIt = net_prev_.find(counter.interface);
  if (kPrevIt != net_prev_.end()) {
    const double kElapsed =
        std::chrono::duration<double>(now - kPrevIt->second.time).count();
    if (kElapsed > 0 && counter.rx_bytes >= kPrevIt->second.rx_bytes &&
        counter.tx_bytes >= kPrevIt->second.tx_bytes) {
      info.rx_mb_s =
          static_cast<double>(counter.rx_bytes - kPrevIt->second.rx_bytes) /
          kElapsed / kBytesPerMb;
      info.tx_mb_s =
          static_cast<double>(counter.tx_bytes - kPrevIt->second.tx_bytes) /
          kElapsed / kBytesPerMb;
    }
  }
  net_prev_[counter.interface] = {
      .rx_bytes = counter.rx_bytes,
      .tx_bytes = counter.tx_bytes,
      .time = now,
  };
  return info;
}

void SystemInfo::SelectNetworkInterfaceIfNeeded(
    const std::vector<NetInterfaceInfo>& rows) {
  const bool kSelectedPresent =
      std::ranges::any_of(rows, [this](const NetInterfaceInfo& row) {
        return row.interface == net_iface_;
      });
  if (!net_iface_.empty() && kSelectedPresent) {
    return;
  }
  net_iface_.clear();
  for (const NetInterfaceInfo& row : rows) {
    if (row.interface != "lo" && row.operstate == "up") {
      net_iface_ = row.interface;
      return;
    }
  }
  for (const NetInterfaceInfo& row : rows) {
    if (row.interface != "lo") {
      net_iface_ = row.interface;
      return;
    }
  }
}

std::vector<NetInterfaceInfo> SystemInfo::GetNetworkInterfaces(
    const std::string& proc_net_dev) {
  std::ifstream netdev(proc_net_dev);
  if (!netdev) {
    net_prev_.clear();
    return {};
  }
  std::ostringstream buffer;
  buffer << netdev.rdbuf();
  const std::vector<NetCounters> kCounters = ParseProcNetDev(buffer.str());

  const auto kNow = std::chrono::steady_clock::now();
  const auto kAddresses = ReadInterfaceAddresses();
  std::vector<NetInterfaceInfo> rows;
  rows.reserve(kCounters.size());
  for (const NetCounters& counter : kCounters) {
    rows.push_back(SampleNetInterface(counter, kAddresses, kNow));
  }

  for (auto it = net_prev_.begin(); it != net_prev_.end();) {
    const bool kPresent = std::ranges::any_of(
        kCounters,
        [&it](const NetCounters& c) { return c.interface == it->first; });
    if (kPresent) {
      ++it;
    } else {
      it = net_prev_.erase(it);
    }
  }
  SelectNetworkInterfaceIfNeeded(rows);
  return rows;
}

void SystemInfo::SetNetworkInterface(const std::string& name) {
  net_iface_ = name;
}

std::string SystemInfo::SelectedNetworkInterface() const { return net_iface_; }

NetRate SystemInfo::GetNetworkIo() {
  const std::vector<NetInterfaceInfo> kRows = GetNetworkInterfaces();
  NetRate rate;
  for (const NetInterfaceInfo& row : kRows) {
    if (row.interface == net_iface_) {
      rate.interface = row.interface;
      rate.rx_mb_s = row.rx_mb_s;
      rate.tx_mb_s = row.tx_mb_s;
      return rate;
    }
  }
  return rate;
}

NetConnectionStatus SystemInfo::ParseProcNetRoute(const std::string& content) {
  NetConnectionStatus status;
  if (content.empty()) {
    return status;
  }
  std::istringstream stream(content);
  std::string line;
  bool header_seen = false;
  while (std::getline(stream, line)) {
    std::istringstream fields(line);
    std::string iface;
    std::string destination;
    std::string gateway;
    std::string flags;
    std::string refcnt;
    std::string use;
    std::string metric;
    std::string mask;
    std::string mtu;
    std::string window;
    std::string irtt;
    if (!(fields >> iface >> destination >> gateway >> flags >> refcnt >> use >>
          metric >> mask >> mtu >> window >> irtt)) {
      continue;
    }
    if (iface == "Iface" && destination == "Destination") {
      header_seen = true;
      continue;
    }
    const auto kDest = ParseHexField(destination);
    const auto kMask = ParseHexField(mask);
    const auto kFlags = ParseHexField(flags);
    const auto kGateway = ParseHexField(gateway);
    if (!kDest || !kMask || !kFlags || !kGateway) {
      continue;
    }
    status.available = true;
    if (!status.connected && *kDest == 0 && *kMask == 0 &&
        (*kFlags & 0x1U) != 0) {
      status.connected = true;
      status.interface = iface;
      status.gateway =
          *kGateway == 0 ? std::string{} : FormatRouteGateway(*kGateway);
    }
  }
  if (header_seen) {
    status.available = true;
  }
  return status;
}

NetConnectionStatus SystemInfo::GetNetworkRoute() {
  std::ifstream route("/proc/net/route");
  if (!route) {
    return {};
  }
  std::ostringstream buffer;
  buffer << route.rdbuf();
  return ParseProcNetRoute(buffer.str());
}

std::string SystemInfo::PathBase(const std::string& path) {
  if (path.empty() || path.back() == '/') {
    return {};
  }
  const std::size_t kSlash = path.find_last_of('/');
  return kSlash == std::string::npos ? path : path.substr(kSlash + 1);
}

std::string SystemInfo::ParseNetTypeLabel(const std::string& arphrd_code,
                                          bool has_wireless) {
  if (has_wireless) {
    return "Wi-Fi";
  }
  if (arphrd_code == "1") {
    return "Ethernet";
  }
  if (arphrd_code == "772") {
    return "Loopback";
  }
  return arphrd_code;
}

NetStaticInfo SystemInfo::GetNetStaticInfo(const std::string& iface) {
  NetStaticInfo info;
  info.interface = iface;
  if (iface.empty()) {
    return info;
  }
  const std::string kBase = "/sys/class/net/" + iface;
  info.driver = PathBase(SymlinkTarget(kBase + "/device/driver"));
  info.type =
      ParseNetTypeLabel(ReadSysfsLine(kBase + "/type"),
                        access((kBase + "/wireless").c_str(), F_OK) == 0);
  info.bus = PathBase(SymlinkTarget(kBase + "/device"));
  info.vendor_id = ReadSysfsLine(kBase + "/device/vendor");
  info.device_id = ReadSysfsLine(kBase + "/device/device");
  info.mac = ReadSysfsLine(kBase + "/address");
  info.mtu = ReadSysfsLine(kBase + "/mtu");
  info.operstate = ReadSysfsLine(kBase + "/operstate");
  info.speed = ReadSysfsLine(kBase + "/speed");
  info.duplex = ReadSysfsLine(kBase + "/duplex");
  return info;
}

LoadAverage SystemInfo::GetLoad() {
  std::ifstream loadavg("/proc/loadavg");
  LoadAverage load;
  loadavg >> load.m1 >> load.m5 >> load.m15;
  return load;
}

std::string SystemInfo::GetUptime() {
  std::ifstream uptime("/proc/uptime");
  double seconds = 0;
  uptime >> seconds;

  const auto kTotal = static_cast<int64_t>(seconds);
  const int64_t kDays = kTotal / 86400;
  const int64_t kHours = (kTotal % 86400) / 3600;
  const int64_t kMinutes = (kTotal % 3600) / 60;

  std::ostringstream out;
  if (kDays > 0) {
    out << kDays << "d " << kHours << "h";
  } else if (kHours > 0) {
    out << kHours << "h " << kMinutes << "m";
  } else {
    out << kMinutes << "m";
  }
  return out.str();
}

std::string SystemInfo::GetKernel() {
  struct utsname info{};
  if (uname(&info) != 0) {
    return {};
  }
  return info.release;
}

CpuStaticInfo SystemInfo::ParseCpuInfo(const std::string& content) {
  CpuStaticInfo info;
  std::istringstream stream(content);
  std::string line;
  while (std::getline(stream, line)) {
    const auto kColon = line.find(':');
    // Some cpuinfo lines end right after the colon ("bugs\t\t:"): there is
    // no value, and substr(kColon + 2) would be out of range.
    if (kColon == std::string::npos || kColon + 2 > line.size()) {
      continue;
    }
    const std::string kValue = line.substr(kColon + 2);
    if ((line.starts_with("model name") || line.starts_with("Hardware") ||
         line.starts_with("Processor")) &&
        info.model.empty()) {
      info.model = kValue;  // ARM boards may lack "model name"
    } else if (line.starts_with("vendor_id") && info.vendor.empty()) {
      info.vendor = kValue;
    } else if (line.starts_with("processor")) {
      ++info.core_count;  // count logical cores
    }
  }
  if (info.vendor.empty()) {
    info.vendor = "unknown";  // ARM: no vendor field, honest placeholder
  }
  return info;
}

CpuStaticInfo SystemInfo::GetCpuStaticInfo() {
  // Parsed once: /proc/cpuinfo never changes while the process runs.
  static const CpuStaticInfo kInfo = [] {
    std::ifstream cpuinfo("/proc/cpuinfo");
    std::ostringstream buffer;
    buffer << cpuinfo.rdbuf();
    CpuStaticInfo info = ParseCpuInfo(buffer.str());
    struct utsname uname_info{};
    if (uname(&uname_info) == 0) {
      info.architecture = uname_info.machine;
    }
    std::ifstream freq("/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq");
    std::int64_t khz = 0;
    if (freq >> khz && khz > 0) {
      info.max_freq_mhz = khz / 1000;
    }
    return info;
  }();
  return kInfo;
}

std::vector<CpuTemperature> SystemInfo::GetCpuTemperature(
    const std::string& hwmon_root) {
  std::vector<CpuTemperature> temps;
  DIR* hwmon = opendir(hwmon_root.c_str());
  if (hwmon == nullptr) {
    return temps;
  }
  std::vector<std::string> chips;
  for (dirent* entry = readdir(hwmon); entry != nullptr;
       entry = readdir(hwmon)) {
    if (entry->d_name[0] != '.') {
      chips.emplace_back(entry->d_name);
    }
  }
  closedir(hwmon);
  std::ranges::sort(chips);

  for (const std::string& chip : chips) {
    std::string base = hwmon_root;
    base += '/';
    base += chip;
    DIR* dir = opendir(base.c_str());
    if (dir == nullptr) {
      continue;
    }
    std::vector<std::string> inputs;
    for (dirent* entry = readdir(dir); entry != nullptr; entry = readdir(dir)) {
      const std::string kName = entry->d_name;
      if (kName.starts_with("temp") && kName.ends_with("_input")) {
        inputs.push_back(kName);
      }
    }
    closedir(dir);
    std::ranges::sort(inputs);

    for (const std::string& file : inputs) {
      std::string path = base;
      path += '/';
      path += file;
      const auto kCelsius =
          SystemInfo::ParseMillidegreesCelsius(ReadSysfsLine(path));
      if (!kCelsius) {
        continue;
      }
      std::string label = chip;
      std::string label_path = base;
      label_path += '/';
      label_path.append(file, 0, file.size() - 6);
      label_path += "_label";
      std::ifstream label_file(label_path);
      std::string line;
      if (std::getline(label_file, line) && !line.empty()) {
        label = line;
      }
      temps.push_back({.label = label, .celsius = *kCelsius});
    }
  }
  return temps;
}

namespace {

int ReadUdisksRotationRate(const std::string& disk);
std::string ReadNandFlashType(const std::string& disk,
                              std::string_view standard);

std::string HwmonFilePath(const std::string& base, const std::string& stem,
                          std::string_view suffix) {
  std::string path = base;
  path += '/';
  path += stem;
  path += suffix;
  return path;
}

std::vector<std::string> HwmonTempStems(const std::string& base) {
  std::vector<std::string> stems;
  DIR* dir = opendir(base.c_str());
  if (dir == nullptr) {
    return stems;
  }
  for (dirent* entry = readdir(dir); entry != nullptr; entry = readdir(dir)) {
    const std::string_view kFile = entry->d_name;
    if (kFile.starts_with("temp") && kFile.ends_with("_input")) {
      stems.emplace_back(kFile.substr(0, kFile.size() - 6));
    }
  }
  closedir(dir);
  std::ranges::sort(stems);
  return stems;
}

std::optional<std::pair<std::string, double>> ReadHwmonTemp(
    const std::string& base, const std::vector<std::string>& stems) {
  const auto kRead = [&](const std::string& stem) {
    return SystemInfo::ParseMillidegreesCelsius(
        ReadSysfsLine(HwmonFilePath(base, stem, "_input")));
  };
  if (std::ranges::find(stems, "temp1") != stems.end()) {
    if (const auto kTemp = kRead("temp1")) {
      return std::pair{"temp1", *kTemp};
    }
  }
  for (const std::string& stem : stems) {
    if (const auto kTemp = kRead(stem)) {
      return std::pair{stem, *kTemp};
    }
  }
  return std::nullopt;
}

std::string HwmonDevice(const std::string& base, const std::string& chip) {
  std::error_code ec;
  const std::filesystem::path kDevice =
      std::filesystem::canonical(base + "/device", ec);
  const std::string kName = ec ? std::string() : kDevice.filename().string();
  return kName.empty() ? chip : kName;
}

std::optional<DiskTemperature> ReadDiskTemperatureChip(
    const std::string& chip, const std::string& hwmon_root) {
  std::string base = hwmon_root;
  base += '/';
  base += chip;
  const std::string kChipName = TrimStr(ReadSysfsLine(base + "/name"));
  if (!SystemInfo::IsDiskTemperatureChip(kChipName)) {
    return std::nullopt;
  }
  const auto kTemp = ReadHwmonTemp(base, HwmonTempStems(base));
  if (!kTemp.has_value()) {
    return std::nullopt;
  }
  std::string label =
      TrimStr(ReadSysfsLine(HwmonFilePath(base, kTemp->first, "_label")));
  if (label.empty()) {
    label = kChipName;
  }
  return DiskTemperature{
      .device = HwmonDevice(base, chip),
      .label = std::move(label),
      .celsius = kTemp->second,
  };
}

std::vector<std::string> DiskHwmonChips(const std::string& hwmon_root) {
  std::vector<std::string> chips;
  DIR* root = opendir(hwmon_root.c_str());
  if (root == nullptr) {
    return chips;
  }
  for (dirent* entry = readdir(root); entry != nullptr; entry = readdir(root)) {
    const std::string_view kName = entry->d_name;
    if (kName.starts_with("hwmon")) {
      chips.emplace_back(kName);
    }
  }
  closedir(root);
  std::ranges::sort(chips);
  return chips;
}

}  // namespace

bool SystemInfo::IsDiskTemperatureChip(std::string_view name) {
  return name == "nvme" || name == "drivetemp";
}

std::optional<double> SystemInfo::ParseMillidegreesCelsius(
    const std::string& content) {
  std::istringstream stream(content);
  double milli = 0;
  if (!(stream >> milli)) {
    return std::nullopt;
  }
  const double kCelsius = milli / 1000.0;
  // Some hwmon drivers report absolute zero (-273.15 C) when no sensor is
  // available; reject it and any other non-physical reading.
  if (!std::isfinite(kCelsius) || kCelsius <= -273.15) {
    return std::nullopt;
  }
  return kCelsius;
}

std::vector<DiskTemperature> SystemInfo::GetDiskTemperatures(
    const std::string& hwmon_root) {
  std::vector<DiskTemperature> temps;
  for (const std::string& chip : DiskHwmonChips(hwmon_root)) {
    if (auto entry = ReadDiskTemperatureChip(chip, hwmon_root)) {
      temps.push_back(std::move(*entry));
    }
  }
  std::ranges::sort(temps,
                    [](const DiskTemperature& a, const DiskTemperature& b) {
                      if (a.device != b.device) {
                        return a.device < b.device;
                      }
                      if (a.label != b.label) {
                        return a.label < b.label;
                      }
                      return a.celsius < b.celsius;
                    });
  return temps;
}

std::string_view SystemInfo::DiskStandard(std::string_view driver,
                                          std::string_view device_path) {
  if (driver == "nvme" ||
      device_path.find("/nvme/") != std::string_view::npos) {
    return "NVMe";
  }
  if (driver == "ahci" || driver == "ata_piix" ||
      device_path.find("/ata") != std::string_view::npos) {
    return "ATA";
  }
  if (driver == "mmcblk") {
    return "MMC";
  }
  if (driver == "virtio_blk") {
    return "VirtIO";
  }
  if (driver == "sd" || driver == "sr") {
    return "SCSI";
  }
  return "n/a";
}

std::string SystemInfo::FormatDiskFeatures(std::string_view transport,
                                           bool trim, bool write_cache,
                                           bool hmb) {
  std::vector<std::string> parts;
  if (!transport.empty()) {
    std::string label(transport);
    for (char& c : label) {
      c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    parts.push_back(std::move(label));
  }
  if (trim) {
    parts.emplace_back("TRIM");
  }
  if (write_cache) {
    parts.emplace_back("WRITE CACHE");
  }
  if (hmb) {
    parts.emplace_back("HMB");
  }
  std::string out;
  for (const std::string& part : parts) {
    if (!out.empty()) {
      out += " · ";
    }
    out += part;
  }
  return out;
}

std::string SystemInfo::FormatRotationRate(int rpm) {
  if (rpm <= 0) {
    return {};
  }
  return std::to_string(rpm) + " RPM";
}

std::string SystemInfo::ParseNandFlashType(std::string_view output) {
  static constexpr std::array<std::string_view, 5> kTypes = {
      "SLC", "MLC", "TLC", "QLC", "PLC",
  };
  std::size_t pos = 0;
  while (pos < output.size()) {
    const std::size_t kEnd = output.find('\n', pos);
    std::string_view line = output.substr(pos, kEnd == std::string_view::npos
                                                   ? std::string_view::npos
                                                   : kEnd - pos);
    pos = kEnd == std::string_view::npos ? output.size() : kEnd + 1;
    if (!line.starts_with("Bank")) {
      continue;
    }
    while (!line.empty() &&
           std::isspace(static_cast<unsigned char>(line.back())) != 0) {
      line.remove_suffix(1);
    }
    const std::size_t kSpace = line.find_last_of(" \t\r");
    const std::string_view kToken =
        kSpace == std::string_view::npos ? line : line.substr(kSpace + 1);
    for (const std::string_view kType : kTypes) {
      if (kToken == kType) {
        return std::string(kType);
      }
    }
  }
  return {};
}

DiskInfo SystemInfo::GetDiskInfo(const std::string& device) {
  DiskInfo info;
  const std::vector<std::string> kDisks = WholeDiskNames();
  std::string disk = TrimStr(device);
  if (disk.empty()) {
    if (kDisks.empty()) {
      return info;
    }
    disk = kDisks.front();
  } else if (std::ranges::find(kDisks, disk) == kDisks.end()) {
    return info;
  }
  info.device = disk;
  const std::string kBase = "/sys/block/" + disk;
  info.rotational = TrimStr(ReadSysfsLine(kBase + "/queue/rotational")) == "1";
  if (info.rotational) {
    info.rotation_rate = ReadUdisksRotationRate(disk);
  }
  const std::string kDevice = kBase + "/device";
  std::error_code ec;
  const std::filesystem::path kReal = std::filesystem::canonical(kDevice, ec);
  const std::string kPath = ec ? kDevice : kReal.string();

  info.serial = TrimStr(ReadSysfsLine(kDevice + "/serial"));
  info.firmware = TrimStr(ReadSysfsLine(kDevice + "/firmware_rev"));
  if (info.firmware.empty()) {
    info.firmware = TrimStr(ReadSysfsLine(kDevice + "/rev"));
  }
  for (const std::string_view kSuffix :
       {std::string_view("/driver"), std::string_view("/device/driver")}) {
    std::string target = kDevice;
    target += kSuffix;
    const std::string kLink = SymlinkTarget(target);
    if (!kLink.empty()) {
      info.driver = PathBase(kLink);
      break;
    }
  }
  const std::string kTransport = TrimStr(ReadSysfsLine(kDevice + "/transport"));
  info.standard = std::string(DiskStandard(info.driver, kPath));

  std::int64_t discard_bytes = 0;
  std::istringstream discard_stream(
      ReadSysfsLine(kBase + "/queue/discard_max_bytes"));
  const bool kTrim = (discard_stream >> discard_bytes) && discard_bytes > 0;
  const std::string kWriteCache =
      TrimStr(ReadSysfsLine(kBase + "/queue/write_cache"));
  const bool kHasWriteCache = !kWriteCache.empty() && kWriteCache != "none";

  bool hmb = false;
  const std::string kHmb = kDevice + "/hmb";
  std::error_code hmb_ec;
  if (std::filesystem::is_regular_file(kHmb, hmb_ec)) {
    const std::string kHmbValue = TrimStr(ReadSysfsLine(kHmb));
    hmb = !kHmbValue.empty() && kHmbValue != "0";
  } else if (std::filesystem::is_directory(kHmb, hmb_ec)) {
    hmb = true;
  }
  info.features = FormatDiskFeatures(kTransport, kTrim, kHasWriteCache, hmb);
  if (!info.rotational) {
    info.nand_type = ReadNandFlashType(disk, info.standard);
  }
  return info;
}

namespace {

std::uint64_t ReadLeBytes(std::string_view log, std::size_t offset,
                          std::size_t count) {
  std::uint64_t value = 0;
  for (std::size_t i = 0; i < count; ++i) {
    value |=
        static_cast<std::uint64_t>(static_cast<unsigned char>(log[offset + i]))
        << (8 * i);
  }
  return value;
}

// nvme0n1 -> nvme0. Whole-disk names only, so the namespace suffix is the
// last 'n' in the name.
std::string NvmeControllerForDisk(const std::string& disk) {
  if (!disk.starts_with("nvme")) {
    return {};
  }
  const std::size_t kPos = disk.rfind('n');
  if (kPos == std::string::npos || kPos <= 3) {
    return {};
  }
  return disk.substr(0, kPos);
}

// ponytail: SMART reads run on the GUI thread each refresh with a 1.5s
// timeout. Move them to a worker if a slow controller or bus ever stalls
// the UI.
std::optional<std::string> ReadNvmeSmartLog(const std::string& disk) {
  const std::string kController = NvmeControllerForDisk(disk);
  if (kController.empty()) {
    return std::nullopt;
  }
  const std::array<std::string, 2> kPaths = {
      "/dev/" + kController,
      "/dev/" + disk,
  };
  for (const std::string& path : kPaths) {
    const int kFd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (kFd < 0) {
      continue;
    }
    std::string log(512, '\0');
    nvme_passthru_cmd cmd{};
    cmd.opcode = 0x02;  // admin get log page
    cmd.nsid = 0xffffffff;
    cmd.addr = reinterpret_cast<__u64>(log.data());
    cmd.data_len = static_cast<__u32>(log.size());
    cmd.cdw10 = (127U << 16U) | 0x02U;  // 512 bytes of SMART/health log
    cmd.timeout_ms = 1000;
    const int kRc = ioctl(kFd, NVME_IOCTL_ADMIN_CMD, &cmd);
    close(kFd);
    if (kRc == 0) {
      return log;
    }
  }
  return std::nullopt;
}

struct SdBusDeleter {
  void operator()(sd_bus* bus) const { sd_bus_flush_close_unref(bus); }
};

struct SdMessageDeleter {
  void operator()(sd_bus_message* message) const {
    sd_bus_message_unref(message);
  }
};

struct SdError {
  sd_bus_error value{};
  SdError() = default;
  SdError(const SdError&) = delete;
  SdError& operator=(const SdError&) = delete;
  ~SdError() { sd_bus_error_free(&value); }
  sd_bus_error* Out() {
    sd_bus_error_free(&value);
    value = {};
    return &value;
  }
};

using SdBusPtr = std::unique_ptr<sd_bus, SdBusDeleter>;
using SdMessagePtr = std::unique_ptr<sd_bus_message, SdMessageDeleter>;

std::optional<std::string> SdBusObjectPathProperty(sd_bus* bus,
                                                   const std::string& path,
                                                   const char* interface,
                                                   const char* name) {
  SdError error;
  sd_bus_message* raw = nullptr;
  if (sd_bus_get_property(bus, "org.freedesktop.UDisks2", path.c_str(),
                          interface, name, error.Out(), &raw, "o") < 0) {
    return std::nullopt;
  }
  SdMessagePtr reply(raw);
  const char* value = nullptr;
  if (sd_bus_message_read(reply.get(), "o", &value) < 0 || value == nullptr) {
    return std::nullopt;
  }
  return std::string(value);
}

template <typename T>
std::optional<T> SdBusTrivialProperty(sd_bus* bus, const std::string& path,
                                      const char* interface, const char* name,
                                      char type) {
  T value{};
  SdError error;
  if (sd_bus_get_property_trivial(bus, "org.freedesktop.UDisks2", path.c_str(),
                                  interface, name, error.Out(), type,
                                  &value) < 0) {
    return std::nullopt;
  }
  return value;
}

std::optional<std::vector<std::string>> SdBusWarningsProperty(
    sd_bus* bus, const std::string& path) {
  SdError error;
  char** raw = nullptr;
  if (sd_bus_get_property_strv(bus, "org.freedesktop.UDisks2", path.c_str(),
                               "org.freedesktop.UDisks2.NVMe.Controller",
                               "SmartCriticalWarning", error.Out(), &raw) < 0) {
    return std::nullopt;
  }
  std::vector<std::string> warnings;
  if (raw != nullptr) {
    for (char** item = raw; *item != nullptr; ++item) {
      warnings.emplace_back(*item);
      free(*item);
    }
    free(static_cast<void*>(raw));
  }
  return warnings;
}

bool ReadUdisksAttribute(sd_bus_message* reply, const char* key,
                         int& available_spare, int& spare_threshold,
                         int& percent_used, std::uint64_t& media_errors,
                         bool& saw_percent_used) {
  char type = 0;
  const char* contents = nullptr;
  if (sd_bus_message_peek_type(reply, &type, &contents) < 0) {
    return false;
  }
  if (std::strcmp(key, "avail_spare") == 0 && type == 'y') {
    std::uint8_t value = 0;
    if (sd_bus_message_read(reply, "y", &value) < 0) {
      return false;
    }
    available_spare = value;
    return true;
  }
  if (std::strcmp(key, "spare_thresh") == 0 && type == 'y') {
    std::uint8_t value = 0;
    if (sd_bus_message_read(reply, "y", &value) < 0) {
      return false;
    }
    spare_threshold = value;
    return true;
  }
  if (std::strcmp(key, "percent_used") == 0 && type == 'y') {
    std::uint8_t value = 0;
    if (sd_bus_message_read(reply, "y", &value) < 0) {
      return false;
    }
    percent_used = value;
    saw_percent_used = true;
    return true;
  }
  if (std::strcmp(key, "media_errors") == 0 && type == 't') {
    std::uint64_t value = 0;
    if (sd_bus_message_read(reply, "t", &value) < 0) {
      return false;
    }
    media_errors = value;
    return true;
  }
  return sd_bus_message_skip(reply, nullptr) >= 0;
}

bool ParseUdisksAttributesMessage(sd_bus_message* reply, int& available_spare,
                                  int& spare_threshold, int& percent_used,
                                  std::uint64_t& media_errors) {
  bool saw_percent_used = false;
  if (sd_bus_message_enter_container(reply, 'a', "{sv}") < 0) {
    return false;
  }
  int rc = 0;
  while ((rc = sd_bus_message_enter_container(reply, 'e', "sv")) > 0) {
    const char* key = nullptr;
    if (sd_bus_message_read(reply, "s", &key) < 0 ||
        sd_bus_message_enter_container(reply, 'v', nullptr) < 0 ||
        !ReadUdisksAttribute(reply, key, available_spare, spare_threshold,
                             percent_used, media_errors, saw_percent_used) ||
        sd_bus_message_exit_container(reply) < 0 ||
        sd_bus_message_exit_container(reply) < 0) {
      return false;
    }
  }
  if (rc < 0 || sd_bus_message_exit_container(reply) < 0) {
    return false;
  }
  return saw_percent_used;
}

std::optional<DiskHealth> ReadUdisksNvmeHealth(sd_bus* bus,
                                               const std::string& drive_path) {
  SdError error;
  sd_bus_message* raw_reply = nullptr;
  if (sd_bus_call_method(bus, "org.freedesktop.UDisks2", drive_path.c_str(),
                         "org.freedesktop.UDisks2.NVMe.Controller",
                         "SmartGetAttributes", error.Out(), &raw_reply, "a{sv}",
                         0) < 0) {
    return std::nullopt;
  }
  SdMessagePtr reply(raw_reply);
  int available_spare = 0;
  int spare_threshold = 0;
  int percent_used = 0;
  std::uint64_t media_errors = 0;
  if (!ParseUdisksAttributesMessage(reply.get(), available_spare,
                                    spare_threshold, percent_used,
                                    media_errors)) {
    return std::nullopt;
  }
  const auto kWarnings = SdBusWarningsProperty(bus, drive_path);
  if (!kWarnings) {
    return std::nullopt;
  }
  const auto kTemperature = SdBusTrivialProperty<std::uint16_t>(
      bus, drive_path, "org.freedesktop.UDisks2.NVMe.Controller",
      "SmartTemperature", 'q');
  const auto kHours = SdBusTrivialProperty<std::uint64_t>(
      bus, drive_path, "org.freedesktop.UDisks2.NVMe.Controller",
      "SmartPowerOnHours", 't');
  return SystemInfo::ParseUdisksSmart(
      *kWarnings, kTemperature.value_or(0), available_spare, spare_threshold,
      percent_used, kHours.value_or(0), media_errors);
}

struct AtaSmartSummary {
  int wear_used = -1;
  std::uint64_t crc_errors = 0;
  bool crc_available = false;
};

AtaSmartSummary ReadUdisksAtaSmartSummary(sd_bus* bus,
                                          const std::string& drive_path) {
  SdError error;
  sd_bus_message* raw_reply = nullptr;
  if (sd_bus_call_method(bus, "org.freedesktop.UDisks2", drive_path.c_str(),
                         "org.freedesktop.UDisks2.Drive.Ata",
                         "SmartGetAttributes", error.Out(), &raw_reply, "a{sv}",
                         0) < 0) {
    return {};
  }
  SdMessagePtr reply(raw_reply);
  if (sd_bus_message_enter_container(reply.get(), 'a', "(ysqiiixia{sv})") < 0) {
    return {};
  }
  AtaSmartSummary summary;
  int rc = 0;
  while ((rc = sd_bus_message_enter_container(reply.get(), 'r',
                                              "ysqiiixia{sv}")) > 0) {
    std::uint8_t id = 0;
    const char* name = nullptr;
    std::uint16_t flags = 0;
    std::int32_t value = -1;
    std::int32_t worst = -1;
    std::int32_t threshold = -1;
    std::int64_t pretty = 0;
    std::int32_t pretty_unit = 0;
    if (sd_bus_message_read(reply.get(), "ysqiiixi", &id, &name, &flags, &value,
                            &worst, &threshold, &pretty, &pretty_unit) < 0 ||
        sd_bus_message_skip(reply.get(), "a{sv}") < 0 ||
        sd_bus_message_exit_container(reply.get()) < 0) {
      return {};
    }
    if (name == nullptr) {
      continue;
    }
    if (summary.wear_used < 0) {
      if (const auto kWear =
              SystemInfo::ParseAtaWearPercentUsed(name, id, value)) {
        summary.wear_used = *kWear;
      }
    }
    if (!summary.crc_available) {
      if (const auto kCrc =
              SystemInfo::ParseAtaCrcErrorCount(name, id, pretty)) {
        summary.crc_available = true;
        summary.crc_errors = *kCrc;
      }
    }
  }
  if (rc < 0 || sd_bus_message_exit_container(reply.get()) < 0) {
    return {};
  }
  return summary;
}

std::optional<DiskHealth> ReadUdisksAtaHealth(sd_bus* bus,
                                              const std::string& drive_path) {
  constexpr const char* kInterface = "org.freedesktop.UDisks2.Drive.Ata";
  const auto kSupported = SdBusTrivialProperty<int>(bus, drive_path, kInterface,
                                                    "SmartSupported", 'b');
  const auto kUpdated = SdBusTrivialProperty<std::uint64_t>(
      bus, drive_path, kInterface, "SmartUpdated", 't');
  if (!kSupported || *kSupported == 0 || !kUpdated || *kUpdated == 0) {
    return std::nullopt;
  }
  const auto kFailing = SdBusTrivialProperty<int>(bus, drive_path, kInterface,
                                                  "SmartFailing", 'b');
  const auto kFailingAttrs = SdBusTrivialProperty<std::int32_t>(
      bus, drive_path, kInterface, "SmartNumAttributesFailing", 'i');
  const auto kBadSectors = SdBusTrivialProperty<std::int64_t>(
      bus, drive_path, kInterface, "SmartNumBadSectors", 'x');
  const auto kTemperature = SdBusTrivialProperty<double>(
      bus, drive_path, kInterface, "SmartTemperature", 'd');
  const auto kSeconds = SdBusTrivialProperty<std::uint64_t>(
      bus, drive_path, kInterface, "SmartPowerOnSeconds", 't');
  const AtaSmartSummary kAttrs = ReadUdisksAtaSmartSummary(bus, drive_path);
  return SystemInfo::ParseUdisksAtaSmart(
      *kSupported != 0, *kUpdated, kFailing.value_or(0) != 0,
      kFailingAttrs.value_or(-1), kBadSectors.value_or(-1),
      kTemperature.value_or(0.0), kSeconds.value_or(0), kAttrs.wear_used,
      kAttrs.crc_errors, kAttrs.crc_available);
}

std::optional<DiskHealth> ReadUdisksHealth(const std::string& disk) {
  sd_bus* raw_bus = nullptr;
  if (sd_bus_open_system(&raw_bus) < 0) {
    return std::nullopt;
  }
  SdBusPtr bus(raw_bus);
  sd_bus_set_method_call_timeout(bus.get(), 1500ULL * 1000ULL);

  const std::string kBlockPath =
      "/org/freedesktop/UDisks2/block_devices/" + disk;
  const auto kDrivePath = SdBusObjectPathProperty(
      bus.get(), kBlockPath, "org.freedesktop.UDisks2.Block", "Drive");
  if (!kDrivePath || kDrivePath->empty()) {
    return std::nullopt;
  }
  if (auto nvme = ReadUdisksNvmeHealth(bus.get(), *kDrivePath)) {
    return nvme;
  }
  return ReadUdisksAtaHealth(bus.get(), *kDrivePath);
}

// UDisks2 Drive.RotationRate is the only portable source for RPM; sysfs
// only says whether the media spins. Returns 0 when the property is
// missing, -1, or UDisks2 is not running.
int ReadUdisksRotationRate(const std::string& disk) {
  sd_bus* raw_bus = nullptr;
  if (sd_bus_open_system(&raw_bus) < 0) {
    return 0;
  }
  SdBusPtr bus(raw_bus);
  sd_bus_set_method_call_timeout(bus.get(), 1500ULL * 1000ULL);

  const std::string kBlockPath =
      "/org/freedesktop/UDisks2/block_devices/" + disk;
  const auto kDrivePath = SdBusObjectPathProperty(
      bus.get(), kBlockPath, "org.freedesktop.UDisks2.Block", "Drive");
  if (!kDrivePath || kDrivePath->empty()) {
    return 0;
  }
  const auto kRate = SdBusTrivialProperty<std::int32_t>(
      bus.get(), *kDrivePath, "org.freedesktop.UDisks2.Drive", "RotationRate",
      'i');
  if (!kRate || *kRate <= 0) {
    return 0;
  }
  return *kRate;
}

std::string FlashIdToolPath() {
  for (const char* path :
       {"/usr/local/bin/ssd-flash-id", "/usr/bin/ssd-flash-id"}) {
    struct stat st{};
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) ||
        access(path, X_OK) != 0) {
      continue;
    }
    if (geteuid() != 0 && (st.st_uid != 0 || (st.st_mode & S_ISUID) == 0)) {
      continue;
    }
    return path;
  }
  return {};
}

std::string QueryNandFlashType(const std::string& disk,
                               std::string_view standard) {
  if (standard != "NVMe" && standard != "ATA") {
    return {};
  }
  const std::string kTool = FlashIdToolPath();
  if (kTool.empty()) {
    return {};
  }
  std::string device = disk;
  if (standard == "NVMe") {
    device = NvmeControllerForDisk(disk);
    if (device.empty()) {
      return {};
    }
  }
  // Fixed tool path and a sysfs-derived disk name; timeout keeps a stuck
  // controller from holding up the first refresh.
  const std::string kCommand =
      "timeout 3 " + kTool + " /dev/" + device + " 2>/dev/null";
  FILE* pipe = popen(  // NOLINT(bugprone-command-processor,cert-env33-c)
      kCommand.c_str(), "r");
  if (pipe == nullptr) {
    return {};
  }
  std::ostringstream buffer;
  std::array<char, 4096> line{};
  while (std::fgets(line.data(), line.size(), pipe) != nullptr) {
    buffer << line.data();
  }
  pclose(pipe);
  return SystemInfo::ParseNandFlashType(buffer.str());
}

std::string ReadNandFlashType(const std::string& disk,
                              std::string_view standard) {
  static std::mutex mutex;
  static std::map<std::string, std::string> cache;
  std::scoped_lock lock(mutex);
  const auto kIt = cache.find(disk);
  if (kIt != cache.end()) {
    return kIt->second;
  }
  std::string type = QueryNandFlashType(disk, standard);
  cache.emplace(disk, type);
  return type;
}

}  // namespace

DiskHealth SystemInfo::ParseNvmeSmartLog(std::string_view log) {
  DiskHealth health;
  if (log.size() < 512) {
    return health;
  }
  const auto kByte = [log](std::size_t offset) {
    return static_cast<unsigned>(static_cast<unsigned char>(log[offset]));
  };
  const unsigned kCritical = kByte(0);
  const int kKelvin = static_cast<int>(ReadLeBytes(log, 1, 2));
  health.temperature_c = kKelvin > 273 ? kKelvin - 273 : 0;
  health.available_spare = static_cast<int>(kByte(3));
  health.spare_threshold = static_cast<int>(kByte(4));
  health.percent_used = std::min(static_cast<int>(kByte(5)), 100);
  health.power_on_hours = ReadLeBytes(log, 128, 8);
  health.media_errors = ReadLeBytes(log, 160, 8);
  health.available = true;
  health.wear_available = true;
  health.kind = "nvme";
  if ((kCritical & 0xFCU) != 0) {
    health.status = "BAD";
  } else if ((kCritical & 0x03U) != 0 || health.percent_used >= 100 ||
             health.media_errors > 0) {
    health.status = "CAUTION";
  } else {
    health.status = "GOOD";
  }
  return health;
}

DiskHealth SystemInfo::ParseUdisksSmart(
    const std::vector<std::string>& warnings, int temperature_kelvin,
    int available_spare, int spare_threshold, int percent_used,
    std::uint64_t power_on_hours, std::uint64_t media_errors) {
  DiskHealth health;
  health.available = true;
  health.kind = "nvme";
  health.wear_available = true;
  health.temperature_c =
      temperature_kelvin > 273 ? temperature_kelvin - 273 : 0;
  health.available_spare = available_spare;
  health.spare_threshold = spare_threshold;
  health.percent_used = std::min(percent_used, 100);
  health.power_on_hours = power_on_hours;
  health.media_errors = media_errors;
  bool bad = false;
  bool caution = false;
  for (const std::string& warning : warnings) {
    if (warning == "degraded" || warning == "readonly" ||
        warning == "volatile_mem" || warning == "pmr_readonly") {
      bad = true;
    } else if (!warning.empty()) {
      caution = true;
    }
  }
  if (bad) {
    health.status = "BAD";
  } else if (caution || health.percent_used >= 100 || health.media_errors > 0 ||
             health.available_spare <= health.spare_threshold) {
    health.status = "CAUTION";
  } else {
    health.status = "GOOD";
  }
  return health;
}

std::optional<int> SystemInfo::ParseAtaWearPercentUsed(std::string_view name,
                                                       int id,
                                                       int normalized_value) {
  // UDisks2 exposes only a handful of well-known attribute names and
  // otherwise returns "attribute-<id>", so match the common wear IDs too.
  const bool kKnownName =
      name == "wear-leveling-count" || name == "media-wearout-indicator" ||
      name == "ssd-life-left" || name == "percent-lifetime-used" ||
      name == "percent-lifetime-remain" || name == "remaining-lifetime-perc";
  const bool kKnownId = id == 173 || id == 177 || id == 202 || id == 230 ||
                        id == 231 || id == 233;
  if ((!kKnownName && !kKnownId) || normalized_value < 0 ||
      normalized_value > 100) {
    return std::nullopt;
  }
  return 100 - normalized_value;
}

std::optional<std::uint64_t> SystemInfo::ParseAtaCrcErrorCount(
    std::string_view name, int id, std::int64_t raw_value) {
  const bool kCrc = name == "udma-crc-error-count" ||
                    name == "crc-error-count" || name == "sata-crc-error" ||
                    id == 199;
  if (!kCrc || raw_value < 0) {
    return std::nullopt;
  }
  return static_cast<std::uint64_t>(raw_value);
}

DiskHealth SystemInfo::ParseUdisksAtaSmart(
    bool smart_supported, std::uint64_t smart_updated, bool smart_failing,
    int attributes_failing, std::int64_t bad_sectors, double temperature_kelvin,
    std::uint64_t power_on_seconds, int wear_used, std::uint64_t crc_errors,
    bool crc_available) {
  DiskHealth health;
  if (!smart_supported || smart_updated == 0) {
    return health;
  }
  health.available = true;
  health.kind = "ata";
  health.temperature_c = static_cast<int>(std::lround(
      temperature_kelvin > 273.15 ? temperature_kelvin - 273.15 : 0.0));
  health.power_on_hours = power_on_seconds / 3600;
  health.media_errors =
      bad_sectors > 0 ? static_cast<std::uint64_t>(bad_sectors) : 0;
  if (crc_available) {
    health.crc_available = true;
    health.crc_errors = crc_errors;
  }
  if (wear_used >= 0) {
    health.wear_available = true;
    health.percent_used = std::min(wear_used, 100);
  }
  if (smart_failing) {
    health.status = "BAD";
  } else if (attributes_failing > 0 || bad_sectors > 0 ||
             (health.wear_available && health.percent_used >= 100)) {
    health.status = "CAUTION";
  } else {
    health.status = "GOOD";
  }
  return health;
}

DiskHealth SystemInfo::GetDiskHealth(const std::string& device) {
  const std::vector<std::string> kDisks = WholeDiskNames();
  std::string disk = TrimStr(device);
  if (disk.empty()) {
    if (kDisks.empty()) {
      return {};
    }
    disk = kDisks.front();
  } else if (std::ranges::find(kDisks, disk) == kDisks.end()) {
    return {};
  }
  const auto kLog = ReadNvmeSmartLog(disk);
  if (kLog) {
    return ParseNvmeSmartLog(*kLog);
  }
  const auto kUdisks = ReadUdisksHealth(disk);
  if (kUdisks) {
    return *kUdisks;
  }
  return {};
}

std::vector<double> SystemInfo::GetPerCoreFrequency() {
  std::vector<double> freqs;
  const std::int64_t kCores = sysconf(_SC_NPROCESSORS_ONLN);
  if (kCores <= 0) {
    return freqs;
  }
  for (std::int64_t core = 0; core < kCores; ++core) {
    std::ifstream in("/sys/devices/system/cpu/cpu" + std::to_string(core) +
                     "/cpufreq/scaling_cur_freq");
    std::int64_t khz = 0;
    if (!(in >> khz) || khz <= 0) {
      // One core without cpufreq means the readout is unsupported: report
      // nothing rather than a partial list or fake zeros.
      freqs.clear();
      return freqs;
    }
    freqs.push_back(static_cast<double>(khz) / 1000.0);
  }
  return freqs;
}

ThrottlingInfo SystemInfo::GetThrottling() {
  ThrottlingInfo info;
  const std::int64_t kCores = sysconf(_SC_NPROCESSORS_ONLN);
  std::uint64_t total = 0;
  bool found = false;
  for (std::int64_t core = 0; core < kCores; ++core) {
    std::ifstream in("/sys/devices/system/cpu/cpu" + std::to_string(core) +
                     "/thermal_throttle/core_throttle_count");
    std::uint64_t count = 0;
    if (in >> count) {
      found = true;
      total += count;
    }
  }
  if (found) {
    info.available = true;
    info.count = total;
  }
  return info;
}

double SystemInfo::ParseGpuNumber(const std::string& content) {
  std::istringstream stream(content);
  double value = 0;
  if (!(stream >> value)) {
    return -1;  // absent or garbage sysfs content = n/a
  }
  return value;
}

double SystemInfo::ParseGpuRatio(const std::string& used,
                                 const std::string& total) {
  const double kUsed = ParseGpuNumber(used);
  const double kTotal = ParseGpuNumber(total);
  if (kUsed < 0 || kTotal <= 0) {
    return -1;
  }
  return std::clamp(100.0 * kUsed / kTotal, 0.0, 100.0);
}

GpuInfo SystemInfo::GetGpuInfo() {
  GpuInfo info;
  const std::string kDevice = FindGpuDevice();
  if (kDevice.empty()) {
    return info;  // e.g. Intel iGPU: available stays false, all n/a
  }

  info.util_percent =
      ParseGpuNumber(ReadSysfsLine(kDevice + "/gpu_busy_percent"));
  if (info.util_percent < 0) {
    return GpuInfo{};  // probe opened but content unreadable: report absent
  }
  info.available = true;
  info.util_percent = std::clamp(info.util_percent, 0.0, 100.0);
  info.vram_percent =
      ParseGpuRatio(ReadSysfsLine(kDevice + "/mem_info_vram_used"),
                    ReadSysfsLine(kDevice + "/mem_info_vram_total"));
  info.gtt_percent =
      ParseGpuRatio(ReadSysfsLine(kDevice + "/mem_info_gtt_used"),
                    ReadSysfsLine(kDevice + "/mem_info_gtt_total"));
  FillHwmonSensors(info, kDevice);
  return info;
}

DistroInfo SystemInfo::ParseOsRelease(const std::string& content) {
  DistroInfo distro;
  std::istringstream stream(content);
  std::string line;
  while (std::getline(stream, line)) {
    const auto kEq = line.find('=');
    if (kEq == std::string::npos) {
      continue;
    }
    const std::string kKey = line.substr(0, kEq);
    std::string value = line.substr(kEq + 1);
    // os-release values are optionally double-quoted.
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
      value = value.substr(1, value.size() - 2);
    }
    if (kKey == "ID") {
      distro.id = value;
    } else if (kKey == "ID_LIKE") {
      distro.id_like = value;
    } else if (kKey == "PRETTY_NAME") {
      distro.pretty_name = value;
    }
  }
  return distro;
}

std::string_view SystemInfo::SelectPackageManager(std::string_view id,
                                                  std::string_view id_like) {
  const std::vector<std::string> kLike = Tokenize(id_like);
  // Order matters: derivatives are matched against ID_LIKE before the next
  // family, so "ubuntu debian" hits dpkg even though it also mentions
  // nothing arch-like.
  if (id == "arch" || id == "endeavouros" || id == "manjaro" || id == "artix" ||
      Contains(kLike, "arch")) {
    return "pacman";
  }
  if (id == "debian" || id == "ubuntu" || id == "linuxmint" || id == "pop" ||
      Contains(kLike, "debian") || Contains(kLike, "ubuntu")) {
    return "dpkg";
  }
  if (id.starts_with("opensuse") || id == "fedora" || id == "rhel" ||
      Contains(kLike, "fedora") || Contains(kLike, "rhel") ||
      Contains(kLike, "suse")) {
    return "rpm";
  }
  return "";
}

// Query command for each tool. Single quotes keep the shell from expanding
// the format strings.
std::string_view PackageQueryCommand(std::string_view tool) {
  if (tool == "pacman") {
    return "pacman -Q";
  }
  if (tool == "dpkg") {
    return "dpkg-query -W -f='${Package}\\t${Version}\\n'";
  }
  if (tool == "rpm") {
    return "rpm -qa --qf '%{NAME}\\t%{VERSION}-%{RELEASE}\\n'";
  }
  return {};
}

std::vector<PackageInfo> QueryInstalledPackages(const std::string& tool) {
  const std::string kCommand{PackageQueryCommand(tool)};
  if (kCommand.empty()) {
    return {};
  }
  // Command is a fixed string from PackageQueryCommand; no input reaches
  // the shell.
  FILE* pipe = popen(  // NOLINT(bugprone-command-processor,cert-env33-c)
      kCommand.c_str(), "r");
  if (pipe == nullptr) {
    return {};
  }
  std::vector<PackageInfo> packages;
  std::array<char, 4096> line{};
  while (std::fgets(line.data(), line.size(), pipe) != nullptr) {
    std::string text(line.data());
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) {
      text.pop_back();
    }
    // pacman separates with a space, dpkg/rpm with a tab.
    const auto kSep = text.find_first_of(" \t");
    if (kSep == std::string::npos || kSep == 0) {
      continue;
    }
    packages.push_back(PackageInfo{
        .name = text.substr(0, kSep),
        .version = text.substr(kSep + 1),
    });
  }
  pclose(pipe);
  return packages;
}

DistroInfo SystemInfo::GetDistro() {
  std::ifstream os_release("/etc/os-release");
  std::ostringstream buffer;
  buffer << os_release.rdbuf();
  DistroInfo distro = ParseOsRelease(buffer.str());
  distro.package_tool = SelectPackageManager(distro.id, distro.id_like);
  return distro;
}

std::string SystemInfo::GetShell() {
  const char* shell = std::getenv("SHELL");
  if (shell == nullptr || shell[0] == '\0') {
    return "n/a";
  }
  // Return basename only: "/usr/bin/bash" -> "bash"
  std::string_view path(shell);
  const auto kSlash = path.find_last_of('/');
  return std::string(kSlash != std::string_view::npos ? path.substr(kSlash + 1)
                                                      : path);
}

namespace {

// Installed-package cache. Invalidated by every executed uninstall attempt
// so the list can never show a package an attempt already removed.
std::vector<PackageInfo> g_installed_packages;
bool g_installed_loaded = false;

// Strict union of the pacman/dpkg/rpm naming rules, first char alnum: this
// is what keeps a package name safe to concatenate into a shell command
// (and blocks a leading dash from becoming an option).
bool ValidPackageName(const std::string& name) {
  if (name.empty() || std::isalnum(static_cast<unsigned char>(name[0])) == 0) {
    return false;
  }
  return std::ranges::all_of(name, [](char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '@' ||
           c == '.' || c == '_' || c == '+' || c == '-';
  });
}

}  // namespace

std::vector<PackageInfo> SystemInfo::GetInstalledPackages() {
  if (!g_installed_loaded) {
    g_installed_packages = QueryInstalledPackages(GetDistro().package_tool);
    g_installed_loaded = true;
  }
  return g_installed_packages;
}

namespace {

// Fixed query command per package manager; no user input reaches the shell.
std::string_view PackageDetailCommand(std::string_view tool) {
  if (tool == "pacman") {
    return "pacman -Qi ";
  }
  if (tool == "dpkg") {
    return "dpkg -s ";
  }
  if (tool == "rpm") {
    return "rpm -qi ";
  }
  return {};
}

// Apply one "Key: Value" line to detail.
void ApplyPackageLine(const std::string& key, const std::string& value,
                      PackageDetail& detail) {
  // Simple 1:1 field mappings.
  if (key == "architecture") {
    detail.architecture = value;
    return;
  }
  if (key == "installed size" || key == "installed-size" || key == "size") {
    detail.installed_size = value;
    return;
  }
  if (key == "install date") {
    detail.install_date = value;
    return;
  }
  if (key == "licenses" || key == "license") {
    detail.license = value;
    return;
  }

  // Name: pacman=Name, dpkg=Package, rpm=Name (first wins).
  if (key == "name" || key == "package") {
    if (detail.name.empty()) {
      detail.name = value;
    }
    return;
  }
  // Version: first wins; rpm appends Release.
  if (key == "version") {
    if (detail.version.empty()) {
      detail.version = value;
    }
    return;
  }
  if (key == "release" && !detail.version.empty() &&
      detail.version.find(value) == std::string::npos) {
    detail.version += "-" + value;  // rpm: Version-Release
    return;
  }
  // Description: pacman=Description, dpkg=Description, rpm=Summary.
  if (key == "description" ||
      (key == "summary" && detail.description.empty())) {
    detail.description = value;
  }
}

// Parse "Key: Value" output into PackageDetail, mapping known keys.
PackageDetail ParsePackageDetail(const std::string& output) {
  PackageDetail detail;
  std::istringstream ss(output);
  std::string line;
  while (std::getline(ss, line)) {
    const auto kColon = line.find(':');
    if (kColon == std::string::npos || kColon == 0) {
      continue;
    }
    ApplyPackageLine(LowerStr(TrimStr(line.substr(0, kColon))),
                     TrimStr(line.substr(kColon + 1)), detail);
  }
  return detail;
}

}  // namespace

PackageDetail SystemInfo::GetPackageDetail(const std::string& name) {
  if (!ValidPackageName(name)) {
    return {};
  }
  const tauriel::DistroInfo kDistro = GetDistro();
  const std::string kCommand =
      std::string(PackageDetailCommand(kDistro.package_tool)) + name;
  if (kCommand.empty()) {
    return {};
  }
  FILE* pipe = popen(  // NOLINT(bugprone-command-processor,cert-env33-c)
      kCommand.c_str(), "r");
  if (pipe == nullptr) {
    return {};
  }
  std::ostringstream buffer;
  std::array<char, 4096> line{};
  while (std::fgets(line.data(), line.size(), pipe) != nullptr) {
    buffer << line.data();
  }
  pclose(pipe);
  return ParsePackageDetail(buffer.str());
}

std::string_view SystemInfo::UninstallCommandPrefix(std::string_view tool) {
  if (tool == "pacman") {
    return "pacman -Rns --noconfirm";
  }
  if (tool == "dpkg") {
    return "apt-get remove -y";
  }
  if (tool == "rpm") {
    return "rpm -e";
  }
  return {};
}

namespace {

// The line the shell gets, pkexec in front when we are not root so a
// normal user gets the polkit password prompt instead of EPERM.
std::string BuildUninstallCommand(std::string_view prefix,
                                  const std::string& name) {
  return (geteuid() == 0 ? std::string{} : std::string{"pkexec "}) +
         std::string{prefix} + " " + name;
}

}  // namespace

std::string SystemInfo::UninstallCommandLine(const std::string& name) {
  if (!ValidPackageName(name)) {
    return {};
  }
  const std::string_view kPrefix =
      UninstallCommandPrefix(GetDistro().package_tool);
  if (kPrefix.empty()) {
    return {};
  }
  return BuildUninstallCommand(kPrefix, name);
}

std::string SystemInfo::UninstallPackage(const std::string& name) {
  // popen blocks the event loop while polkit prompts; async QProcess
  // is the upgrade path if users notice.
  if (!ValidPackageName(name)) {
    return "invalid package name";
  }
  const std::string_view kPrefix =
      UninstallCommandPrefix(GetDistro().package_tool);
  if (kPrefix.empty()) {
    return "unsupported package manager";
  }
  const std::string kCommand = BuildUninstallCommand(kPrefix, name) + " 2>&1";
  FILE* pipe = popen(  // NOLINT(bugprone-command-processor,cert-env33-c)
      kCommand.c_str(), "r");
  if (pipe == nullptr) {
    return "cannot run command";
  }
  std::ostringstream buffer;
  std::array<char, 4096> line{};
  while (std::fgets(line.data(), line.size(), pipe) != nullptr) {
    buffer << line.data();
  }
  const int kStatus = pclose(pipe);
  // Any attempt may have changed disk (pacman can exit non-zero after
  // removing), so the cache is stale either way; the next read re-queries.
  g_installed_loaded = false;
  std::string output = TrimStr(buffer.str());
  if (kStatus >= 0 && WIFEXITED(kStatus) && WEXITSTATUS(kStatus) == 0) {
    return "";
  }
  if (!output.empty()) {
    return output;
  }
  if (kStatus >= 0 && WIFEXITED(kStatus)) {
    return "uninstall failed (exit " + std::to_string(WEXITSTATUS(kStatus)) +
           ")";
  }
  return "uninstall failed";
}

bool SystemInfo::ParseProcStat(const std::string& line, ProcStat& out) {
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
  return SystemInfo::ParseProcStat(line, out);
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

std::vector<ProcessInfo> SystemInfo::GetProcesses(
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

bool SystemInfo::IsResourceHeavy(const ProcessInfo& process) {
  return process.cpu_percent >= kHeavyProcessCpuPercent ||
         process.mem_percent >= kHeavyProcessMemPercent;
}

ProcessDetail SystemInfo::GetProcessDetail(int pid,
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

std::vector<ProcessChild> SystemInfo::GetChildren(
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

std::string_view SystemInfo::KillProcess(int pid, int sig,
                                         std::uint64_t expected_start_time) {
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

namespace {

// getenv that treats "set but empty" as unset: XDG counts both as unset.
std::string EnvOr(const char* name) {
  const char* value = std::getenv(name);
  return value == nullptr ? std::string{} : std::string{value};
}

// User autostart dir per the XDG spec. "" only when neither
// XDG_CONFIG_HOME nor HOME exists, so nothing ever falls back to a
// root-level "/autostart".
std::string AutostartUserDir() {
  std::string base = EnvOr("XDG_CONFIG_HOME");
  if (base.empty()) {
    base = EnvOr("HOME");
  }
  if (base.empty()) {
    return {};
  }
  return base + "/autostart";
}

// System autostart dirs in XDG_CONFIG_DIRS order; the first entry that
// holds a filename wins when two of them share it.
std::vector<std::string> AutostartSystemDirs() {
  std::string dirs = EnvOr("XDG_CONFIG_DIRS");
  if (dirs.empty()) {
    dirs = "/etc/xdg";
  }
  std::vector<std::string> out;
  std::istringstream stream(dirs);
  std::string entry;
  while (std::getline(stream, entry, ':')) {
    if (!entry.empty()) {
      out.push_back(entry + "/autostart");
    }
  }
  return out;
}

std::string UserAutostartPath(const std::string& filename) {
  const std::string kDir = AutostartUserDir();
  if (kDir.empty()) {
    return {};
  }
  return kDir + "/" + filename;
}

// Where the system keeps this file, "" when it has none.
std::string FindSystemAutostartFile(const std::string& filename) {
  for (const std::string& dir : AutostartSystemDirs()) {
    std::string path = dir;
    path.append("/").append(filename);
    std::error_code ec;
    if (std::filesystem::is_regular_file(path, ec)) {
      return path;
    }
  }
  return {};
}

// "*.desktop" files in one dir; a missing or unreadable dir just
// contributes nothing, there is nothing for the caller to act on.
std::vector<std::string> ListDesktopFiles(const std::string& dir) {
  std::vector<std::string> names;
  std::error_code ec;
  std::filesystem::directory_iterator it(dir, ec);
  const std::filesystem::directory_iterator kEnd;
  while (!ec && it != kEnd) {
    const std::filesystem::directory_entry& entry = *it;
    std::error_code entry_ec;
    if (entry.is_regular_file(entry_ec)) {
      const std::string kName = entry.path().filename().string();
      if (kName.ends_with(".desktop")) {
        names.push_back(kName);
      }
    }
    it.increment(ec);
  }
  return names;
}

bool ReadWholeFile(const std::string& path, std::string* out) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return false;
  }
  std::ostringstream buf;
  buf << in.rdbuf();
  *out = buf.str();
  return true;
}

// Every failure names the path, the UI shows these strings verbatim.
std::string WriteWholeFile(const std::string& path,
                           const std::string& content) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) {
    return "cannot write " + path;
  }
  out.write(content.data(), static_cast<std::streamsize>(content.size()));
  out.close();
  return out ? "" : "cannot write " + path;
}

std::string EnsureDir(const std::string& path) {
  std::error_code ec;
  std::filesystem::create_directories(path, ec);
  if (ec) {
    return "cannot create directory " + path + ": " + ec.message();
  }
  return "";
}

// Makes target a user-owned copy of sys_path when it is not there yet,
// so the row keeps its Name/Exec the moment the user file governs.
std::string CopySystemFileToUser(const std::string& sys_path,
                                 const std::string& target) {
  std::string err = EnsureDir(AutostartUserDir());
  if (!err.empty()) {
    return err;
  }
  std::error_code ec;
  if (std::filesystem::is_regular_file(target, ec)) {
    return "";  // an override already exists, never clobber it
  }
  std::string content;
  if (!ReadWholeFile(sys_path, &content)) {
    return "cannot read " + sys_path;
  }
  return WriteWholeFile(target, content);
}

// One .desktop file's [Desktop Entry] values. An unreadable file or an
// absent key yields the empty/false value, never a guess.
struct ParsedDesktop {
  std::string name;
  std::string generic_name;
  std::string comment;
  std::string icon;
  std::string exec;
  bool hidden = false;
};

ParsedDesktop ParseDesktopContent(const std::string& path) {
  ParsedDesktop entry;
  std::string content;
  if (!ReadWholeFile(path, &content)) {
    return entry;
  }
  bool in_desktop = false;
  std::istringstream stream(content);
  std::string line;
  while (std::getline(stream, line)) {
    const std::string kTrimmed = TrimStr(line);
    if (kTrimmed.empty() || kTrimmed.front() == '#' ||
        kTrimmed.front() == ';') {
      continue;  // blank or comment line
    }
    if (kTrimmed.front() == '[') {
      in_desktop = kTrimmed == "[Desktop Entry]";
      continue;  // other groups (Desktop Action and friends) never count
    }
    if (!in_desktop) {
      continue;
    }
    const std::size_t kEq = line.find('=');
    if (kEq == std::string::npos) {
      continue;
    }
    const std::string kKey = line.substr(0, kEq);
    const std::string kValue = TrimStr(line.substr(kEq + 1));
    if (kKey == "Name") {
      entry.name = kValue;
    } else if (kKey == "GenericName") {
      entry.generic_name = kValue;
    } else if (kKey == "Comment") {
      entry.comment = kValue;
    } else if (kKey == "Icon") {
      entry.icon = kValue;
    } else if (kKey == "Exec") {
      entry.exec = kValue;
    } else if (kKey == "Hidden") {
      entry.hidden = LowerStr(kValue) == "true";
    }
  }
  return entry;
}

// Splits keeping the trailing newline visible: rejoining always
// reproduces the input byte for byte.
std::vector<std::string> SplitLines(const std::string& content) {
  std::vector<std::string> lines;
  std::string current;
  for (char c : content) {
    if (c == '\n') {
      lines.push_back(current);
      current.clear();
    } else {
      current.push_back(c);
    }
  }
  lines.push_back(current);
  return lines;
}

std::string JoinLines(const std::vector<std::string>& lines) {
  std::string out;
  for (std::size_t i = 0; i < lines.size(); ++i) {
    if (i != 0) {
      out.push_back('\n');
    }
    out += lines[i];
  }
  return out;
}

// Where the [Desktop Entry] body sits inside a split desktop file.
struct DesktopGroup {
  std::size_t start = 0;  // first body line, right after the header
  std::size_t end = 0;    // one past the last body line
  bool found = false;
};

// Finds [Desktop Entry] and ignores every other group. The trailing
// empty split line stands for the file's last newline, so insertions
// belong before it.
DesktopGroup FindDesktopGroup(const std::vector<std::string>& lines) {
  DesktopGroup group;
  for (std::size_t i = 0; i < lines.size(); ++i) {
    if (TrimStr(lines[i]) != "[Desktop Entry]") {
      continue;
    }
    group.found = true;
    group.start = i + 1;
    group.end = lines.size();
    for (std::size_t j = i + 1; j < lines.size(); ++j) {
      const std::string kTrimmed = TrimStr(lines[j]);
      if (!kTrimmed.empty() && kTrimmed.front() == '[') {
        group.end = j;
        break;
      }
    }
    if (group.end == lines.size() && lines.back().empty()) {
      --group.end;
    }
    break;
  }
  return group;
}

// Rewrites the given keys inside [Desktop Entry] and leaves every other
// line byte-identical. A key the group does not have yet is appended at
// its end, unless its value is empty (no point inventing blank keys).
std::string WriteDesktopKeys(
    const std::string& path,
    const std::vector<std::pair<std::string, std::string>>& keys) {
  std::string content;
  if (!ReadWholeFile(path, &content)) {
    return "cannot read " + path;
  }
  std::vector<std::string> lines = SplitLines(content);

  DesktopGroup group = FindDesktopGroup(lines);
  if (!group.found) {
    // No [Desktop Entry] anywhere: give the keys a home of their own.
    if (lines.size() == 1 && lines[0].empty()) {
      lines.clear();
    }
    lines.emplace_back("[Desktop Entry]");
    group.start = lines.size();
    group.end = lines.size();
  }

  std::vector<bool> seen(keys.size(), false);
  for (std::size_t i = group.start; i < group.end; ++i) {
    const std::size_t kEq = lines[i].find('=');
    if (kEq == std::string::npos) {
      continue;
    }
    const std::string kKey = lines[i].substr(0, kEq);
    for (std::size_t k = 0; k < keys.size(); ++k) {
      if (kKey == keys[k].first) {
        lines[i] = keys[k].first + "=" + keys[k].second;
        seen[k] = true;
      }
    }
  }

  std::size_t inserted = 0;
  for (std::size_t k = 0; k < keys.size(); ++k) {
    if (seen[k] || keys[k].second.empty()) {
      continue;
    }
    lines.insert(
        lines.begin() + static_cast<std::ptrdiff_t>(group.end + inserted),
        keys[k].first + "=" + keys[k].second);
    ++inserted;
  }

  return WriteWholeFile(path, JoinLines(lines));
}

void ApplyDesktopFields(StartupApp* app, const ParsedDesktop& entry) {
  app->name = entry.name;
  app->generic_name = entry.generic_name;
  app->comment = entry.comment;
  app->icon = entry.icon;
  app->exec = entry.exec;
  app->hidden = entry.hidden;
}

}  // namespace

std::vector<StartupApp> SystemInfo::GetStartupApps() {
  // System copies first, in XDG_CONFIG_DIRS order: the first dir that
  // holds a filename wins.
  std::map<std::string, std::string> system_files;
  for (const std::string& dir : AutostartSystemDirs()) {
    for (const std::string& name : ListDesktopFiles(dir)) {
      std::string path = dir;
      path.append("/").append(name);
      system_files.emplace(name, std::move(path));
    }
  }
  std::map<std::string, std::string> user_files;
  const std::string kUserDir = AutostartUserDir();
  if (!kUserDir.empty()) {
    for (const std::string& name : ListDesktopFiles(kUserDir)) {
      std::string path = kUserDir;
      path.append("/").append(name);
      user_files.emplace(name, std::move(path));
    }
  }

  std::vector<StartupApp> apps;
  for (const auto& [kName, kSysPath] : system_files) {
    StartupApp app;
    app.filename = kName;
    const ParsedDesktop kSysEntry = ParseDesktopContent(kSysPath);
    app.system_default_hidden = kSysEntry.hidden;
    const auto kUser = user_files.find(kName);
    if (kUser != user_files.end()) {
      // The user copy governs every field the moment it exists.
      ApplyDesktopFields(&app, ParseDesktopContent(kUser->second));
      app.path = kUser->second;
    } else {
      ApplyDesktopFields(&app, kSysEntry);
      app.path = kSysPath;
      app.from_system = true;
    }
    apps.push_back(app);
  }
  for (const auto& [kName, kUserPath] : user_files) {
    if (system_files.contains(kName)) {
      continue;  // already merged into the row above
    }
    StartupApp app;
    app.filename = kName;
    ApplyDesktopFields(&app, ParseDesktopContent(kUserPath));
    app.path = kUserPath;
    apps.push_back(app);
  }
  // The UI and the probe lean on a stable order: filename ascending.
  std::ranges::sort(apps, {}, &StartupApp::filename);
  return apps;
}

std::string SystemInfo::SetStartupEnabled(const StartupApp& app, bool enabled) {
  const bool kNewHidden = !enabled;
  const std::string kTarget = UserAutostartPath(app.filename);
  if (kTarget.empty()) {
    return "cannot resolve user autostart directory";
  }
  const std::string kSysPath = FindSystemAutostartFile(app.filename);

  if (kSysPath.empty()) {
    // The user's own entry: no system default to compare against, so
    // just flip Hidden in place.
    return WriteDesktopKeys(kTarget,
                            {{"Hidden", kNewHidden ? "true" : "false"}});
  }

  if (kNewHidden == app.system_default_hidden) {
    // Same state as the system file, an override would say nothing new:
    // drop it.
    std::error_code ec;
    if (std::filesystem::exists(kTarget, ec)) {
      std::filesystem::remove(kTarget, ec);
      if (ec) {
        return "cannot remove " + kTarget + ": " + ec.message();
      }
    }
    return "";
  }

  std::string err = CopySystemFileToUser(kSysPath, kTarget);
  if (!err.empty()) {
    return err;
  }
  return WriteDesktopKeys(kTarget, {{"Hidden", kNewHidden ? "true" : "false"}});
}

std::string SystemInfo::SaveStartupApp(const StartupApp& app,
                                       const std::string& name,
                                       const std::string& generic_name,
                                       const std::string& comment,
                                       const std::string& icon,
                                       const std::string& exec) {
  const std::string kTarget = UserAutostartPath(app.filename);
  if (kTarget.empty()) {
    return "cannot resolve user autostart directory";
  }
  if (app.from_system) {
    // System files are read-only for us, so the user gets a full copy
    // first and edits that from now on.
    std::string err = CopySystemFileToUser(app.path, kTarget);
    if (!err.empty()) {
      return err;
    }
  }
  const std::vector<std::pair<std::string, std::string>> kKeys = {
      {"Name", name},       {"GenericName", generic_name},
      {"Comment", comment}, {"Icon", icon},
      {"Exec", exec},
  };
  return WriteDesktopKeys(kTarget, kKeys);
}

std::string SystemInfo::DeleteStartupApp(const StartupApp& app) {
  if (app.from_system) {
    // The system file belongs to the distro, deleting it is not ours
    // to do.
    return "cannot delete system entry " + app.path;
  }
  const std::string kTarget = UserAutostartPath(app.filename);
  if (kTarget.empty()) {
    return "cannot resolve user autostart directory";
  }
  std::error_code ec;
  const bool kRemoved = std::filesystem::remove(kTarget, ec);
  if (ec) {
    return "cannot remove " + kTarget + ": " + ec.message();
  }
  if (!kRemoved) {
    return "cannot remove " + kTarget + ": file not found";
  }
  return "";
}

}  // namespace tauriel