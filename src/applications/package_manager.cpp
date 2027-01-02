#include "tauriel/applications/package_manager.hpp"

#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "tauriel/core/text_utils.hpp"

namespace tauriel {

DistroInfo PackageManager::ParseOsRelease(const std::string& content) {
  DistroInfo distro;
  std::istringstream stream(content);
  std::string line;
  while (std::getline(stream, line)) {
    const auto kEq = line.find('=');
    if (kEq == std::string::npos) {
      continue;
    }
    const std::string kKey = line.substr(0, kEq);
    std::string value = line.substr(kEq + 1);
    // os-release values are optionally double-quoted.
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
      value = value.substr(1, value.size() - 2);
    }
    if (kKey == "ID") {
      distro.id = value;
    } else if (kKey == "ID_LIKE") {
      distro.id_like = value;
    } else if (kKey == "PRETTY_NAME") {
      distro.pretty_name = value;
    }
  }
  return distro;
}

std::string_view PackageManager::SelectPackageManager(
    std::string_view id, std::string_view id_like) {
  const std::vector<std::string> kLike = Tokenize(id_like);
  // Order matters: derivatives are matched against ID_LIKE before the next
  // family, so "ubuntu debian" hits dpkg even though it also mentions
  // nothing arch-like.
  if (id == "arch" || id == "endeavouros" || id == "manjaro" || id == "artix" ||
      Contains(kLike, "arch")) {
    return "pacman";
  }
  if (id == "debian" || id == "ubuntu" || id == "linuxmint" || id == "pop" ||
      Contains(kLike, "debian") || Contains(kLike, "ubuntu")) {
    return "dpkg";
  }
  if (id.starts_with("opensuse") || id == "fedora" || id == "rhel" ||
      Contains(kLike, "fedora") || Contains(kLike, "rhel") ||
      Contains(kLike, "suse")) {
    return "rpm";
  }
  if (id == "alpine" || id == "postmarketos" || Contains(kLike, "alpine")) {
    return "apk";
  }
  return "";
}

namespace {

// Installed-package cache. Invalidated by every executed uninstall/update
// attempt so the list can never show a package already changed on disk.
std::vector<PackageInfo> g_installed_packages;
bool g_installed_loaded = false;

// Strict union of the pacman/dpkg/rpm/apk naming rules, first char alnum:
// this keeps a package name safe to pass as an argv item and blocks a
// leading dash from becoming an option.
bool ValidPackageName(const std::string& name) {
  if (name.empty() || std::isalnum(static_cast<unsigned char>(name[0])) == 0) {
    return false;
  }
  return std::ranges::all_of(name, [](char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '@' ||
           c == '.' || c == '_' || c == '+' || c == '-';
  });
}

}  // namespace

std::string_view PackageManager::SelectUpdateTool(std::string_view id,
                                                  std::string_view id_like) {
  const std::vector<std::string> kLike = Tokenize(id_like);
  if (id == "arch" || id == "endeavouros" || id == "manjaro" || id == "artix" ||
      Contains(kLike, "arch")) {
    return "pacman";
  }
  if (id == "debian" || id == "ubuntu" || id == "linuxmint" || id == "pop" ||
      Contains(kLike, "debian") || Contains(kLike, "ubuntu")) {
    return "apt";
  }
  if (id.starts_with("opensuse") || Contains(kLike, "suse")) {
    return "zypper";
  }
  if (id == "fedora" || id == "rhel" || id == "centos" ||
      Contains(kLike, "fedora") || Contains(kLike, "rhel")) {
    return "dnf";
  }
  if (id == "alpine" || id == "postmarketos" || Contains(kLike, "alpine")) {
    return "apk";
  }
  return "";
}

std::string_view PackageManager::GetUpdateTool() {
  const DistroInfo kDistro = GetDistro();
  return SelectUpdateTool(kDistro.id, kDistro.id_like);
}

