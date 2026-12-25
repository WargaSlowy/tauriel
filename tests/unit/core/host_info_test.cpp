#include "tauriel/core/host_info.hpp"

#include <gtest/gtest.h>

#include "tauriel/monitoring/cpu/cpu_monitor.hpp"

namespace {

using tauriel::CpuMonitor;
using tauriel::HostInfo;

TEST(KernelReaders, UptimeLoadAndKernelPresent) {
  EXPECT_FALSE(HostInfo::GetUptime().empty());
  EXPECT_FALSE(HostInfo::GetKernel().empty());
  const tauriel::LoadAverage kLoad = CpuMonitor::GetLoad();
  EXPECT_GE(kLoad.m1, 0.0);
  EXPECT_GE(kLoad.m5, 0.0);
  EXPECT_GE(kLoad.m15, 0.0);
}

TEST(SystemReaders, ShellFromEnvOrNA) {
  const std::string kShell = HostInfo::GetShell();
  // Either a basename from $SHELL or "n/a" when unset.
  EXPECT_FALSE(kShell.empty());
  EXPECT_EQ(kShell.find('/'), std::string::npos);  // basename only
}

}  // namespace
