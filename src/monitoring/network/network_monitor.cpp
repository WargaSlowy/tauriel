#include "tauriel/monitoring/network/network_monitor.hpp"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <limits>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "tauriel/core/text_utils.hpp"

namespace tauriel {

namespace {

constexpr double kBytesPerMb = 1024.0 * 1024.0;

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

}  // namespace

std::vector<NetCounters> NetworkMonitor::ParseProcNetDev(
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

NetInterfaceInfo NetworkMonitor::SampleNetInterface(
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

void NetworkMonitor::SelectNetworkInterfaceIfNeeded(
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

std::vector<NetInterfaceInfo> NetworkMonitor::GetNetworkInterfaces(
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

void NetworkMonitor::SetNetworkInterface(const std::string& name) {
  net_iface_ = name;
}

std::string NetworkMonitor::SelectedNetworkInterface() const {
  return net_iface_;
}

NetRate NetworkMonitor::GetNetworkIo() {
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

NetConnectionStatus NetworkMonitor::ParseProcNetRoute(
    const std::string& content) {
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

NetConnectionStatus NetworkMonitor::GetNetworkRoute() {
  std::ifstream route("/proc/net/route");
  if (!route) {
    return {};
  }
  std::ostringstream buffer;
  buffer << route.rdbuf();
  return ParseProcNetRoute(buffer.str());
}

std::string NetworkMonitor::ParseNetTypeLabel(const std::string& arphrd_code,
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

NetStaticInfo NetworkMonitor::GetNetStaticInfo(const std::string& iface) {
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

}  // namespace tauriel