PackageCommand PackageManager::UpdateCheckCommand(std::string_view tool,
                                                  std::string_view cache_dir) {
  if (tool == "pacman") {
    // pacman -Qu only sees the local sync DB, which can be stale until
    // pacman -Sy. checkupdates refreshes a temporary DB without root.
    return {.program = "checkupdates", .args = {"--nocolor"}};
  }
  if (tool == "apt") {
    std::vector<std::string> args;
    if (!cache_dir.empty()) {
      const std::string kCache{cache_dir};
      args.emplace_back("-o");
      args.emplace_back("Dir::State::lists=" + kCache + "/lists/");
      args.emplace_back("-o");
      args.emplace_back("Dir::Cache=" + kCache + "/cache/");
    }
    args.insert(args.end(), {"list", "--upgradable"});
    return {.program = "apt", .args = std::move(args)};
  }
  if (tool == "dnf") {
    return {.program = "dnf", .args = {"-q", "--refresh", "check-update"}};
  }
  if (tool == "zypper") {
    std::vector<std::string> args = {"--non-interactive"};
    if (!cache_dir.empty()) {
      args.emplace_back("--cache-dir");
      args.emplace_back(cache_dir);
    } else {
      args.emplace_back("--no-refresh");
    }
    args.emplace_back("list-updates");
    return {.program = "zypper", .args = std::move(args)};
  }
  if (tool == "apk") {
    std::vector<std::string> args;
    if (!cache_dir.empty()) {
      args.emplace_back("--cache-dir");
      args.emplace_back(cache_dir);
    }
    args.insert(args.end(), {"version", "-l", "<"});
    return {.program = "apk", .args = std::move(args)};
  }
  return {};
}

PackageCommand PackageManager::UpdateRefreshCommand(
    std::string_view tool, std::string_view cache_dir) {
  if (tool != "apt") {
    return {};
  }
  std::vector<std::string> args;
  if (!cache_dir.empty()) {
    const std::string kCache{cache_dir};
    args.emplace_back("-o");
    args.emplace_back("Dir::State::lists=" + kCache + "/lists/");
    args.emplace_back("-o");
    args.emplace_back("Dir::Cache=" + kCache + "/cache/");
  }
  args.emplace_back("update");
  return {.program = "apt-get", .args = std::move(args)};
}

PackageCommand PackageManager::UpdateCheckFallbackCommand(
    std::string_view tool) {
  if (tool == "pacman") {
    return {.program = "pacman", .args = {"-Qu"}};
  }
  return {};
}

bool PackageManager::ShouldFallbackUpdateCheck(std::string_view tool,
                                               int exit_code, bool normal_exit,
                                               bool failed_to_start) {
  if (tool != "pacman") {
    return false;
  }
  if (failed_to_start) {
    return true;
  }
  return normal_exit && exit_code == 1;
}

