#include "tauriel/monitoring/network/network_monitor.hpp"

#include <gtest/gtest.h>

#include "test_helpers.hpp"

namespace {

using tauriel::NetworkMonitor;
using tauriel_test::MakeTempRoot;
using tauriel_test::WriteTextFile;

TEST(ParseNetTypeLabel, Mapping) {
  EXPECT_EQ(NetworkMonitor::ParseNetTypeLabel("1", false), "Ethernet");
  EXPECT_EQ(NetworkMonitor::ParseNetTypeLabel("772", false), "Loopback");
  EXPECT_EQ(NetworkMonitor::ParseNetTypeLabel("1", true), "Wi-Fi");
  EXPECT_EQ(NetworkMonitor::ParseNetTypeLabel("801", false), "801");
  EXPECT_EQ(NetworkMonitor::ParseNetTypeLabel("", false), "");
  EXPECT_EQ(NetworkMonitor::ParseNetTypeLabel("", true), "Wi-Fi");
}

TEST(ParseProcNetDev, ParsesValidLinesAndSkipsMalformed) {
  const std::string kContent =
      "Inter-|   Receive                                                |  "
      "Transmit\n"
      " face |bytes    packets errs drop fifo frame compressed multicast|bytes "
      "   packets errs drop fifo colls carrier compressed\n"
      "    lo: 100 1 0 0 0 0 0 0 200 2 0 0 0 0 0 0\n"
      "  eth0: 1000 10 0 0 0 0 0 0 2000 20 0 0 0 0 0 0\n"
      "  short: 1 2 3\n"
      "  bad: abc 1 0 0 0 0 0 0 2000 20 0 0 0 0 0 0\n";
  const std::vector<tauriel::NetCounters> kRows =
      NetworkMonitor::ParseProcNetDev(kContent);
  ASSERT_EQ(kRows.size(), 2U);
  EXPECT_EQ(kRows[0].interface, "lo");
  EXPECT_EQ(kRows[0].rx_bytes, 100U);
  EXPECT_EQ(kRows[0].tx_bytes, 200U);
  EXPECT_EQ(kRows[1].interface, "eth0");
  EXPECT_EQ(kRows[1].rx_bytes, 1000U);
  EXPECT_EQ(kRows[1].tx_bytes, 2000U);
  EXPECT_TRUE(NetworkMonitor::ParseProcNetDev("").empty());
}

TEST(ParseProcNetRoute, DefaultRouteAndUnavailableStates) {
  const std::string kHeader =
      "Iface\tDestination\tGateway \tFlags\tRefCnt\tUse\tMetric\tMask\t"
      "MTU\tWindow\tIRTT\n";
  EXPECT_FALSE(NetworkMonitor::ParseProcNetRoute("").available);

  const tauriel::NetConnectionStatus kConnected =
      NetworkMonitor::ParseProcNetRoute(
          kHeader +
          "wlan0\t00000000\t0101A8C0\t0003\t0\t0\t600\t00000000\t0\t0\t0\n");
  EXPECT_TRUE(kConnected.available);
  EXPECT_TRUE(kConnected.connected);
  EXPECT_EQ(kConnected.interface, "wlan0");
  EXPECT_EQ(kConnected.gateway, "192.168.1.1");

  const tauriel::NetConnectionStatus kNoDefault =
      NetworkMonitor::ParseProcNetRoute(
          kHeader +
          "wlan0\t0001A8C0\t00000000\t0001\t0\t0\t600\t00FFFFFF\t0\t0\t0\n");
  EXPECT_TRUE(kNoDefault.available);
  EXPECT_FALSE(kNoDefault.connected);
  EXPECT_TRUE(kNoDefault.interface.empty());
  EXPECT_TRUE(kNoDefault.gateway.empty());

  const tauriel::NetConnectionStatus kZeroGateway =
      NetworkMonitor::ParseProcNetRoute(
          kHeader +
          "eth0\t00000000\t00000000\t0001\t0\t0\t0\t00000000\t0\t0\t0\n");
  EXPECT_TRUE(kZeroGateway.available);
  EXPECT_TRUE(kZeroGateway.connected);
  EXPECT_EQ(kZeroGateway.interface, "eth0");
  EXPECT_TRUE(kZeroGateway.gateway.empty());
}

TEST(NetworkInterfaces, FixtureSamplingDeltasAndVanishedFallback) {
  const std::string kRoot = MakeTempRoot();
  ASSERT_FALSE(kRoot.empty());
  const std::string kNetDev = kRoot + "/net_dev";
  const std::string kHeader =
      "Inter-|   Receive                                                |  "
      "Transmit\n"
      " face |bytes    packets errs drop fifo frame compressed multicast|bytes "
      "   packets errs drop fifo colls carrier compressed\n";
  auto line = [](const std::string& name, std::uint64_t rx, std::uint64_t tx) {
    return "  " + name + ": " + std::to_string(rx) + " 1 0 0 0 0 0 0 " +
           std::to_string(tx) + " 1 0 0 0 0 0 0\n";
  };
  WriteTextFile(kNetDev,
                kHeader + line("eth0", 1000, 2000) + line("eth1", 5000, 6000));

  tauriel::NetworkMonitor info;
  info.SetNetworkInterface("eth1");
  const std::vector<tauriel::NetInterfaceInfo> kFirst =
      info.GetNetworkInterfaces(kNetDev);
  ASSERT_EQ(kFirst.size(), 2U);
  EXPECT_EQ(kFirst[0].interface, "eth0");
  EXPECT_EQ(kFirst[0].rx_bytes, 1000U);
  EXPECT_EQ(kFirst[0].tx_bytes, 2000U);
  EXPECT_EQ(kFirst[0].rx_mb_s, 0.0);
  EXPECT_EQ(kFirst[0].tx_mb_s, 0.0);
  EXPECT_EQ(kFirst[1].interface, "eth1");
  EXPECT_EQ(kFirst[1].rx_bytes, 5000U);
  EXPECT_EQ(kFirst[1].tx_bytes, 6000U);
  EXPECT_EQ(info.SelectedNetworkInterface(), "eth1");

  usleep(60000);
  WriteTextFile(kNetDev, kHeader +
                             line("eth0", 1000 + 1048576, 2000 + 2 * 1048576) +
                             line("eth1", 5000, 6000));
  const std::vector<tauriel::NetInterfaceInfo> kSecond =
      info.GetNetworkInterfaces(kNetDev);
  ASSERT_EQ(kSecond.size(), 2U);
  EXPECT_GT(kSecond[0].rx_mb_s, 0.0);
  EXPECT_GT(kSecond[0].tx_mb_s, kSecond[0].rx_mb_s);
  EXPECT_EQ(kSecond[1].rx_mb_s, 0.0);
  EXPECT_EQ(kSecond[1].tx_mb_s, 0.0);
  EXPECT_EQ(info.SelectedNetworkInterface(), "eth1");

  WriteTextFile(kNetDev,
                kHeader + line("eth0", 500, 600) + line("eth1", 5000, 6000));
  const std::vector<tauriel::NetInterfaceInfo> kReset =
      info.GetNetworkInterfaces(kNetDev);
  ASSERT_EQ(kReset.size(), 2U);
  EXPECT_EQ(kReset[0].rx_bytes, 500U);
  EXPECT_EQ(kReset[0].tx_bytes, 600U);
  EXPECT_EQ(kReset[0].rx_mb_s, 0.0);
  EXPECT_EQ(kReset[0].tx_mb_s, 0.0);

  WriteTextFile(kNetDev, kHeader + line("eth0", 1500, 1600));
  const std::vector<tauriel::NetInterfaceInfo> kVanished =
      info.GetNetworkInterfaces(kNetDev);
  ASSERT_EQ(kVanished.size(), 1U);
  EXPECT_EQ(kVanished[0].interface, "eth0");
  EXPECT_EQ(info.SelectedNetworkInterface(), "eth0");
  std::filesystem::remove_all(kRoot);
}

TEST(NetworkInterfaces, EmptyFixtureYieldsNoRows) {
  const std::string kRoot = MakeTempRoot();
  ASSERT_FALSE(kRoot.empty());
  const std::string kNetDev = kRoot + "/net_dev";
  WriteTextFile(kNetDev, "");
  tauriel::NetworkMonitor info;
  EXPECT_TRUE(info.GetNetworkInterfaces(kNetDev).empty());
  EXPECT_TRUE(info.SelectedNetworkInterface().empty());
  std::filesystem::remove_all(kRoot);
}

TEST(NetworkInterfaces, LiveListIncludesLoopbackWithAddress) {
  tauriel::NetworkMonitor info;
  const std::vector<tauriel::NetInterfaceInfo> kRows =
      info.GetNetworkInterfaces();
  ASSERT_FALSE(kRows.empty());
  bool found_lo = false;
  for (const tauriel::NetInterfaceInfo& row : kRows) {
    if (row.interface != "lo") {
      continue;
    }
    found_lo = true;
    EXPECT_FALSE(row.operstate.empty());
    bool has_loopback_ip = false;
    for (const std::string& addr : row.addresses) {
      if (addr == "127.0.0.1") {
        has_loopback_ip = true;
      }
    }
    EXPECT_TRUE(has_loopback_ip);
  }
  EXPECT_TRUE(found_lo);
}

TEST(NetworkRoute, LiveRouteReadableOnLinux) {
  EXPECT_TRUE(NetworkMonitor::GetNetworkRoute().available);
}

TEST(GetNetStaticInfo, LoopbackHasNoDevice) {
  const tauriel::NetStaticInfo kInfo = NetworkMonitor::GetNetStaticInfo("lo");
  EXPECT_EQ(kInfo.interface, "lo");
  EXPECT_EQ(kInfo.type, "Loopback");
  EXPECT_TRUE(kInfo.driver.empty());
  EXPECT_TRUE(kInfo.bus.empty());
  EXPECT_TRUE(kInfo.vendor_id.empty());
  EXPECT_TRUE(kInfo.device_id.empty());
  EXPECT_FALSE(kInfo.mac.empty());
  EXPECT_FALSE(kInfo.mtu.empty());
  EXPECT_FALSE(kInfo.operstate.empty());
}

TEST(GetNetStaticInfo, MissingInterfaceYieldsEmpty) {
  const tauriel::NetStaticInfo kInfo =
      NetworkMonitor::GetNetStaticInfo("tauriel-nope0");
  EXPECT_EQ(kInfo.interface, "tauriel-nope0");
  EXPECT_TRUE(kInfo.driver.empty());
  EXPECT_TRUE(kInfo.type.empty());
  EXPECT_TRUE(kInfo.bus.empty());
  EXPECT_TRUE(kInfo.mac.empty());
  EXPECT_TRUE(kInfo.speed.empty());
}

}  // namespace
