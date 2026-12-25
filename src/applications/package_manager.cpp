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
  return "";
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
  std::ifstream os_release("/etc/os-release");
  std::ostringstream buffer;
  buffer << os_release.rdbuf();
  DistroInfo distro = ParseOsRelease(buffer.str());
  distro.package_tool = SelectPackageManager(distro.id, distro.id_like);
  return distro;
}

namespace {

// Installed-package cache. Invalidated by every executed uninstall attempt
// so the list can never show a package an attempt already removed.
std::vector<PackageInfo> g_installed_packages;
bool g_installed_loaded = false;

// Strict union of the pacman/dpkg/rpm naming rules, first char alnum: this
// is what keeps a package name safe to concatenate into a shell command
// (and blocks a leading dash from becoming an option).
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
