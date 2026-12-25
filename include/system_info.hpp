#ifndef TAURIEL_SYSTEM_INFO_HPP
#define TAURIEL_SYSTEM_INFO_HPP

#include <atomic>
#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace tauriel {

struct MemoryUsage {
  double used_percent = 0;
  double cached_percent = 0;
  double free_percent = 0;
  double buffers_percent = 0;
  double swap_percent = 0;
  double total_gb = 0;
};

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

// One disk hwmon temperature sensor. Only real disk chips (nvme,
// drivetemp) are reported; absent hardware yields an empty vector.
struct DiskTemperature {
  std::string device;
  std::string label;
  double celsius = 0;
};

// Static drive metadata from /sys/block/<disk>/device. Empty fields mean
// the kernel exposes no value; the UI renders them as n/a.
struct DiskInfo {
  std::string device;
  std::string driver;
  std::string serial;
  std::string firmware;
  std::string standard;
  std::string features;
  bool rotational = false;  // queue/rotational says the media spins
  int rotation_rate = 0;    // RPM from UDisks2, 0 when unknown
  std::string nand_type;    // SLC/MLC/TLC/QLC/PLC from optional ssd-flash-id
};

// SMART/health summary for NVMe or ATA drives. kind is "nvme" or "ata"
// when available; available is false when SMART cannot be read (missing
// support, permission, or non-SMART disk) and the UI then shows n/a.
struct DiskHealth {
  bool available = false;
  std::string kind;  // "nvme" | "ata"
  std::string status = "n/a";
  int temperature_c = 0;
  int available_spare = 0;
  int spare_threshold = 0;
  int percent_used = 0;  // NVMe Percentage Used or ATA wear indicator
  bool wear_available = false;
  std::uint64_t power_on_hours = 0;
  std::uint64_t media_errors = 0;  // NVMe media errors or ATA bad sectors
  std::uint64_t crc_errors = 0;
  bool crc_available = false;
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

struct NetRate {
  double rx_mb_s = 0;
  double tx_mb_s = 0;
  std::string interface;
};

// Raw /proc/net/dev counters for one interface. rx/tx bytes are totals since
// boot; the parser drops lines that do not carry all 16 numeric counters.
struct NetCounters {
  std::string interface;
  std::uint64_t rx_bytes = 0;
  std::uint64_t tx_bytes = 0;
};

// One interface snapshot: counters, delta rates, and static sysfs/address
// facts. Empty strings/addresses mean absent data, never a fabricated value.
struct NetInterfaceInfo {
  std::string interface;
  std::string type;
  std::string operstate;
  std::vector<std::string> addresses;  // IPv4 then IPv6, empty when absent
  std::string speed;
  std::uint64_t rx_bytes = 0;
  std::uint64_t tx_bytes = 0;
  double rx_mb_s = 0;
  double tx_mb_s = 0;
};

// Connection status from /proc/net/route: an active default route means
// connected; available=false means the file was absent/unparseable.
struct NetConnectionStatus {
  bool available = false;
  bool connected = false;
  std::string interface;
  std::string gateway;
};

// Static sysfs info of one interface for the detail dialog. Empty fields
// mean the file or symlink is absent; the UI renders them as
// (not available), never faked.
struct NetStaticInfo {
  std::string interface;
  std::string driver;  // basename of device/driver symlink, "" when absent
  std::string type;    // "Wi-Fi" | "Ethernet" | "Loopback" | raw ARPHRD code
  std::string bus;     // basename of device symlink, "" when absent
  std::string vendor_id;
  std::string device_id;
  std::string mac;
  std::string mtu;
  std::string operstate;
  std::string speed;
  std::string duplex;
};

struct LoadAverage {
  double m1 = 0;
  double m5 = 0;
  double m15 = 0;
};

struct CpuStaticInfo {
  std::string model;
  std::string vendor;
  std::string architecture;
  std::int64_t max_freq_mhz = 0;  // 0 when cpufreq is unavailable
  std::int64_t core_count = 0;    // 0 when /proc/cpuinfo is unreadable
};

struct CpuTemperature {
  std::string label;
  double celsius = 0;
};

// GPU sysfs snapshot (amdgpu). available = gpu_busy_percent exists;
// -1 means the sensor file is absent (display "n/a", never fake).
struct GpuInfo {
  bool available = false;
  double util_percent = -1;
  double vram_percent = -1;
  double gtt_percent = -1;
  double temp_c = -1;
  double clock_mhz = -1;
  std::string driver;  // hwmon chip name, "" when unknown
};

struct ThrottlingInfo {
  bool available = false;
  std::uint64_t count = 0;
};

struct DistroInfo {
  std::string id;
  std::string id_like;
  std::string pretty_name;
  std::string package_tool;  // "pacman" | "dpkg" | "rpm" | ""
};

struct PackageInfo {
  std::string name;
  std::string version;
};

struct PackageDetail {
  std::string name;
  std::string version;
  std::string description;
  std::string architecture;
  std::string installed_size;
  std::string install_date;
  std::string license;
};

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

// One row of the Startup Apps list, merged from the XDG autostart
// files. The UI only ever sees these rows and the four SystemInfo
// statics below, it never opens a .desktop file itself.
struct StartupApp {
  std::string filename;  // "foo.desktop"
  std::string path;  // governing file: user copy if present, else system file
  std::string name;
  std::string generic_name;
  std::string comment;
  std::string icon;
  std::string exec;
  // effective state (user override wins, else system default)
  bool hidden = false;
  // true when no user copy exists
  bool from_system = false;
  // Hidden in the system file, false when no system file
  bool system_default_hidden = false;
};

class SystemInfo {
 public:
  SystemInfo() = default;
  ~SystemInfo() = default;
  SystemInfo(const SystemInfo&) = delete;
  SystemInfo& operator=(const SystemInfo&) = delete;
  SystemInfo(SystemInfo&&) = delete;
  SystemInfo& operator=(SystemInfo&&) = delete;