namespace {

// Parse apt list --upgradable lines, e.g.
// "bash/noble-updates 5.2 amd64 [upgradable from: 5.1]".
bool ParseAptUpdate(const std::string& line, PackageUpdate& update) {
  std::istringstream ss(line);
  std::string first;
  std::string available;
  std::string arch;
  if (!(ss >> first >> available >> arch)) {
    return false;
  }
  const std::string kMarker = "[upgradable from:";
  const auto kMarkerPos = line.find(kMarker);
  if (kMarkerPos == std::string::npos) {
    return false;
  }
  const auto kNameEnd = first.find_first_of(":/");
  const std::string kName = first.substr(0, kNameEnd);
  if (kName.empty()) {
    return false;
  }
  const std::size_t kStart = kMarkerPos + kMarker.size();
  const std::size_t kEnd = line.find(']', kStart);
  if (kEnd == std::string::npos) {
    return false;
  }
  update = {
      .name = kName,
      .installed_version = TrimStr(line.substr(kStart, kEnd - kStart)),
      .available_version = available,
  };
  return true;
}

// Parse dnf -q check-update lines: "name.arch version repo".
bool ParseDnfUpdate(const std::string& line, PackageUpdate& update) {
  const std::vector<std::string> kTokens = Tokenize(line);
  if (kTokens.size() != 3) {
    return false;
  }
  const std::string& full_name = kTokens[0];
  const auto kDot = full_name.rfind('.');
  if (kDot == std::string::npos || kDot == 0) {
    return false;
  }
  update = {
      .name = full_name.substr(0, kDot),
      .installed_version = "",
      .available_version = kTokens[1],
  };
  return true;
}

// Parse zypper list-updates pipe-separated rows.
bool ParseZypperUpdate(const std::string& line, PackageUpdate& update) {
  if (line.empty() || line[0] == 'S' || line[0] == '-') {
    return false;
  }
  std::vector<std::string> columns;
  std::size_t start = 0;
  while (true) {
    const auto kPipe = line.find('|', start);
    if (kPipe == std::string::npos) {
      columns.push_back(TrimStr(line.substr(start)));
      break;
    }
    columns.push_back(TrimStr(line.substr(start, kPipe - start)));
    start = kPipe + 1;
  }
  if (columns.size() != 6 || columns[2].empty()) {
    return false;
  }
  update = {
      .name = columns[2],
      .installed_version = columns[3],
      .available_version = columns[4],
  };
  return true;
}

// Split "name-1.2-r0" at the last '-' before a digit, so names that carry
// their own version-like suffix still split correctly ("gcc-13-13.2.1-r0").
bool SplitApkNameVersion(const std::string& token, std::string& name,
                         std::string& version) {
  for (std::size_t i = token.size(); i > 2; --i) {
    const std::size_t kPos = i - 2;
    if (token[kPos] == '-' &&
        std::isdigit(static_cast<unsigned char>(token[kPos + 1])) != 0) {
      name = token.substr(0, kPos);
      version = token.substr(kPos + 1);
      return !name.empty();
    }
  }
  return false;
}

// Parse apk version -l '<' rows: "name-ver < available [repo_tag]". The
// table header ("Installed: Available:") does not have "<" as token 2.
bool ParseApkUpdate(const std::string& line, PackageUpdate& update) {
  const std::vector<std::string> kTokens = Tokenize(line);
  if (kTokens.size() < 3 || kTokens[1] != "<") {
    return false;
  }
  std::string name;
  std::string installed;
  if (!SplitApkNameVersion(kTokens[0], name, installed)) {
    return false;
  }
  update = {
      .name = name,
      .installed_version = installed,
      .available_version = kTokens[2],
  };
  return true;
}

}  // namespace

std::vector<PackageUpdate> PackageManager::ParseUpdates(
    std::string_view tool, const std::string& output) {
  std::vector<PackageUpdate> updates;
  std::istringstream stream(output);
  std::string line;
  while (std::getline(stream, line)) {
    line = TrimStr(line);
    if (line.empty()) {
      continue;
    }
    PackageUpdate update;
    bool ok = false;
    if (tool == "pacman") {
      // "name installed -> available" with an optional "[ignored]" suffix.
      const std::vector<std::string> kTokens = Tokenize(line);
      const bool kIgnoredSuffix =
          kTokens.size() == 5 && kTokens[4] == "[ignored]";
      if ((kTokens.size() == 4 || kIgnoredSuffix) && kTokens[2] == "->") {
        update = {
            .name = kTokens[0],
            .installed_version = kTokens[1],
            .available_version = kTokens[3],
        };
        ok = true;
      }
    } else if (tool == "apt") {
      ok = ParseAptUpdate(line, update);
    } else if (tool == "dnf") {
      ok = ParseDnfUpdate(line, update);
    } else if (tool == "zypper") {
      ok = ParseZypperUpdate(line, update);
    } else if (tool == "apk") {
      ok = ParseApkUpdate(line, update);
    }
    if (ok) {
      updates.push_back(std::move(update));
    }
  }
  return updates;
}

