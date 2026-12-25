#include "tauriel/applications/package_manager.hpp"

#include <gtest/gtest.h>

#include "test_helpers.hpp"

namespace {

using tauriel::DistroInfo;
using tauriel::PackageDetail;
using tauriel::PackageManager;
using tauriel_test::MakeTempRoot;
using tauriel_test::PathEnvGuard;
using tauriel_test::WriteTextFile;

TEST(SelectPackageManager, FamilyMapping) {
  struct Case {
    std::string id;
    std::string id_like;
    std::string_view want;
  };
  const std::vector<Case> kCases = {
      {.id = "arch", .id_like = "", .want = "pacman"},
      {.id = "endeavouros", .id_like = "arch", .want = "pacman"},
      {.id = "manjaro", .id_like = "", .want = "pacman"},
      {.id = "artix", .id_like = "arch", .want = "pacman"},
      {.id = "debian", .id_like = "", .want = "dpkg"},
      {.id = "ubuntu", .id_like = "debian", .want = "dpkg"},
      {.id = "linuxmint", .id_like = "ubuntu debian", .want = "dpkg"},
      {.id = "pop", .id_like = "ubuntu debian", .want = "dpkg"},
      {.id = "fedora", .id_like = "", .want = "rpm"},
      {.id = "rhel", .id_like = "fedora", .want = "rpm"},
      {.id = "centos", .id_like = "rhel fedora", .want = "rpm"},
      {.id = "opensuse-leap", .id_like = "suse opensuse", .want = "rpm"},
      {.id = "opensuse-tumbleweed", .id_like = "", .want = "rpm"},
      {.id = "gentoo", .id_like = "", .want = ""},
      {
          .id = "alpine",
          .id_like = "",
          .want = "",
      },  // apk unsupported: honest empty, not a guess
      {.id = "", .id_like = "", .want = ""},
  };
  for (const Case& c : kCases) {
    EXPECT_EQ(PackageManager::SelectPackageManager(c.id, c.id_like), c.want)
        << "id=" << c.id << " id_like=" << c.id_like;
  }
}

TEST(ParseOsRelease, QuotedValues) {
  const DistroInfo kD = PackageManager::ParseOsRelease(
      "NAME=\"EndeavourOS\"\nID=endeavouros\nID_LIKE=arch\n"
      "PRETTY_NAME=\"EndeavourOS\"\n");
  EXPECT_EQ(kD.id, "endeavouros");
  EXPECT_EQ(kD.id_like, "arch");
  EXPECT_EQ(kD.pretty_name, "EndeavourOS");
  EXPECT_TRUE(kD.package_tool.empty());
}

TEST(ParseOsRelease, UnquotedAndPartial) {
  const DistroInfo kD = PackageManager::ParseOsRelease(
      "ID=ubuntu\nPRETTY_NAME=Ubuntu 24.04 LTS\n");
  EXPECT_EQ(kD.id, "ubuntu");
  EXPECT_EQ(kD.pretty_name, "Ubuntu 24.04 LTS");
  EXPECT_TRUE(kD.id_like.empty());
}

TEST(ParseOsRelease, GarbageYieldsEmpty) {
  const DistroInfo kEmpty = PackageManager::ParseOsRelease("");
  EXPECT_TRUE(kEmpty.id.empty());
  EXPECT_TRUE(kEmpty.pretty_name.empty());
  const DistroInfo kNoise =
      PackageManager::ParseOsRelease("no equals\n# comment\n");
  EXPECT_TRUE(kNoise.id.empty());
  EXPECT_TRUE(kNoise.id_like.empty());
}

TEST(Distro, DetectsToolAndPackages) {
  const DistroInfo kDistro = PackageManager::GetDistro();
  EXPECT_FALSE(kDistro.package_tool.empty());  // running on a known distro
  EXPECT_FALSE(kDistro.pretty_name.empty());

  const std::vector<tauriel::PackageInfo> kPkgs =
      PackageManager::GetInstalledPackages();
  ASSERT_FALSE(kPkgs.empty());
  EXPECT_GT(kPkgs.size(), 100U);
  for (const tauriel::PackageInfo& p : kPkgs) {
    EXPECT_FALSE(p.name.empty());
    EXPECT_FALSE(p.version.empty());
  }
  // Second call must hit the static cache, not re-run the query.
  EXPECT_EQ(PackageManager::GetInstalledPackages().size(), kPkgs.size());
}

TEST(UninstallCommandPrefix, Mapping) {
  EXPECT_EQ(PackageManager::UninstallCommandPrefix("pacman"),
            "pacman -Rns --noconfirm");
  EXPECT_EQ(PackageManager::UninstallCommandPrefix("dpkg"),
            "apt-get remove -y");
  EXPECT_EQ(PackageManager::UninstallCommandPrefix("rpm"), "rpm -e");
  EXPECT_EQ(PackageManager::UninstallCommandPrefix("apk"), "");
  EXPECT_EQ(PackageManager::UninstallCommandPrefix(""), "");
}

TEST(UninstallPackage, RejectsBadNames) {
  EXPECT_EQ(PackageManager::UninstallPackage(""), "invalid package name");
  EXPECT_EQ(PackageManager::UninstallPackage("foo; echo tauriel"),
            "invalid package name");
  EXPECT_EQ(PackageManager::UninstallPackage("-Rns"), "invalid package name");
  EXPECT_EQ(PackageManager::UninstallPackage("name with space"),
            "invalid package name");
  EXPECT_EQ(PackageManager::UninstallCommandLine("foo; echo tauriel"), "");
}

TEST(UninstallCommandLine, ValidNameUsesDistroPrefix) {
  const tauriel::DistroInfo kDistro = PackageManager::GetDistro();
  const std::string_view kPrefix =
      PackageManager::UninstallCommandPrefix(kDistro.package_tool);
  ASSERT_FALSE(kPrefix.empty());
  const std::string kExpected =
      (geteuid() == 0 ? std::string{} : std::string{"pkexec "}) +
      std::string{kPrefix} + " tauriel-pkg";
  EXPECT_EQ(PackageManager::UninstallCommandLine("tauriel-pkg"), kExpected);
  EXPECT_TRUE(PackageManager::UninstallCommandLine("").empty());
  EXPECT_TRUE(PackageManager::UninstallCommandLine("bad name").empty());
}

TEST(PackageDetail, RejectsInjectedName) {
  const tauriel::PackageDetail kDetail =
      PackageManager::GetPackageDetail("foo; echo Name: injected");
  EXPECT_TRUE(kDetail.name.empty());  // guard held, nothing ran
}

TEST(PackageDetail, LiveParsesInstalledPackageAndMissing) {
  const std::vector<tauriel::PackageInfo> kPkgs =
      PackageManager::GetInstalledPackages();
  ASSERT_FALSE(kPkgs.empty());
  const std::string kName = kPkgs.front().name;
  const tauriel::PackageDetail kDetail =
      PackageManager::GetPackageDetail(kName);
  EXPECT_EQ(kDetail.name, kName);
  EXPECT_FALSE(kDetail.version.empty());
  EXPECT_FALSE(kDetail.description.empty());

  const tauriel::PackageDetail kMissing =
      PackageManager::GetPackageDetail("tauriel-no-such-package-xyz");
  EXPECT_TRUE(kMissing.name.empty());
  EXPECT_TRUE(kMissing.version.empty());
  EXPECT_TRUE(kMissing.description.empty());
}

TEST(UninstallPackage, CommandOutcomePropagates) {
  // PATH stubs: the real package manager never runs, at any euid, no
  // polkit popup. Needs Distro.* to have primed the cache with the real
  // list first: the failure assert below only has teeth against a
  // non-empty cache.
  PathEnvGuard path_guard;
  const std::string kRoot = MakeTempRoot();
  ASSERT_FALSE(kRoot.empty());
  const std::string kBin = kRoot + "/bin";
  std::filesystem::create_directories(kBin);
  const std::string kOldPath =
      std::getenv("PATH") != nullptr ? std::getenv("PATH") : "";
  auto write_stub = [&kBin](const std::string& name, const std::string& body) {
    WriteTextFile(kBin + "/" + name, body);
    std::filesystem::permissions(
        kBin + "/" + name,
        std::filesystem::perms::owner_exec | std::filesystem::perms::owner_read,
        std::filesystem::perm_options::add);
  };
  // Same binary answers both roles: fails only when invoked as an
  // uninstall (first arg of each tool), stays silent for queries.
  const std::string kFailOnUninstall =
      "#!/bin/sh\n"
      "case \"$1\" in\n"
      "  -Rns|-e|remove) echo stub failure; exit 1 ;;\n"
      "esac\n"
      "exit 0\n";
  write_stub("pacman", kFailOnUninstall);
  write_stub("apt-get", kFailOnUninstall);
  write_stub("rpm", kFailOnUninstall);
  write_stub("dpkg", "#!/bin/sh\nexit 0\n");
  write_stub("dpkg-query", "#!/bin/sh\nexit 0\n");
  write_stub("pkexec", "#!/bin/sh\nexec \"$@\"\n");
  ASSERT_EQ(setenv("PATH", (kBin + ":" + kOldPath).c_str(), 1), 0);

  // Failed attempt: output propagates, and the attempt itself must drop
  // the cached real list so the next read re-queries through the stubbed
  // PATH and comes back empty (without invalidation the real list shows).
  const std::string kErr =
      PackageManager::UninstallPackage("tauriel-stub-test");
  EXPECT_NE(kErr.find("stub failure"), std::string::npos) << kErr;
  EXPECT_TRUE(PackageManager::GetInstalledPackages().empty());

  // Stub now succeeds: success returns "" and invalidates again, proven
  // by re-querying through the restored real PATH for the non-empty list
  // (a stale empty cache would fail this).
  write_stub("pacman", "#!/bin/sh\nexit 0\n");
  write_stub("apt-get", "#!/bin/sh\nexit 0\n");
  write_stub("rpm", "#!/bin/sh\nexit 0\n");
  EXPECT_EQ(PackageManager::UninstallPackage("tauriel-stub-test"), "");
  ASSERT_EQ(setenv("PATH", kOldPath.c_str(), 1), 0);
  EXPECT_FALSE(PackageManager::GetInstalledPackages().empty());
}

}  // namespace