  double GetCpuUsage();
  std::vector<double> GetPerCoreUsage();
  IoRate GetDiskIo();
  NetRate GetNetworkIo();
  // Samples every interface from /proc/net/dev with a per-interface delta
  // baseline; proc_net_dev exists for fixture tests.
  std::vector<NetInterfaceInfo> GetNetworkInterfaces(
      const std::string& proc_net_dev = "/proc/net/dev");
  void SetNetworkInterface(const std::string& name);
  [[nodiscard]] std::string SelectedNetworkInterface() const;
  // Pure /proc/net/dev and /proc/net/route parsers; no I/O.
  static std::vector<NetCounters> ParseProcNetDev(const std::string& content);
  static NetConnectionStatus ParseProcNetRoute(const std::string& content);
  static NetConnectionStatus GetNetworkRoute();

  // Whole disks in /proc/diskstats order (partitions and pseudo devices
  // rejected). SetDiskDevice("") means auto-pick the first whole disk; a
  // name absent from this list falls back to that auto pick. Every call
  // re-primes the delta baseline, so the next GetDiskIo reports 0.
  static std::vector<std::string> ListWholeDisks();
  void SetDiskDevice(const std::string& name);
  // All block devices in /proc/diskstats, keyed by kernel name (sda,
  // nvme0n1p6, dm-0, ...). Empty when the file is unreadable.
  static std::map<std::string, DiskCounters> ListDiskCounters();
  // Pure diskstats parser for one line; nullopt when the device does not
  // match or the line is short.
  static std::optional<DiskCounters> ParseDiskstatsLine(
      const std::string& line, const std::string& device);

  // Stateless readers: no sampling baseline, so they hold no instance state.
  static MemoryUsage GetMemoryUsage();
  static DiskUsage GetDiskUsage(const std::string& path = "/");
  static std::vector<MountedFilesystem> ListMountedFilesystems();
  // Immediate subdirectories of root sorted by recursive byte usage.
  // Symlinks and other filesystems are skipped; unreadable subdirectories
  // are counted in skipped and do not abort the walk. cancel may be null.
  static DirectoryScanResult ScanLargestDirectories(
      const std::string& root, std::size_t limit = 10,
      const std::atomic_bool* cancel = nullptr);
  static LoadAverage GetLoad();
  static std::string GetUptime();
  static std::string GetKernel();

  // CPU sensor/info readers. Static info caches after the first parse;
  // sensors return empty/unavailable (never fake numbers) when the
  // hardware exposes no hwmon/cpufreq/thermal_throttle.
  static CpuStaticInfo GetCpuStaticInfo();

