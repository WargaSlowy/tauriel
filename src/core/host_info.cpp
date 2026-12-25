#include "tauriel/core/host_info.hpp"

#include <sys/utsname.h>

#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>

namespace tauriel {

std::string HostInfo::GetUptime() {
  std::ifstream uptime("/proc/uptime");
  double seconds = 0;
  uptime >> seconds;

  const auto kTotal = static_cast<int64_t>(seconds);
  const int64_t kDays = kTotal / 86400;
  const int64_t kHours = (kTotal % 86400) / 3600;
  const int64_t kMinutes = (kTotal % 3600) / 60;

  std::ostringstream out;
  if (kDays > 0) {
    out << kDays << "d " << kHours << "h";
  } else if (kHours > 0) {
    out << kHours << "h " << kMinutes << "m";
  } else {
    out << kMinutes << "m";
  }
  return out.str();
}

std::string HostInfo::GetKernel() {
  struct utsname info{};
  if (uname(&info) != 0) {
    return {};
  }
  return info.release;
}

std::string HostInfo::GetShell() {
  const char* shell = std::getenv("SHELL");
  if (shell == nullptr || shell[0] == '\0') {
    return "n/a";
  }
  // Return basename only: "/usr/bin/bash" -> "bash"
  std::string_view path(shell);
  const auto kSlash = path.find_last_of('/');
  return std::string(kSlash != std::string_view::npos ? path.substr(kSlash + 1)
                                                      : path);
}

}  // namespace tauriel