PackageCommand PackageManager::UpdatePackagesCommand(
    std::string_view tool, const std::vector<std::string>& names) {
  if (names.empty() || !std::ranges::all_of(names, [](const std::string& name) {
        return ValidPackageName(name);
      })) {
    return {};
  }
  std::string program;
  std::vector<std::string> args;
  if (tool == "pacman") {
    program = "pacman";
    // Refresh the sync DB before installing selected packages so the local
    // DB is not stale relative to the fresh check.
    args = {"-Sy", "--noconfirm"};
  } else if (tool == "apt") {
    program = "apt-get";
    args = {"install", "--only-upgrade", "-y"};
  } else if (tool == "dnf") {
    program = "dnf";
    args = {"upgrade", "-y"};
  } else if (tool == "zypper") {
    program = "zypper";
    args = {"--non-interactive", "update"};
  } else if (tool == "apk") {
    program = "apk";
    args = {"upgrade"};
  } else {
    return {};
  }
  args.insert(args.end(), names.begin(), names.end());
  if (geteuid() != 0) {
    std::vector<std::string> elevated;
    elevated.reserve(args.size() + 1);
    elevated.push_back(program);
    elevated.insert(elevated.end(), args.begin(), args.end());
    return {.program = "pkexec", .args = std::move(elevated)};
  }
  return {.program = std::move(program), .args = std::move(args)};
}

std::string PackageManager::CommandLine(const PackageCommand& command) {
  if (command.program.empty()) {
    return "";
  }
  std::string line = command.program;
  for (const std::string& arg : command.args) {
    line += " " + arg;
  }
  return line;
}

UpdateCheckOutcome PackageManager::ClassifyUpdateCheck(std::string_view tool,
                                                       int exit_code,
                                                       bool normal_exit,
                                                       bool local_db) {
  if (!normal_exit) {
    return UpdateCheckOutcome::kFailed;
  }
  if (tool == "pacman") {
    if (local_db) {
      // pacman -Qu: 0 = updates, 1 = no updates, anything else = failure.
      if (exit_code == 0) {
        return UpdateCheckOutcome::kUpdatesAvailable;
      }
      if (exit_code == 1) {
        return UpdateCheckOutcome::kNoUpdates;
      }
      return UpdateCheckOutcome::kFailed;
    }
    // checkupdates: 0 = updates, 2 = up to date, 1 = sync/error failure.
    if (exit_code == 0) {
      return UpdateCheckOutcome::kUpdatesAvailable;
    }
    if (exit_code == 2) {
      return UpdateCheckOutcome::kNoUpdates;
    }
    return UpdateCheckOutcome::kFailed;
  }
  if (tool == "dnf") {
    // dnf check-update: 100 = updates, 0 = up to date, 1 = error.
    if (exit_code == 100) {
      return UpdateCheckOutcome::kUpdatesAvailable;
    }
    if (exit_code == 0) {
      return UpdateCheckOutcome::kNoUpdates;
    }
    return UpdateCheckOutcome::kFailed;
  }
  if (tool == "apt" || tool == "zypper" || tool == "apk") {
    return exit_code == 0 ? UpdateCheckOutcome::kSucceeded
                          : UpdateCheckOutcome::kFailed;
  }
  return UpdateCheckOutcome::kFailed;
}

void PackageManager::InvalidateInstalledPackages() {
  g_installed_loaded = false;
}

// Query command for each tool. Single quotes keep the shell from expanding
// the format strings.
std::string_view PackageQueryCommand(std::string_view tool) {
  if (tool == "pacman") {
    return "pacman -Q";
  }
  if (tool == "dpkg") {
    return "dpkg-query -W -f='${Package}\\t${Version}\\n'";
  }
  if (tool == "rpm") {
    return "rpm -qa --qf '%{NAME}\\t%{VERSION}-%{RELEASE}\\n'";
  }
  return {};
}