  // One interface's static sysfs facts for the detail dialog. Pure reads of
  // /sys/class/net/<iface>/, on demand only, absent values stay "".
  static NetStaticInfo GetNetStaticInfo(const std::string& iface);
  // ARPHRD type code + wireless-dir flag to a display label. Pure, no I/O.
  static std::string ParseNetTypeLabel(const std::string& arphrd_code,
                                       bool has_wireless);
  // Substring after the last '/', whole input when it has none, "" for
  // "" or "/". Pure, no I/O.
  static std::string PathBase(const std::string& path);
  // Pure cpuinfo text parser: model/vendor only, skips lines whose colon
  // ends the line (no value), vendor falls back to "unknown".
  static CpuStaticInfo ParseCpuInfo(const std::string& content);
  static std::vector<CpuTemperature> GetCpuTemperature(
      const std::string& hwmon_root = "/sys/class/hwmon");
  // Disk temperature sensors from /sys/class/hwmon (nvme/drivetemp chips),
  // sorted by device then label. Pure helpers parse chip names and
  // millidegree sysfs readings. hwmon_root exists for fixture tests.
  static bool IsDiskTemperatureChip(std::string_view name);
  static std::optional<double> ParseMillidegreesCelsius(
      const std::string& content);
  static std::vector<DiskTemperature> GetDiskTemperatures(
      const std::string& hwmon_root = "/sys/class/hwmon");
  // Static drive metadata for a whole disk (first whole disk by default).
  // Pure helpers classify the interface standard and format capabilities.
  static std::string_view DiskStandard(std::string_view driver,
                                       std::string_view device_path);
  static std::string FormatDiskFeatures(std::string_view transport, bool trim,
                                        bool write_cache, bool hmb);
  static std::string FormatRotationRate(int rpm);
  static std::string ParseNandFlashType(std::string_view flash_id_output);
  static DiskInfo GetDiskInfo(const std::string& device = "");
  // NVMe SMART/health log via the kernel admin passthrough ioctl. Pure
  // parser for a 512-byte log page; reader picks the whole disk by default.
  static DiskHealth ParseNvmeSmartLog(std::string_view log);
  // Pure mapping from UDisks2 NVMe.Controller properties. Warnings are the
  // SmartCriticalWarning strings ("spare", "degraded", ...).
  static DiskHealth ParseUdisksSmart(const std::vector<std::string>& warnings,
                                     int temperature_kelvin,
                                     int available_spare, int spare_threshold,
                                     int percent_used,
                                     std::uint64_t power_on_hours,
                                     std::uint64_t media_errors);
  // Pure mapping from UDisks2 Drive.Ata SMART properties. Unsupported
  // drives or a zero SmartUpdated timestamp stay unavailable. wear_used is
  // the percentage consumed derived from a SMART wear attribute, or -1
  // when the drive does not report one; crc_errors is the raw UDMA CRC
  // error count when crc_available is set.
  static DiskHealth ParseUdisksAtaSmart(
      bool smart_supported, std::uint64_t smart_updated, bool smart_failing,
      int attributes_failing, std::int64_t bad_sectors,
      double temperature_kelvin, std::uint64_t power_on_seconds,
      int wear_used = -1, std::uint64_t crc_errors = 0,
      bool crc_available = false);
  // Maps an ATA SMART attribute normalized value (100 = new) to percent
  // used, or nullopt for attributes that are not wear indicators or have
  // an out-of-range value.
  static std::optional<int> ParseAtaWearPercentUsed(std::string_view name,
                                                    int id,
                                                    int normalized_value);
  // Maps UDMA CRC error count (attribute 199) raw value, or nullopt when
  // the attribute is not a CRC counter or the raw value is invalid.
  static std::optional<std::uint64_t> ParseAtaCrcErrorCount(
      std::string_view name, int id, std::int64_t raw_value);
  static DiskHealth GetDiskHealth(const std::string& device = "");
  static std::vector<double> GetPerCoreFrequency();
  static ThrottlingInfo GetThrottling();

