#ifndef TAURIEL_CORE_HOST_INFO_HPP
#define TAURIEL_CORE_HOST_INFO_HPP

#include <string>

namespace tauriel {

// Host identity readers that do not belong to a specific metric domain.
class HostInfo {
 public:
  static std::string GetUptime();
  static std::string GetKernel();
  // User's shell from $SHELL env var, basename only (e.g. "bash", "zsh").
  // Returns "n/a" when unset or unreadable.
  static std::string GetShell();
};

}  // namespace tauriel

#endif  // TAURIEL_CORE_HOST_INFO_HPP
