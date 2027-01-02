#ifndef TAURIEL_APPLICATIONS_PACKAGE_MANAGER_HPP
#define TAURIEL_APPLICATIONS_PACKAGE_MANAGER_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace tauriel {

struct DistroInfo {
  std::string id;
  std::string id_like;
  std::string pretty_name;
  std::string package_tool;  // "pacman" | "dpkg" | "rpm" | ""
};

struct PackageInfo {
  std::string name;
  std::string version;
};

struct PackageDetail {
  std::string name;
  std::string version;
  std::string description;
  std::string architecture;
  std::string installed_size;
  std::string install_date;
  std::string license;
};

struct PackageUpdate {
  std::string name;
  std::string installed_version;
  std::string available_version;
};

struct PackageCommand {
  std::string program;
  std::vector<std::string> args;
};

enum class UpdateCheckOutcome : std::uint8_t {
  kFailed,
  kNoUpdates,
  kUpdatesAvailable,
  kSucceeded,
};

class PackageManager {
 public:
  // Distro/package-manager detection: pure, no I/O.
  static DistroInfo ParseOsRelease(const std::string& content);
  static std::string_view SelectPackageManager(std::string_view id,
                                               std::string_view id_like);
  // Distro info from /etc/os-release with package_tool filled in.
  // TAURIEL_OS_RELEASE_PATH overrides the file path for tests.
  static DistroInfo GetDistro();
  // All installed packages via the distro's package tool; cached until an
  // uninstall invalidates it, empty when the tool is unknown or the query
  // fails.
  static std::vector<PackageInfo> GetInstalledPackages();
  // Detail for a single installed package: description, size, date, etc.
  // Returns all-empty fields when the tool is unknown or the package is not
  // found; never fabricates values.
  static PackageDetail GetPackageDetail(const std::string& name);
  // Pure tool -> command mapping ("pacman -Rns --noconfirm", ...), "" for
  // an unknown tool.
  static std::string_view UninstallCommandPrefix(std::string_view tool);
  // The exact line UninstallPackage would run, pkexec included when not
  // root; "" when the name is invalid or the tool unknown. The confirm box
  // shows this so display and execution cannot drift apart.
  static std::string UninstallCommandLine(const std::string& name);
  // Uninstall via the distro's native CLI. "" = success, otherwise the
  // command's output; the package cache is invalidated after any executed
  // attempt since even a failed one may have changed disk. Never runs an
  // unvalidated name through the shell.
  static std::string UninstallPackage(const std::string& name);
  // Update backend for the distro's family ("pacman" | "apt" | "dnf" |
  // "zypper" | "apk" | ""), never a cross-family guess.
  static std::string_view SelectUpdateTool(std::string_view id,
                                           std::string_view id_like);
  static std::string_view GetUpdateTool();
  // Update check argv, no shell; empty program when unsupported. Pacman
  // checks against a fresh temporary sync database via checkupdates. Tools
  // that can refresh metadata into a user cache use cache_dir when non-empty.
  static PackageCommand UpdateCheckCommand(std::string_view tool,
                                           std::string_view cache_dir = {});
  // Metadata refresh step to run before the check, when the tool needs one
  // (apt). Empty program means the check command refreshes by itself.
  static PackageCommand UpdateRefreshCommand(std::string_view tool,
                                             std::string_view cache_dir = {});
  // Fallback check command for tools whose preferred metadata refresh can
  // fail without root (pacman -Qu uses the local sync DB).
  static PackageCommand UpdateCheckFallbackCommand(std::string_view tool);
  // Whether a check result should retry with UpdateCheckFallbackCommand.
  static bool ShouldFallbackUpdateCheck(std::string_view tool, int exit_code,
                                        bool normal_exit, bool failed_to_start);
  // Parse the detected tool's check output into upgradable packages.
  static std::vector<PackageUpdate> ParseUpdates(std::string_view tool,
                                                 const std::string& output);
  // Upgrade command for selected names, pkexec-prefixed when not root. Empty
  // program when the tool is unsupported or a name is invalid.
  static PackageCommand UpdatePackagesCommand(
      std::string_view tool, const std::vector<std::string>& names);
  // Human-readable argv line for display/confirmation, "" when empty.
  static std::string CommandLine(const PackageCommand& command);
  // Map a check command's exit status to its UI outcome. kUpdatesAvailable
  // requires parsed rows; kSucceeded covers tools whose exit 0 means either
  // updates or none so an empty parse may mean up to date. local_db selects
  // pacman -Qu's 0/1 exit convention.
  static UpdateCheckOutcome ClassifyUpdateCheck(std::string_view tool,
                                                int exit_code, bool normal_exit,
                                                bool local_db = false);
  // Drop the installed-package cache after an executed update attempt.
  static void InvalidateInstalledPackages();
};

}  // namespace tauriel

#endif  // TAURIEL_APPLICATIONS_PACKAGE_MANAGER_HPP