std::vector<PackageInfo> QueryInstalledPackages(const std::string& tool) {
  const std::string kCommand{PackageQueryCommand(tool)};
  if (kCommand.empty()) {
    return {};
  }
  // Command is a fixed string from PackageQueryCommand; no input reaches
  // the shell.
  FILE* pipe = popen(  // NOLINT(bugprone-command-processor,cert-env33-c)
      kCommand.c_str(), "r");
  if (pipe == nullptr) {
    return {};
  }
  std::vector<PackageInfo> packages;
  std::array<char, 4096> line{};
  while (std::fgets(line.data(), line.size(), pipe) != nullptr) {
    std::string text(line.data());
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) {
      text.pop_back();
    }
    // pacman separates with a space, dpkg/rpm with a tab.
    const auto kSep = text.find_first_of(" \t");
    if (kSep == std::string::npos || kSep == 0) {
      continue;
    }
    packages.push_back(PackageInfo{
        .name = text.substr(0, kSep),
        .version = text.substr(kSep + 1),
    });
  }
  pclose(pipe);
  return packages;
}

DistroInfo PackageManager::GetDistro() {
  const char* const kOverride = std::getenv("TAURIEL_OS_RELEASE_PATH");
  const std::string kPath = kOverride != nullptr && kOverride[0] != '\0'
                                ? std::string{kOverride}
                                : std::string{"/etc/os-release"};
  std::ifstream os_release(kPath);
  std::ostringstream buffer;
  buffer << os_release.rdbuf();
  DistroInfo distro = ParseOsRelease(buffer.str());
  distro.package_tool = SelectPackageManager(distro.id, distro.id_like);
  return distro;
}

std::vector<PackageInfo> PackageManager::GetInstalledPackages() {
  if (!g_installed_loaded) {
    g_installed_packages = QueryInstalledPackages(GetDistro().package_tool);
    g_installed_loaded = true;
  }
  return g_installed_packages;
}

namespace {

// Fixed query command per package manager; no user input reaches the shell.
std::string_view PackageDetailCommand(std::string_view tool) {
  if (tool == "pacman") {
    return "pacman -Qi ";
  }
  if (tool == "dpkg") {
    return "dpkg -s ";
  }
  if (tool == "rpm") {
    return "rpm -qi ";
  }
  return {};
}

// Apply one "Key: Value" line to detail.
void ApplyPackageLine(const std::string& key, const std::string& value,
                      PackageDetail& detail) {
  // Simple 1:1 field mappings.
  if (key == "architecture") {
    detail.architecture = value;
    return;
  }
  if (key == "installed size" || key == "installed-size" || key == "size") {
    detail.installed_size = value;
    return;
  }
  if (key == "install date") {
    detail.install_date = value;
    return;
  }
  if (key == "licenses" || key == "license") {
    detail.license = value;
    return;
  }

  // Name: pacman=Name, dpkg=Package, rpm=Name (first wins).
  if (key == "name" || key == "package") {
    if (detail.name.empty()) {
      detail.name = value;
    }
    return;
  }
  // Version: first wins; rpm appends Release.
  if (key == "version") {
    if (detail.version.empty()) {
      detail.version = value;
    }
    return;
  }
  if (key == "release" && !detail.version.empty() &&
      detail.version.find(value) == std::string::npos) {
    detail.version += "-" + value;  // rpm: Version-Release
    return;
  }
  // Description: pacman=Description, dpkg=Description, rpm=Summary.
  if (key == "description" ||
      (key == "summary" && detail.description.empty())) {
    detail.description = value;
  }
}

// Parse "Key: Value" output into PackageDetail, mapping known keys.
PackageDetail ParsePackageDetail(const std::string& output) {
  PackageDetail detail;
  std::istringstream ss(output);
  std::string line;
  while (std::getline(ss, line)) {
    const auto kColon = line.find(':');
    if (kColon == std::string::npos || kColon == 0) {
      continue;
    }
    ApplyPackageLine(LowerStr(TrimStr(line.substr(0, kColon))),
                     TrimStr(line.substr(kColon + 1)), detail);
  }
  return detail;
}

}  // namespace

