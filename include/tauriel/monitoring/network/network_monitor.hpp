#ifndef TAURIEL_MONITORING_NETWORK_NETWORK_MONITOR_HPP
#define TAURIEL_MONITORING_NETWORK_NETWORK_MONITOR_HPP

#include <chrono>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace tauriel {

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

class NetworkMonitor {
 public:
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

  // One interface's static sysfs facts for the detail dialog. Pure reads of
  // /sys/class/net/<iface>/, on demand only, absent values stay "".
  static NetStaticInfo GetNetStaticInfo(const std::string& iface);
  // ARPHRD type code + wireless-dir flag to a display label. Pure, no I/O.
  static std::string ParseNetTypeLabel(const std::string& arphrd_code,
                                       bool has_wireless);

 private:
  struct NetPrev {
    std::uint64_t rx_bytes = 0;
    std::uint64_t tx_bytes = 0;
    std::chrono::steady_clock::time_point time;
  };

  NetInterfaceInfo SampleNetInterface(
      const NetCounters& counter,
      const std::map<std::string, std::vector<std::string>>& addresses,
      std::chrono::steady_clock::time_point now);
  void SelectNetworkInterfaceIfNeeded(
      const std::vector<NetInterfaceInfo>& rows);

  std::map<std::string, NetPrev> net_prev_;
  std::string net_iface_;
};

}  // namespace tauriel

#endif  // TAURIEL_MONITORING_NETWORK_NETWORK_MONITOR_HPP
