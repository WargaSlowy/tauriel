#ifndef TAURIEL_SYSTEM_INF0_HPP
#define TAURIEL_SYSTEM_INF0_HPP

#include <cstdint>
#include <string>

namespace tauriel {

struct Usage {
  double percent;
  std::string detail;
};

class SystemInfo {
public:
  SystemInfo() = default;
  ~SystemInfo() = default;
  SystemInfo(const SystemInfo &) = delete;
  SystemInfo &operator=(const SystemInfo &) = delete;
  SystemInfo(SystemInfo &&) = delete;
  SystemInfo &operator=(SystemInfo &&) = delete;
  Usage GetCpuUsage();
  Usage GetMemoryUsage();
  Usage GetDiskUsage(const std::string &path = "/");

private:
  struct CpuJiffies {
    std::uint64_t total;
    std::uint64_t idle;
  };

  CpuJiffies previous_{0, 0};
};

} // namespace tauriel

#endif // !TAURIEL_SYSTEM_INF0_HPP
