#include "tauriel/monitoring/memory/memory_monitor.hpp"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <sstream>
#include <string>

namespace tauriel {

namespace {
constexpr double kBytesPerGiB = 1024.0 * 1024.0 * 1024.0;
}  // namespace

MemoryUsage MemoryMonitor::GetMemoryUsage() {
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

}  // namespace tauriel