PackageDetail PackageManager::GetPackageDetail(const std::string& name) {
  if (!ValidPackageName(name)) {
    return {};
  }
  const tauriel::DistroInfo kDistro = GetDistro();
  const std::string kCommand =
      std::string(PackageDetailCommand(kDistro.package_tool)) + name;
  if (kCommand.empty()) {
    return {};
  }
  FILE* pipe = popen(  // NOLINT(bugprone-command-processor,cert-env33-c)
      kCommand.c_str(), "r");
  if (pipe == nullptr) {
    return {};
  }
  std::ostringstream buffer;
  std::array<char, 4096> line{};
  while (std::fgets(line.data(), line.size(), pipe) != nullptr) {
    buffer << line.data();
  }
  pclose(pipe);
  return ParsePackageDetail(buffer.str());
}

std::string_view PackageManager::UninstallCommandPrefix(std::string_view tool) {
  if (tool == "pacman") {
    return "pacman -Rns --noconfirm";
  }
  if (tool == "dpkg") {
    return "apt-get remove -y";
  }
  if (tool == "rpm") {
    return "rpm -e";
  }
  if (tool == "apk") {
    return "apk del";
  }
  return {};
}

namespace {

// The line the shell gets, pkexec in front when we are not root so a
// normal user gets the polkit password prompt instead of EPERM.
std::string BuildUninstallCommand(std::string_view prefix,
                                  const std::string& name) {
  return (geteuid() == 0 ? std::string{} : std::string{"pkexec "}) +
         std::string{prefix} + " " + name;
}

}  // namespace

std::string PackageManager::UninstallCommandLine(const std::string& name) {
  if (!ValidPackageName(name)) {
    return {};
  }
  const std::string_view kPrefix =
      UninstallCommandPrefix(GetDistro().package_tool);
  if (kPrefix.empty()) {
    return {};
  }
  return BuildUninstallCommand(kPrefix, name);
}

std::string PackageManager::UninstallPackage(const std::string& name) {
  // popen blocks the event loop while polkit prompts; async QProcess
  // is the upgrade path if users notice.
  if (!ValidPackageName(name)) {
    return "invalid package name";
  }
  const std::string_view kPrefix =
      UninstallCommandPrefix(GetDistro().package_tool);
  if (kPrefix.empty()) {
    return "unsupported package manager";
  }
  const std::string kCommand = BuildUninstallCommand(kPrefix, name) + " 2>&1";
  FILE* pipe = popen(  // NOLINT(bugprone-command-processor,cert-env33-c)
      kCommand.c_str(), "r");
  if (pipe == nullptr) {
    return "cannot run command";
  }
  std::ostringstream buffer;
  std::array<char, 4096> line{};
  while (std::fgets(line.data(), line.size(), pipe) != nullptr) {
    buffer << line.data();
  }
  const int kStatus = pclose(pipe);
  // Any attempt may have changed disk (pacman can exit non-zero after
  // removing), so the cache is stale either way; the next read re-queries.
  g_installed_loaded = false;
  std::string output = TrimStr(buffer.str());
  if (kStatus >= 0 && WIFEXITED(kStatus) && WEXITSTATUS(kStatus) == 0) {
    return "";
  }
  if (!output.empty()) {
    return output;
  }
  if (kStatus >= 0 && WIFEXITED(kStatus)) {
    return "uninstall failed (exit " + std::to_string(WEXITSTATUS(kStatus)) +
           ")";
  }
  return "uninstall failed";
}

}  // namespace tauriel