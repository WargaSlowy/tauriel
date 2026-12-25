#include "tauriel/monitoring/gpu/gpu_monitor.hpp"

#include <gtest/gtest.h>

namespace {

using tauriel::GpuMonitor;

TEST(GpuInfo, ParsesSysfsNumbers) {
  EXPECT_DOUBLE_EQ(GpuMonitor::ParseGpuNumber("42\n"), 42.0);
  EXPECT_DOUBLE_EQ(GpuMonitor::ParseGpuNumber("1900000000"), 1900000000.0);
  // Absent/garbage content means "n/a", never a fabricated zero.
  EXPECT_DOUBLE_EQ(GpuMonitor::ParseGpuNumber(""), -1.0);
  EXPECT_DOUBLE_EQ(GpuMonitor::ParseGpuNumber("\n"), -1.0);
  EXPECT_DOUBLE_EQ(GpuMonitor::ParseGpuNumber("busy"), -1.0);
}

TEST(GpuInfo, RatioPercentFromByteCounts) {
  EXPECT_DOUBLE_EQ(GpuMonitor::ParseGpuRatio("536870912\n", "1073741824\n"),
                   50.0);
  // Zero/missing total would divide by zero: report n/a.
  EXPECT_DOUBLE_EQ(GpuMonitor::ParseGpuRatio("100", "0"), -1.0);
  EXPECT_DOUBLE_EQ(GpuMonitor::ParseGpuRatio("", "1073741824"), -1.0);
  EXPECT_DOUBLE_EQ(GpuMonitor::ParseGpuRatio("1", ""), -1.0);
}

TEST(GpuInfo, LiveReaderNeverFakes) {
  const tauriel::GpuInfo kGpu = GpuMonitor::GetGpuInfo();
  if (!kGpu.available) {
    // No sysfs gpu_busy_percent (e.g. Intel iGPU): everything is n/a.
    EXPECT_DOUBLE_EQ(kGpu.util_percent, -1.0);
    EXPECT_TRUE(kGpu.driver.empty());
    return;
  }
  EXPECT_GE(kGpu.util_percent, 0.0);
  EXPECT_LE(kGpu.util_percent, 100.0);
  for (const double kPct : {kGpu.vram_percent, kGpu.gtt_percent}) {
    if (kPct >= 0) {
      EXPECT_GE(kPct, 0.0);
      EXPECT_LE(kPct, 100.0);
    }
  }
  if (kGpu.temp_c >= 0) {
    EXPECT_GT(kGpu.temp_c, -50.0);
    EXPECT_LT(kGpu.temp_c, 150.0);
  }
  if (kGpu.clock_mhz >= 0) {
    EXPECT_GT(kGpu.clock_mhz, 0.0);
  }
}

}  // namespace
