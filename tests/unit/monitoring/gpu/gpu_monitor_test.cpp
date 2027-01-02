#include "tauriel/monitoring/gpu/gpu_monitor.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <system_error>

#include "test_helpers.hpp"

namespace {

using tauriel::GpuMonitor;
using tauriel_test::MakeTempRoot;
using tauriel_test::WriteTextFile;

constexpr const char* kRtxModel = "NVIDIA GeForce RTX 3050 Laptop GPU";

struct GpuSysfsFixture {
  std::string root = MakeTempRoot();

  GpuSysfsFixture() {
    if (!root.empty()) {
      std::filesystem::create_directories(root);
    }
  }

  ~GpuSysfsFixture() {
    if (!root.empty()) {
      std::error_code ec;
      std::filesystem::remove_all(root, ec);
    }
  }

  GpuSysfsFixture(const GpuSysfsFixture&) = delete;
  GpuSysfsFixture& operator=(const GpuSysfsFixture&) = delete;

  [[nodiscard]] std::string Path(const std::string& relative) const {
    return root + "/" + relative;
  }
};

void ExpectMetricsAbsent(const tauriel::GpuInfo& info) {
  for (const double kMetric : {
           info.util_percent,
           info.vram_percent,
           info.gtt_percent,
           info.temp_c,
           info.clock_mhz,
       }) {
    EXPECT_DOUBLE_EQ(kMetric, -1.0);
  }
}

void ExpectGpuAbsent(const tauriel::GpuInfo& info) {
  EXPECT_FALSE(info.available);
  ExpectMetricsAbsent(info);
  EXPECT_TRUE(info.driver.empty());
  EXPECT_TRUE(info.model.empty());
}

void ExpectPercentInRange(double percent) {
  EXPECT_GE(percent, 0.0);
  EXPECT_LE(percent, 100.0);
}

void ExpectPartialMetricsValid(const tauriel::GpuInfo& info) {
  for (const double kPercent :
       {info.util_percent, info.vram_percent, info.gtt_percent}) {
    if (kPercent >= 0) {
      ExpectPercentInRange(kPercent);
    }
  }
  if (info.temp_c >= 0) {
    EXPECT_GT(info.temp_c, -50.0);
    EXPECT_LT(info.temp_c, 150.0);
  }
  if (info.clock_mhz > 0) {
    EXPECT_GT(info.clock_mhz, 0.0);
  }
}

tauriel::GpuInfo FakeNvidiaProbe() {
  tauriel::GpuInfo info;
  info.available = true;
  info.util_percent = 42.0;
  info.vram_percent = 50.0;
  info.gtt_percent = -1.0;
  info.temp_c = 51.0;
  info.clock_mhz = 210.0;
  info.driver = "nvidia";
  info.model = kRtxModel;
  return info;
}

tauriel::GpuInfo FakeNvidiaProbeWithGtt() {
  tauriel::GpuInfo info = FakeNvidiaProbe();
  info.gtt_percent = 35.0;
  return info;
}

tauriel::GpuInfo EmptyNvidiaProbe() { return {}; }

tauriel::GpuInfo ModelOnlyNvidiaProbe() {
  tauriel::GpuInfo info;
  info.driver = "nvidia";
  info.model = kRtxModel;
  return info;
}

TEST(GpuInfo, ParsesSysfsNumbers) {
  EXPECT_DOUBLE_EQ(GpuMonitor::ParseGpuNumber("42\n"), 42.0);
  EXPECT_DOUBLE_EQ(GpuMonitor::ParseGpuNumber("1900000000"), 1900000000.0);
  // Absent/garbage content means "n/a", never a fabricated zero.
  EXPECT_DOUBLE_EQ(GpuMonitor::ParseGpuNumber(""), -1.0);
  EXPECT_DOUBLE_EQ(GpuMonitor::ParseGpuNumber("\n"), -1.0);
  EXPECT_DOUBLE_EQ(GpuMonitor::ParseGpuNumber("busy"), -1.0);
}

TEST(GpuInfo, ParsesNvidiaProcModel) {
  EXPECT_EQ(GpuMonitor::ParseNvidiaProcModel(
                "Model: NVIDIA GeForce RTX 3050 Laptop GPU\n"
                "Bus Location: 0000:01:00.0\n"),
            kRtxModel);
  EXPECT_EQ(GpuMonitor::ParseNvidiaProcModel(
                "Bus Location: 0000:01:00.0\nModel:   Custom GPU  \n"),
            "Custom GPU");
  EXPECT_TRUE(
      GpuMonitor::ParseNvidiaProcModel("Bus Location: 0000:01:00.0").empty());
  EXPECT_TRUE(GpuMonitor::ParseNvidiaProcModel("Model:   \n").empty());
  EXPECT_TRUE(GpuMonitor::ParseNvidiaProcModel("").empty());
}

TEST(GpuInfo, RatioPercentFromByteCounts) {
  EXPECT_DOUBLE_EQ(GpuMonitor::ParseGpuRatio("536870912\n", "1073741824\n"),
                   50.0);
  // Zero/missing total would divide by zero: report n/a.
  EXPECT_DOUBLE_EQ(GpuMonitor::ParseGpuRatio("100", "0"), -1.0);
  EXPECT_DOUBLE_EQ(GpuMonitor::ParseGpuRatio("", "1073741824"), -1.0);
  EXPECT_DOUBLE_EQ(GpuMonitor::ParseGpuRatio("1", ""), -1.0);
}

TEST(GpuInfo, MapsNvidiaReadingMetrics) {
  tauriel::NvidiaReading reading;
  reading.model = kRtxModel;
  reading.util_percent = 42.0;
  reading.vram_used_bytes = 536870912ULL;
  reading.vram_total_bytes = 1073741824ULL;
  reading.temp_c = 51.0;
  reading.clock_mhz = 210.0;

  const tauriel::GpuInfo kInfo = GpuMonitor::MapNvidiaReading(reading);
  EXPECT_TRUE(kInfo.available);
  EXPECT_EQ(kInfo.driver, "nvidia");
  EXPECT_EQ(kInfo.model, kRtxModel);
  EXPECT_DOUBLE_EQ(kInfo.util_percent, 42.0);
  EXPECT_DOUBLE_EQ(kInfo.vram_percent, 50.0);
  EXPECT_DOUBLE_EQ(kInfo.gtt_percent, -1.0);
  EXPECT_DOUBLE_EQ(kInfo.temp_c, 51.0);
  EXPECT_DOUBLE_EQ(kInfo.clock_mhz, 210.0);
}

TEST(GpuInfo, MapsNvidiaReadingClampsAndDropsInvalid) {
  tauriel::NvidiaReading reading;
  reading.model = kRtxModel;
  reading.util_percent = 150.0;
  reading.vram_used_bytes = 512ULL;
  reading.vram_total_bytes = 0ULL;
  reading.temp_c = -5.0;
  reading.clock_mhz = 0.0;

  const tauriel::GpuInfo kClamped = GpuMonitor::MapNvidiaReading(reading);
  EXPECT_TRUE(kClamped.available);
  EXPECT_EQ(kClamped.driver, "nvidia");
  EXPECT_EQ(kClamped.model, kRtxModel);
  EXPECT_DOUBLE_EQ(kClamped.util_percent, 100.0);
  EXPECT_DOUBLE_EQ(kClamped.vram_percent, -1.0);
  EXPECT_DOUBLE_EQ(kClamped.gtt_percent, -1.0);
  EXPECT_DOUBLE_EQ(kClamped.temp_c, -1.0);
  EXPECT_DOUBLE_EQ(kClamped.clock_mhz, -1.0);

  reading.util_percent = -5.0;
  reading.clock_mhz = -10.0;
  const tauriel::GpuInfo kNegative = GpuMonitor::MapNvidiaReading(reading);
  EXPECT_FALSE(kNegative.available);
  EXPECT_EQ(kNegative.driver, "nvidia");
  EXPECT_EQ(kNegative.model, kRtxModel);
  EXPECT_DOUBLE_EQ(kNegative.util_percent, -1.0);
  EXPECT_DOUBLE_EQ(kNegative.vram_percent, -1.0);
  EXPECT_DOUBLE_EQ(kNegative.gtt_percent, -1.0);
  EXPECT_DOUBLE_EQ(kNegative.temp_c, -1.0);
  EXPECT_DOUBLE_EQ(kNegative.clock_mhz, -1.0);
}

TEST(GpuInfo, MapsNvidiaReadingKeepsModelWhenUnavailable) {
  tauriel::NvidiaReading reading;
  reading.model = kRtxModel;

  const tauriel::GpuInfo kInfo = GpuMonitor::MapNvidiaReading(reading);
  EXPECT_FALSE(kInfo.available);
  EXPECT_EQ(kInfo.driver, "nvidia");
  EXPECT_EQ(kInfo.model, kRtxModel);
  EXPECT_DOUBLE_EQ(kInfo.util_percent, -1.0);
  EXPECT_DOUBLE_EQ(kInfo.vram_percent, -1.0);
  EXPECT_DOUBLE_EQ(kInfo.gtt_percent, -1.0);
  EXPECT_DOUBLE_EQ(kInfo.temp_c, -1.0);
  EXPECT_DOUBLE_EQ(kInfo.clock_mhz, -1.0);
}

TEST(GpuInfo, LiveReaderNeverFakes) {
  const tauriel::GpuInfo kGpu = GpuMonitor::GetGpuInfo();
  if (!kGpu.available) {
    ExpectGpuAbsent(kGpu);
    return;
  }
  // Partial backends may leave individual sensors absent; validate only
  // fields that report a value.
  ExpectPartialMetricsValid(kGpu);
  if (kGpu.driver == "nvidia") {
    EXPECT_DOUBLE_EQ(kGpu.gtt_percent, -1.0);
  }
}

TEST(GpuInfoFixture, ReadsAmdSysfsMetricsAndDriver) {
  GpuSysfsFixture fx;
  std::filesystem::create_directories(fx.Path("card0/device/hwmon/hwmon0"));
  WriteTextFile(fx.Path("card0/device/gpu_busy_percent"), "42\n");
  WriteTextFile(fx.Path("card0/device/mem_info_vram_used"), "536870912\n");
  WriteTextFile(fx.Path("card0/device/mem_info_vram_total"), "1073741824\n");
  WriteTextFile(fx.Path("card0/device/mem_info_gtt_used"), "100\n");
  WriteTextFile(fx.Path("card0/device/mem_info_gtt_total"), "0\n");
  WriteTextFile(fx.Path("card0/device/hwmon/hwmon0/name"), "amdgpu\n");
  WriteTextFile(fx.Path("card0/device/hwmon/hwmon0/temp1_input"), "53000\n");
  WriteTextFile(fx.Path("card0/device/hwmon/hwmon0/freq1_input"),
                "210000000\n");
  WriteTextFile(fx.Path("card0/device/uevent"), "DRIVER=amdgpu\n");

  const tauriel::GpuInfo kInfo = GpuMonitor::GetGpuInfoFrom(fx.root);
  EXPECT_TRUE(kInfo.available);
  EXPECT_DOUBLE_EQ(kInfo.util_percent, 42.0);
  EXPECT_DOUBLE_EQ(kInfo.vram_percent, 50.0);
  EXPECT_DOUBLE_EQ(kInfo.gtt_percent, -1.0);
  EXPECT_DOUBLE_EQ(kInfo.temp_c, 53.0);
  EXPECT_DOUBLE_EQ(kInfo.clock_mhz, 210.0);
  EXPECT_EQ(kInfo.driver, "amdgpu");
  EXPECT_TRUE(kInfo.model.empty());
}

TEST(GpuInfoFixture, IgnoresConnectorsAndPicksValidCard) {
  GpuSysfsFixture fx;
  std::filesystem::create_directories(fx.Path("card0-DP-1/device"));
  std::filesystem::create_directories(fx.Path("card0/device"));
  std::filesystem::create_directories(fx.Path("card1/device"));
  WriteTextFile(fx.Path("card0-DP-1/device/gpu_busy_percent"), "10\n");
  WriteTextFile(fx.Path("card1/device/gpu_busy_percent"), "33\n");

  const tauriel::GpuInfo kInfo = GpuMonitor::GetGpuInfoFrom(fx.root);
  EXPECT_TRUE(kInfo.available);
  EXPECT_DOUBLE_EQ(kInfo.util_percent, 33.0);
  EXPECT_DOUBLE_EQ(kInfo.vram_percent, -1.0);
  EXPECT_DOUBLE_EQ(kInfo.gtt_percent, -1.0);
  EXPECT_DOUBLE_EQ(kInfo.temp_c, -1.0);
  EXPECT_DOUBLE_EQ(kInfo.clock_mhz, -1.0);
  EXPECT_TRUE(kInfo.driver.empty());
  EXPECT_TRUE(kInfo.model.empty());
}

TEST(GpuInfoFixture, EmptyRootReportsAbsent) {
  GpuSysfsFixture fx;
  ExpectGpuAbsent(GpuMonitor::GetGpuInfoFrom(fx.root));
  ExpectGpuAbsent(GpuMonitor::GetGpuInfoFrom(fx.Path("missing")));
}

TEST(GpuInfoFixture, MalformedBusyReportsAbsent) {
  GpuSysfsFixture fx;
  std::filesystem::create_directories(fx.Path("card0/device"));
  WriteTextFile(fx.Path("card0/device/gpu_busy_percent"), "busy\n");
  ExpectGpuAbsent(GpuMonitor::GetGpuInfoFrom(fx.root));
}

TEST(GpuInfoFixture, IntelClockOnlyFallback) {
  GpuSysfsFixture fx;
  std::filesystem::create_directories(fx.Path("card1/device"));
  WriteTextFile(fx.Path("card1/device/uevent"), "DRIVER=i915\n");
  WriteTextFile(fx.Path("card1/gt_cur_freq_mhz"), "300\n");

  const tauriel::GpuInfo kInfo = GpuMonitor::GetGpuInfoFrom(fx.root);
  EXPECT_TRUE(kInfo.available);
  EXPECT_EQ(kInfo.driver, "i915");
  EXPECT_DOUBLE_EQ(kInfo.clock_mhz, 300.0);
  EXPECT_DOUBLE_EQ(kInfo.util_percent, -1.0);
  EXPECT_DOUBLE_EQ(kInfo.vram_percent, -1.0);
  EXPECT_DOUBLE_EQ(kInfo.gtt_percent, -1.0);
  EXPECT_DOUBLE_EQ(kInfo.temp_c, -1.0);
  EXPECT_TRUE(kInfo.model.empty());
}

TEST(GpuInfoFixture, IntelVendorAndNestedClockFallback) {
  GpuSysfsFixture fx;
  std::filesystem::create_directories(fx.Path("card0/device"));
  std::filesystem::create_directories(fx.Path("card0/gt/gt0"));
  WriteTextFile(fx.Path("card0/device/vendor"), "0x8086\n");
  WriteTextFile(fx.Path("card0/gt/gt0/rps_act_freq_mhz"), "450\n");

  const tauriel::GpuInfo kInfo = GpuMonitor::GetGpuInfoFrom(fx.root);
  EXPECT_TRUE(kInfo.available);
  EXPECT_EQ(kInfo.driver, "i915");
  EXPECT_DOUBLE_EQ(kInfo.clock_mhz, 450.0);
  EXPECT_DOUBLE_EQ(kInfo.util_percent, -1.0);
  EXPECT_DOUBLE_EQ(kInfo.vram_percent, -1.0);
  EXPECT_DOUBLE_EQ(kInfo.gtt_percent, -1.0);
  EXPECT_DOUBLE_EQ(kInfo.temp_c, -1.0);
  EXPECT_TRUE(kInfo.model.empty());
}

TEST(GpuInfoFixture, HybridPrefersNvidiaAndFallsBackToIntel) {
  GpuSysfsFixture fx;
  std::filesystem::create_directories(fx.Path("card0/device"));
  std::filesystem::create_directories(fx.Path("card1/device"));
  WriteTextFile(fx.Path("card0/device/uevent"), "DRIVER=nvidia\n");
  WriteTextFile(fx.Path("card0/device/vendor"), "0x10de\n");
  WriteTextFile(fx.Path("card1/device/uevent"), "DRIVER=i915\n");
  WriteTextFile(fx.Path("card1/gt_cur_freq_mhz"), "300\n");

  const tauriel::GpuInfo kHybrid =
      GpuMonitor::GetGpuInfoFrom(fx.root, FakeNvidiaProbe);
  EXPECT_TRUE(kHybrid.available);
  EXPECT_EQ(kHybrid.driver, "nvidia");
  EXPECT_EQ(kHybrid.model, kRtxModel);
  EXPECT_DOUBLE_EQ(kHybrid.util_percent, 42.0);
  EXPECT_DOUBLE_EQ(kHybrid.vram_percent, 50.0);
  EXPECT_DOUBLE_EQ(kHybrid.gtt_percent, -1.0);
  EXPECT_DOUBLE_EQ(kHybrid.temp_c, 51.0);
  EXPECT_DOUBLE_EQ(kHybrid.clock_mhz, 210.0);

  const tauriel::GpuInfo kFallback =
      GpuMonitor::GetGpuInfoFrom(fx.root, EmptyNvidiaProbe);
  EXPECT_TRUE(kFallback.available);
  EXPECT_EQ(kFallback.driver, "i915");
  EXPECT_TRUE(kFallback.model.empty());
  EXPECT_DOUBLE_EQ(kFallback.util_percent, -1.0);
  EXPECT_DOUBLE_EQ(kFallback.vram_percent, -1.0);
  EXPECT_DOUBLE_EQ(kFallback.gtt_percent, -1.0);
  EXPECT_DOUBLE_EQ(kFallback.temp_c, -1.0);
  EXPECT_DOUBLE_EQ(kFallback.clock_mhz, 300.0);
}

TEST(GpuInfoFixture, AmdWinsOverIntelWithoutProbe) {
  GpuSysfsFixture fx;
  std::filesystem::create_directories(fx.Path("card0/device"));
  std::filesystem::create_directories(fx.Path("card1/device"));
  WriteTextFile(fx.Path("card0/device/uevent"), "DRIVER=i915\n");
  WriteTextFile(fx.Path("card0/gt_cur_freq_mhz"), "300\n");
  WriteTextFile(fx.Path("card1/device/uevent"), "DRIVER=amdgpu\n");
  WriteTextFile(fx.Path("card1/device/gpu_busy_percent"), "33\n");

  const tauriel::GpuInfo kInfo = GpuMonitor::GetGpuInfoFrom(fx.root);
  EXPECT_TRUE(kInfo.available);
  EXPECT_EQ(kInfo.driver, "amdgpu");
  EXPECT_DOUBLE_EQ(kInfo.util_percent, 33.0);
  EXPECT_DOUBLE_EQ(kInfo.vram_percent, -1.0);
  EXPECT_DOUBLE_EQ(kInfo.gtt_percent, -1.0);
  EXPECT_DOUBLE_EQ(kInfo.temp_c, -1.0);
  EXPECT_DOUBLE_EQ(kInfo.clock_mhz, -1.0);
  EXPECT_TRUE(kInfo.model.empty());
}

TEST(GpuInfoFixture, KeepsNvidiaModelIdentityWhenUnavailable) {
  GpuSysfsFixture fx;
  std::filesystem::create_directories(fx.Path("card0/device"));
  std::filesystem::create_directories(fx.Path("card1/device"));
  WriteTextFile(fx.Path("card0/device/uevent"), "DRIVER=nvidia\n");
  WriteTextFile(fx.Path("card1/device/uevent"), "DRIVER=i915\n");
  WriteTextFile(fx.Path("card1/gt_cur_freq_mhz"), "300\n");

  const tauriel::GpuInfo kInfo =
      GpuMonitor::GetGpuInfoFrom(fx.root, ModelOnlyNvidiaProbe);
  EXPECT_FALSE(kInfo.available);
  EXPECT_EQ(kInfo.driver, "nvidia");
  EXPECT_EQ(kInfo.model, kRtxModel);
  EXPECT_DOUBLE_EQ(kInfo.util_percent, -1.0);
  EXPECT_DOUBLE_EQ(kInfo.vram_percent, -1.0);
  EXPECT_DOUBLE_EQ(kInfo.gtt_percent, -1.0);
  EXPECT_DOUBLE_EQ(kInfo.temp_c, -1.0);
  EXPECT_DOUBLE_EQ(kInfo.clock_mhz, -1.0);
}

TEST(GpuInfoFixture, NvidiaVendorOnlyInvokesProbe) {
  GpuSysfsFixture fx;
  std::filesystem::create_directories(fx.Path("card0/device"));
  WriteTextFile(fx.Path("card0/device/vendor"), "0x10de\n");

  const tauriel::GpuInfo kInfo =
      GpuMonitor::GetGpuInfoFrom(fx.root, FakeNvidiaProbeWithGtt);
  EXPECT_TRUE(kInfo.available);
  EXPECT_EQ(kInfo.driver, "nvidia");
  EXPECT_EQ(kInfo.model, kRtxModel);
  EXPECT_DOUBLE_EQ(kInfo.util_percent, 42.0);
  EXPECT_DOUBLE_EQ(kInfo.vram_percent, 50.0);
  EXPECT_DOUBLE_EQ(kInfo.gtt_percent, -1.0);
  EXPECT_DOUBLE_EQ(kInfo.temp_c, 51.0);
  EXPECT_DOUBLE_EQ(kInfo.clock_mhz, 210.0);
  EXPECT_DOUBLE_EQ(kInfo.power_w, -1.0);
}

TEST(GpuInfo, MapsNvidiaReadingPower) {
  tauriel::NvidiaReading reading;
  reading.power_mw = 45500.0;

  const tauriel::GpuInfo kInfo = GpuMonitor::MapNvidiaReading(reading);
  EXPECT_TRUE(kInfo.available);
  EXPECT_DOUBLE_EQ(kInfo.power_w, 45.5);
}

TEST(GpuInfo, MapsNvidiaReadingInvalidPower) {
  tauriel::NvidiaReading reading;
  reading.power_mw = -1.0;

  const tauriel::GpuInfo kInfo = GpuMonitor::MapNvidiaReading(reading);
  EXPECT_FALSE(kInfo.available);
  EXPECT_DOUBLE_EQ(kInfo.power_w, -1.0);
}

TEST(GpuInfoFixture, ReadsAmdSysfsPowerFromHwmonAverage) {
  GpuSysfsFixture fx;
  std::filesystem::create_directories(fx.Path("card0/device/hwmon/hwmon0"));
  WriteTextFile(fx.Path("card0/device/gpu_busy_percent"), "10\n");
  WriteTextFile(fx.Path("card0/device/hwmon/hwmon0/name"), "amdgpu\n");
  WriteTextFile(fx.Path("card0/device/hwmon/hwmon0/power1_average"),
                "35000000\n");
  WriteTextFile(fx.Path("card0/device/hwmon/hwmon0/power1_input"),
                "99000000\n");

  const tauriel::GpuInfo kInfo = GpuMonitor::GetGpuInfoFrom(fx.root);
  EXPECT_TRUE(kInfo.available);
  EXPECT_DOUBLE_EQ(kInfo.power_w, 35.0);
}

TEST(GpuInfoFixture, ReadsAmdSysfsPowerFromInputFallback) {
  GpuSysfsFixture fx;
  std::filesystem::create_directories(fx.Path("card0/device/hwmon/hwmon0"));
  WriteTextFile(fx.Path("card0/device/gpu_busy_percent"), "10\n");
  WriteTextFile(fx.Path("card0/device/hwmon/hwmon0/name"), "amdgpu\n");
  WriteTextFile(fx.Path("card0/device/hwmon/hwmon0/power1_input"),
                "12500000\n");

  const tauriel::GpuInfo kInfo = GpuMonitor::GetGpuInfoFrom(fx.root);
  EXPECT_TRUE(kInfo.available);
  EXPECT_DOUBLE_EQ(kInfo.power_w, 12.5);
}

}  // namespace
