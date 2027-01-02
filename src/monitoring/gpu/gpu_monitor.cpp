#include "tauriel/monitoring/gpu/gpu_monitor.hpp"

#include <dirent.h>
#include <dlfcn.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "tauriel/core/text_utils.hpp"

namespace tauriel {

namespace {

struct NvmlUtilization {
  unsigned int gpu;
  unsigned int memory;
};

struct NvmlMemory {
  std::uint64_t total;
  std::uint64_t free;
  std::uint64_t used;
};

constexpr int kTemperatureGpu = 0;
constexpr int kClockGraphics = 0;
constexpr int kClockSm = 1;

template <typename Fn>
bool LoadSymbol(void* library, const char* name, Fn* out) {
  void* symbol = dlsym(library, name);
  if (symbol == nullptr) {
    return false;
  }
  *out = reinterpret_cast<Fn>(symbol);
  return true;
}

class NvmlApi {
 public:
  using InitFn = int (*)();
  using ShutdownFn = int (*)();
  using GetCountFn = int (*)(unsigned int*);
  using GetHandleFn = int (*)(unsigned int, void**);
  using GetNameFn = int (*)(void*, char*, unsigned int);
  using GetUtilizationFn = int (*)(void*, NvmlUtilization*);
  using GetMemoryFn = int (*)(void*, NvmlMemory*);
  using GetTemperatureFn = int (*)(void*, int, unsigned int*);
  using GetClockFn = int (*)(void*, int, unsigned int*);
  using GetPowerUsageFn = int (*)(void*, unsigned int*);

  static NvmlApi& Instance() {
    static NvmlApi api;
    return api;
  }

  std::mutex& Mutex() { return mutex_; }

  bool EnsureReady() {
    if (initialized_) {
      return true;
    }
    if (library_ == nullptr) {
      library_ = dlopen("libnvidia-ml.so.1", RTLD_LAZY | RTLD_LOCAL);
      if (library_ == nullptr) {
        return false;
      }
    }
    if (!LoadSymbols() || init_ == nullptr) {
      Close();
      return false;
    }
    if (init_() != 0) {
      return false;
    }
    initialized_ = true;
    return true;
  }

  bool GetCount(unsigned int* count) const {
    return get_count_ != nullptr && get_count_(count) == 0;
  }

  bool GetHandle(unsigned int index, void** handle) const {
    return get_handle_ != nullptr && get_handle_(index, handle) == 0;
  }

  bool GetName(void* handle, char* name, unsigned int length) const {
    return get_name_ != nullptr && get_name_(handle, name, length) == 0;
  }

  bool GetUtilization(void* handle, NvmlUtilization* utilization) const {
    return get_utilization_ != nullptr &&
           get_utilization_(handle, utilization) == 0;
  }

  bool GetMemory(void* handle, NvmlMemory* memory) const {
    return get_memory_ != nullptr && get_memory_(handle, memory) == 0;
  }

  bool GetTemperature(void* handle, unsigned int* temperature) const {
    return get_temperature_ != nullptr &&
           get_temperature_(handle, kTemperatureGpu, temperature) == 0;
  }

  bool GetClock(void* handle, int clock_type, unsigned int* clock) const {
    return get_clock_ != nullptr && get_clock_(handle, clock_type, clock) == 0;
  }

  bool GetPowerUsage(void* handle, unsigned int* milliwatts) const {
    return get_power_usage_ != nullptr &&
           get_power_usage_(handle, milliwatts) == 0;
  }

  ~NvmlApi() {
    if (initialized_ && shutdown_ != nullptr) {
      shutdown_();
    }
    if (library_ != nullptr) {
      dlclose(library_);
      library_ = nullptr;
    }
  }

 private:
  bool LoadSymbols() {
    const bool kCore =
        LoadSymbol(library_, "nvmlInit_v2", &init_) &&
        LoadSymbol(library_, "nvmlShutdown", &shutdown_) &&
        LoadSymbol(library_, "nvmlDeviceGetCount_v2", &get_count_) &&
        LoadSymbol(library_, "nvmlDeviceGetHandleByIndex_v2", &get_handle_) &&
        LoadSymbol(library_, "nvmlDeviceGetName", &get_name_) &&
        LoadSymbol(library_, "nvmlDeviceGetUtilizationRates",
                   &get_utilization_) &&
        LoadSymbol(library_, "nvmlDeviceGetMemoryInfo", &get_memory_) &&
        LoadSymbol(library_, "nvmlDeviceGetTemperature", &get_temperature_) &&
        LoadSymbol(library_, "nvmlDeviceGetClockInfo", &get_clock_);
    // Optional: not present on all NVML versions/drivers.
    LoadSymbol(library_, "nvmlDeviceGetPowerUsage", &get_power_usage_);
    return kCore;
  }