  // GPU readers. GetGpuInfo scans /sys/class/drm/card*/device for
  // gpu_busy_percent (amdgpu); ParseGpuNumber/ParseGpuRatio are pure
  // sysfs-content parsers returning -1 for absent/garbage input.
  static GpuInfo GetGpuInfo();
  static double ParseGpuNumber(const std::string& content);
  static double ParseGpuRatio(const std::string& used,
                              const std::string& total);

  // Distro/package-manager detection: pure, no I/O.
  static DistroInfo ParseOsRelease(const std::string& content);
  static std::string_view SelectPackageManager(std::string_view id,
                                               std::string_view id_like);

  // Distro info from /etc/os-release with package_tool filled in.
  static DistroInfo GetDistro();
  // User's shell from $SHELL env var, basename only (e.g. "bash", "zsh").
  // Returns "n/a" when unset or unreadable.
  static std::string GetShell();
  // All installed packages via the distro's package tool; cached until an
  // uninstall invalidates it, empty when the tool is unknown or the query
  // fails.
  static std::vector<PackageInfo> GetInstalledPackages();
  // Detail for a single installed package: description, size, date, etc.
  // Returns all-empty fields when the tool is unknown or the package is not
  // found; never fabricates values.
  static PackageDetail GetPackageDetail(const std::string& name);
  // Pure tool -> command mapping ("pacman -Rns --noconfirm", ...), "" for
  // an unknown tool.
  static std::string_view UninstallCommandPrefix(std::string_view tool);
  // The exact line UninstallPackage would run, pkexec included when not
  // root; "" when the name is invalid or the tool unknown. The confirm box
  // shows this so display and execution cannot drift apart.
  static std::string UninstallCommandLine(const std::string& name);
  // Uninstall via the distro's native CLI. "" = success, otherwise the
  // command's output; the package cache is invalidated after any executed
  // attempt since even a failed one may have changed disk. Never runs an
  // unvalidated name through the shell.
  static std::string UninstallPackage(const std::string& name);

  // /proc readers. proc_root exists so fixture tests can point at a
  // temporary proc tree; production callers use the default /proc.
  // GetProcesses sorts by CPU% desc, caps at 200 rows, and returns
  // all-zero cpu_percent on the first call (delta baseline primed).
  static bool ParseProcStat(const std::string& line, ProcStat& out);
  static std::vector<ProcessInfo> GetProcesses(
      const std::string& proc_root = "/proc");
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

  // Startup apps (XDG autostart). The only place .desktop files get
  // read or written: system files stay read-only, string results are
  // "" on success or a message naming the path that failed.
  static std::vector<StartupApp> GetStartupApps();
  static std::string SetStartupEnabled(const StartupApp& app, bool enabled);
  static std::string SaveStartupApp(const StartupApp& app,
                                    const std::string& name,
                                    const std::string& generic_name,
                                    const std::string& comment,
                                    const std::string& icon,
                                    const std::string& exec);
  static std::string DeleteStartupApp(const StartupApp& app);

 private:
  struct CpuJiffies {
    std::uint64_t total = 0;
    std::uint64_t idle = 0;
  };

  struct IoPrev {
    std::uint64_t sectors_read = 0;
    std::uint64_t sectors_written = 0;
    std::uint64_t ms_io = 0;
    std::chrono::steady_clock::time_point time;
  };

  struct NetPrev {
    std::uint64_t rx_bytes = 0;
    std::uint64_t tx_bytes = 0;
    std::chrono::steady_clock::time_point time;
  };

  static CpuJiffies ParseCpuLine(const std::string& line);

  // Longest matching /proc/mounts prefix for path; empty when unreadable.
  static std::string FilesystemType(const std::string& path);

  NetInterfaceInfo SampleNetInterface(
      const NetCounters& counter,
      const std::map<std::string, std::vector<std::string>>& addresses,
      std::chrono::steady_clock::time_point now);
  void SelectNetworkInterfaceIfNeeded(
      const std::vector<NetInterfaceInfo>& rows);

  CpuJiffies previous_{};
  std::vector<CpuJiffies> previous_cores_;
  IoPrev disk_prev_{};
  std::map<std::string, NetPrev> net_prev_;
  bool disk_primed_ = false;
  std::string disk_name_;
  std::string net_iface_;
};

}  // namespace tauriel

#endif  // TAURIEL_SYSTEM_INFO_HPP