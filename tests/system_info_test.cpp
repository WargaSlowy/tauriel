// Assert-based tests for SystemInfo pure readers. No framework: a CHECK
// failure prints file:line and returns 1; NDEBUG must not disable checks.
#include <cstdio>
#include <string>

#include "system_info.hpp"

#define CHECK(cond)                                          \
  do {                                                       \
    if (!(cond)) {                                           \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__,     \
                   __LINE__, #cond);                         \
      return 1;                                              \
    }                                                        \
  } while (0)

namespace {

using tauriel::DistroInfo;
using tauriel::SystemInfo;

int TestPackageManagerSelection() {
  CHECK(SystemInfo::SelectPackageManager("endeavouros", "arch") == "pacman");
  CHECK(SystemInfo::SelectPackageManager("manjaro", "") == "pacman");
  CHECK(SystemInfo::SelectPackageManager("ubuntu", "debian") == "dpkg");
  CHECK(SystemInfo::SelectPackageManager("linuxmint", "ubuntu debian") ==
        "dpkg");
  CHECK(SystemInfo::SelectPackageManager("fedora", "") == "rpm");
  CHECK(SystemInfo::SelectPackageManager("opensuse-leap", "suse opensuse") ==
        "rpm");
  CHECK(SystemInfo::SelectPackageManager("gentoo", "") == "");
  CHECK(SystemInfo::SelectPackageManager("", "") == "");
  return 0;
}

int TestParseOsRelease() {
  const DistroInfo d = SystemInfo::ParseOsRelease(
      "NAME=\"EndeavourOS\"\nID=endeavouros\nID_LIKE=arch\n"
      "PRETTY_NAME=\"EndeavourOS\"\n");
  CHECK(d.id == "endeavouros");
  CHECK(d.id_like == "arch");
  CHECK(d.pretty_name == "EndeavourOS");
  CHECK(d.package_tool.empty());
  return 0;
}

int TestInstalledPackages() {
  const DistroInfo distro = SystemInfo::GetDistro();
  CHECK(!distro.package_tool.empty());  // running on EndeavourOS
  CHECK(!distro.pretty_name.empty());

  const std::vector<tauriel::PackageInfo> pkgs =
      SystemInfo::GetInstalledPackages();
  CHECK(!pkgs.empty());
  CHECK(pkgs.size() > 100);
  for (const auto& p : pkgs) {
    CHECK(!p.name.empty());
    CHECK(!p.version.empty());
  }
  // Second call must hit the static cache, not re-run the query.
  CHECK(SystemInfo::GetInstalledPackages().size() == pkgs.size());
  return 0;
}

}  // namespace

int main() {
  if (const int kRc = TestPackageManagerSelection()) {
    return kRc;
  }
  if (const int kRc = TestParseOsRelease()) {
    return kRc;
  }
  if (const int kRc = TestInstalledPackages()) {
    return kRc;
  }
  return 0;
}
