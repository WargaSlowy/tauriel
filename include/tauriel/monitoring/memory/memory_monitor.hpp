#ifndef TAURIEL_MONITORING_MEMORY_MEMORY_MONITOR_HPP
#define TAURIEL_MONITORING_MEMORY_MEMORY_MONITOR_HPP

namespace tauriel {

struct MemoryUsage {
  double used_percent = 0;
  double cached_percent = 0;
  double free_percent = 0;
  double buffers_percent = 0;
  double swap_percent = 0;
  double total_gb = 0;
};

// Stateless /proc/meminfo reader.
class MemoryMonitor {
 public:
  static MemoryUsage GetMemoryUsage();
};

}  // namespace tauriel

#endif  // TAURIEL_MONITORING_MEMORY_MEMORY_MONITOR_HPP
