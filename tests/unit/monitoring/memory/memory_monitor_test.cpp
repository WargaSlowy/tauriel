#include "tauriel/monitoring/memory/memory_monitor.hpp"

#include <gtest/gtest.h>

namespace {

using tauriel::MemoryMonitor;

TEST(MemoryUsage, PercentagesAreConsistent) {
  const tauriel::MemoryUsage kM = MemoryMonitor::GetMemoryUsage();
  EXPECT_GT(kM.total_gb, 0.0);
  EXPECT_GE(kM.used_percent, 0.0);
  EXPECT_LE(kM.used_percent, 100.0);
  EXPECT_GE(kM.free_percent, 0.0);
  EXPECT_LE(kM.free_percent, 100.0);
  EXPECT_GE(kM.cached_percent, 0.0);
  EXPECT_LE(kM.cached_percent, 100.0);
  EXPECT_GE(kM.buffers_percent, 0.0);
  EXPECT_LE(kM.buffers_percent, 100.0);
  EXPECT_GE(kM.swap_percent, 0.0);
  EXPECT_LE(kM.swap_percent, 100.0);
  EXPECT_NEAR(kM.used_percent + kM.free_percent + kM.cached_percent, 100.0,
              0.5);
}

}  // namespace