  void Close() {
    if (library_ != nullptr) {
      dlclose(library_);
      library_ = nullptr;
    }
    initialized_ = false;
    init_ = nullptr;
    shutdown_ = nullptr;
    get_count_ = nullptr;
    get_handle_ = nullptr;
    get_name_ = nullptr;
    get_utilization_ = nullptr;
    get_memory_ = nullptr;
    get_temperature_ = nullptr;
    get_clock_ = nullptr;
    get_power_usage_ = nullptr;
  }

  std::mutex mutex_;
  void* library_ = nullptr;
  bool initialized_ = false;
  InitFn init_ = nullptr;
  ShutdownFn shutdown_ = nullptr;
  GetCountFn get_count_ = nullptr;
  GetHandleFn get_handle_ = nullptr;
  GetNameFn get_name_ = nullptr;
  GetUtilizationFn get_utilization_ = nullptr;
  GetMemoryFn get_memory_ = nullptr;
  GetTemperatureFn get_temperature_ = nullptr;
  GetClockFn get_clock_ = nullptr;
  GetPowerUsageFn get_power_usage_ = nullptr;
};

// Fallback identity when NVML cannot report the device name.
std::string ReadNvidiaProcModel() {
  DIR* gpus = opendir("/proc/driver/nvidia/gpus");
  if (gpus == nullptr) {
    return {};
  }
  std::vector<std::string> entries;
  for (dirent* entry = readdir(gpus); entry != nullptr; entry = readdir(gpus)) {
    const std::string kName = entry->d_name;
    if (kName != "." && kName != "..") {
      entries.push_back(kName);
    }
  }
  closedir(gpus);
  std::ranges::sort(entries);
  for (const std::string& entry : entries) {
    std::string path = "/proc/driver/nvidia/gpus/";
    path += entry;
    path += "/information";
    std::ifstream info(path);
    if (!info) {
      continue;
    }
    std::ostringstream content;
    content << info.rdbuf();
    const std::string kModel = GpuMonitor::ParseNvidiaProcModel(content.str());
    if (!kModel.empty()) {
      return kModel;
    }
  }
  return {};
}

GpuInfo ProbeNvidiaNvml() {
  NvmlApi& api = NvmlApi::Instance();
  std::scoped_lock lock(api.Mutex());
  if (!api.EnsureReady()) {
    return GpuInfo{};
  }

  unsigned int device_count = 0;
  if (!api.GetCount(&device_count) || device_count == 0) {
    return GpuInfo{};
  }

  void* handle = nullptr;
  if (!api.GetHandle(0, &handle) || handle == nullptr) {
    return GpuInfo{};
  }

  NvidiaReading reading;
  std::array<char, 96> name{};
  if (api.GetName(handle, name.data(),
                  static_cast<unsigned int>(name.size()))) {
    name.back() = '\0';
    reading.model = name.data();
  }

  NvmlUtilization utilization{};
  if (api.GetUtilization(handle, &utilization)) {
    reading.util_percent = static_cast<double>(utilization.gpu);
  }

  NvmlMemory memory{};
  if (api.GetMemory(handle, &memory)) {
    reading.vram_used_bytes = memory.used;
    reading.vram_total_bytes = memory.total;
  }

  unsigned int temperature = 0;
  if (api.GetTemperature(handle, &temperature)) {
    reading.temp_c = static_cast<double>(temperature);
  }

  unsigned int clock = 0;
  if (!api.GetClock(handle, kClockGraphics, &clock)) {
    clock = 0;
    if (!api.GetClock(handle, kClockSm, &clock)) {
      clock = 0;
    }
  }
  if (clock > 0) {
    reading.clock_mhz = static_cast<double>(clock);
  }

  unsigned int power_mw = 0;
  if (api.GetPowerUsage(handle, &power_mw)) {
    reading.power_mw = static_cast<double>(power_mw);
  }

  if (reading.model.empty()) {
    reading.model = ReadNvidiaProcModel();
  }

  return GpuMonitor::MapNvidiaReading(reading);
}

std::vector<std::string> ListCards(const std::string& drm_root) {
  std::vector<std::string> cards;
  DIR* drm = opendir(drm_root.c_str());
  if (drm == nullptr) {
    return cards;
  }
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
  return cards;
}

std::string ReadDeviceDriver(const std::string& device) {
  const std::string kTarget = SymlinkTarget(device + "/driver");
  std::string base = TrimStr(PathBase(kTarget));
  if (!base.empty()) {
    return base;
  }
  std::ifstream uevent(device + "/uevent");
  std::string line;
  while (std::getline(uevent, line)) {
    if (line.starts_with("DRIVER=")) {
      return TrimStr(line.substr(7));
    }
  }
  return {};
}

std::string ReadDeviceVendor(const std::string& device) {
  return TrimStr(ReadSysfsLine(device + "/vendor"));
}

// Driver name + edge temp + sclk clock + power from the device's hwmon chip.
void FillHwmonSensors(GpuInfo& info, const std::string& device) {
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
  info.driver = TrimStr(ReadSysfsLine(kBase + "/name"));
  const double kMilliDeg =
      GpuMonitor::ParseGpuNumber(ReadSysfsLine(kBase + "/temp1_input"));
  if (kMilliDeg >= 0) {
    info.temp_c = kMilliDeg / 1000.0;
  }
  const double kHertz =
      GpuMonitor::ParseGpuNumber(ReadSysfsLine(kBase + "/freq1_input"));
  if (kHertz >= 0) {
    info.clock_mhz = kHertz / 1000000.0;
  }
  // power1_average / power1_input are reported in microwatts (hwmon ABI).
  const double kPowerAverageUw =
      GpuMonitor::ParseGpuNumber(ReadSysfsLine(kBase + "/power1_average"));
  const double kPowerInputUw =
      GpuMonitor::ParseGpuNumber(ReadSysfsLine(kBase + "/power1_input"));
  const double kPowerUw =
      kPowerAverageUw >= 0 ? kPowerAverageUw : kPowerInputUw;
  if (kPowerUw >= 0) {
    info.power_w = kPowerUw / 1000000.0;
  }
}

bool TryReadAmd(const std::string& drm_root, const std::string& card,
                GpuInfo* info) {
  const std::string kDevice = drm_root + "/" + card + "/device";
  const double kUtil =
      GpuMonitor::ParseGpuNumber(ReadSysfsLine(kDevice + "/gpu_busy_percent"));
  if (kUtil < 0) {
    return false;
  }
  info->available = true;
  info->util_percent = std::clamp(kUtil, 0.0, 100.0);
  info->vram_percent = GpuMonitor::ParseGpuRatio(
      ReadSysfsLine(kDevice + "/mem_info_vram_used"),
      ReadSysfsLine(kDevice + "/mem_info_vram_total"));
  info->gtt_percent =
      GpuMonitor::ParseGpuRatio(ReadSysfsLine(kDevice + "/mem_info_gtt_used"),
                                ReadSysfsLine(kDevice + "/mem_info_gtt_total"));
  FillHwmonSensors(*info, kDevice);
  if (info->driver.empty()) {
    info->driver = ReadDeviceDriver(kDevice);
  }
  return true;
}

struct CardScan {
  bool has_nvidia = false;
  std::vector<std::string> intel_cards;
};

CardScan ScanCards(const std::string& drm_root,
                   const std::vector<std::string>& cards) {
  CardScan scan;
  for (const std::string& card : cards) {
    std::string card_dir = drm_root;
    card_dir += '/';
    card_dir += card;
    const std::string kDevice = card_dir + "/device";
    const std::string kDriver = LowerStr(ReadDeviceDriver(kDevice));
    const std::string kVendor = LowerStr(ReadDeviceVendor(kDevice));
    if (kVendor == "0x10de" || kDriver == "nvidia") {
      scan.has_nvidia = true;
    }
    if (kDriver == "i915" || kVendor == "0x8086") {
      scan.intel_cards.push_back(card_dir);
    }
  }
  return scan;
}

bool TryReadNvidia(bool has_nvidia, GpuMonitor::NvidiaProbe nvidia_probe,
                   GpuInfo* info) {
  if (!has_nvidia || nvidia_probe == nullptr) {
    return false;
  }
  const GpuInfo kProbe = nvidia_probe();
  if (!kProbe.available && kProbe.model.empty() && kProbe.driver.empty()) {
    return false;
  }
  *info = kProbe;
  info->driver = "nvidia";
  info->gtt_percent = -1;
  return true;
}

void FillIntelFreq(GpuInfo& info, const std::string& card_dir) {
  const std::array<std::string, 4> kIntelFreqPaths = {
      "/gt_cur_freq_mhz",
      "/gt_act_freq_mhz",
      "/gt/gt0/rps_cur_freq_mhz",
      "/gt/gt0/rps_act_freq_mhz",
  };
  for (const std::string& suffix : kIntelFreqPaths) {
    const double kFreq =
        GpuMonitor::ParseGpuNumber(ReadSysfsLine(card_dir + suffix));
    if (kFreq > 0) {
      info.clock_mhz = kFreq;
      return;
    }
  }
}

bool TryReadIntel(const std::vector<std::string>& intel_cards, GpuInfo* info) {
  for (const std::string& card_dir : intel_cards) {
    GpuInfo candidate;
    candidate.driver = "i915";
    FillHwmonSensors(candidate, card_dir + "/device");
    FillIntelFreq(candidate, card_dir);
    candidate.available = candidate.clock_mhz > 0 || candidate.power_w >= 0 ||
                          candidate.temp_c >= 0;
    if (!candidate.available) {
      continue;
    }
    if (candidate.driver.empty()) {
      candidate.driver = "i915";
    }
    *info = std::move(candidate);
    return true;
  }
  return false;
}

}  // namespace

double GpuMonitor::ParseGpuNumber(const std::string& content) {
  std::istringstream stream(content);
  double value = 0;
  if (!(stream >> value)) {
    return -1;  // absent or garbage sysfs content = n/a
  }
  return value;
}

std::string GpuMonitor::ParseNvidiaProcModel(const std::string& content) {
  std::istringstream stream(content);
  std::string line;
  while (std::getline(stream, line)) {
    if (line.starts_with("Model:")) {
      const std::string kModel = TrimStr(line.substr(6));
      if (!kModel.empty()) {
        return kModel;
      }
    }
  }
  return {};
}

double GpuMonitor::ParseGpuRatio(const std::string& used,
                                 const std::string& total) {
  const double kUsed = ParseGpuNumber(used);
  const double kTotal = ParseGpuNumber(total);
  if (kUsed < 0 || kTotal <= 0) {
    return -1;
  }
  return std::clamp(100.0 * kUsed / kTotal, 0.0, 100.0);
}

GpuInfo GpuMonitor::MapNvidiaReading(const NvidiaReading& reading) {
  GpuInfo info;
  info.driver = "nvidia";
  info.model = reading.model;
  info.gtt_percent = -1;

  if (reading.util_percent >= 0) {
    info.util_percent = std::clamp(reading.util_percent, 0.0, 100.0);
  } else {
    info.util_percent = -1;
  }

  if (reading.vram_total_bytes > 0) {
    if (reading.vram_used_bytes >= reading.vram_total_bytes) {
      info.vram_percent = 100.0;
    } else {
      const double kPercent = 100.0 *
                              static_cast<double>(reading.vram_used_bytes) /
                              static_cast<double>(reading.vram_total_bytes);
      info.vram_percent = std::clamp(kPercent, 0.0, 100.0);
    }
  } else {
    info.vram_percent = -1;
  }

  if (reading.temp_c >= 0) {
    info.temp_c = reading.temp_c;
  } else {
    info.temp_c = -1;
  }

  if (reading.clock_mhz > 0) {
    info.clock_mhz = reading.clock_mhz;
  } else {
    info.clock_mhz = -1;
  }

  if (reading.power_mw >= 0) {
    info.power_w = reading.power_mw / 1000.0;
  } else {
    info.power_w = -1;
  }

  info.available = info.util_percent >= 0 || info.vram_percent >= 0 ||
                   info.temp_c >= 0 || info.clock_mhz > 0 || info.power_w >= 0;
  return info;
}

GpuInfo GpuMonitor::GetGpuInfoFrom(const std::string& drm_root,
                                   NvidiaProbe nvidia_probe) {
  const std::vector<std::string> kCards = ListCards(drm_root);

  for (const std::string& card : kCards) {
    GpuInfo info;
    if (TryReadAmd(drm_root, card, &info)) {
      return info;
    }
  }

  const CardScan kScan = ScanCards(drm_root, kCards);

  GpuInfo nvidia_info;
  if (TryReadNvidia(kScan.has_nvidia, nvidia_probe, &nvidia_info)) {
    return nvidia_info;
  }

  GpuInfo intel_info;
  if (TryReadIntel(kScan.intel_cards, &intel_info)) {
    return intel_info;
  }

  return GpuInfo{};
}

GpuInfo GpuMonitor::GetGpuInfo() {
  return GetGpuInfoFrom("/sys/class/drm", ProbeNvidiaNvml);
}

}  // namespace tauriel
