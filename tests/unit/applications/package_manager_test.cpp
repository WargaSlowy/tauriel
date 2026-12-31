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
      {.id = "alpine", .id_like = "", .want = "apk"},
      {.id = "postmarketos", .id_like = "alpine", .want = "apk"},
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
  EXPECT_EQ(PackageManager::UninstallCommandPrefix("apk"), "apk del");
  EXPECT_EQ(PackageManager::UninstallCommandPrefix(""), "");
}

TEST(SelectUpdateTool, FamilyMapping) {
  struct Case {
    std::string id;
    std::string id_like;
    std::string_view want;
  };
  const std::vector<Case> kCases = {
      {.id = "arch", .id_like = "", .want = "pacman"},
      {.id = "endeavouros", .id_like = "arch", .want = "pacman"},
      {.id = "debian", .id_like = "", .want = "apt"},
      {.id = "ubuntu", .id_like = "debian", .want = "apt"},
      {.id = "linuxmint", .id_like = "ubuntu debian", .want = "apt"},
      {.id = "fedora", .id_like = "", .want = "dnf"},
      {.id = "rhel", .id_like = "fedora", .want = "dnf"},
      {.id = "centos", .id_like = "rhel fedora", .want = "dnf"},
      {.id = "opensuse-leap", .id_like = "suse opensuse", .want = "zypper"},
      {.id = "opensuse-tumbleweed", .id_like = "", .want = "zypper"},
      {.id = "alpine", .id_like = "", .want = "apk"},
      {.id = "postmarketos", .id_like = "alpine", .want = "apk"},
      {.id = "gentoo", .id_like = "", .want = ""},
      {.id = "", .id_like = "", .want = ""},
  };
  for (const Case& c : kCases) {
    EXPECT_EQ(PackageManager::SelectUpdateTool(c.id, c.id_like), c.want)
        << "id=" << c.id << " id_like=" << c.id_like;
  }
  EXPECT_FALSE(PackageManager::GetUpdateTool().empty());
}

TEST(UpdateCheckCommand, Mapping) {
  auto check = [](std::string_view tool, bool use_local_db = false) {
    return PackageManager::UpdateCheckCommand(tool, use_local_db);
  };
  EXPECT_EQ(check("pacman").program, "checkupdates");
  EXPECT_EQ(check("pacman").args, (std::vector<std::string>{"--nocolor"}));
  EXPECT_EQ(check("pacman", true).program, "pacman");
  EXPECT_EQ(check("pacman", true).args, (std::vector<std::string>{"-Qu"}));
  EXPECT_EQ(check("apt").program, "apt");
  EXPECT_EQ(check("apt").args,
            (std::vector<std::string>{"list", "--upgradable"}));
  EXPECT_EQ(check("dnf").program, "dnf");
  EXPECT_EQ(check("dnf").args,
            (std::vector<std::string>{"-q", "check-update"}));
  EXPECT_EQ(check("zypper").program, "zypper");
  EXPECT_EQ(check("zypper").args,
            (std::vector<std::string>{"--non-interactive", "--no-refresh",
                                      "list-updates"}));
  EXPECT_EQ(check("apk").program, "apk");
  EXPECT_EQ(check("apk").args,
            (std::vector<std::string>{"version", "-l", "<"}));
  EXPECT_TRUE(check("").program.empty());
  EXPECT_TRUE(check("emerge").program.empty());
}

TEST(UpdateCheckSucceeded, ToolExitCodes) {
  // checkupdates: 0 = updates, 2 = up to date, 1 = sync failed (fallback).
  EXPECT_TRUE(PackageManager::UpdateCheckSucceeded("pacman", 0, true));
  EXPECT_FALSE(PackageManager::UpdateCheckSucceeded("pacman", 1, true));
  EXPECT_TRUE(PackageManager::UpdateCheckSucceeded("pacman", 2, true));
  EXPECT_FALSE(PackageManager::UpdateCheckSucceeded("pacman", 3, true));
  // pacman -Qu fallback: 0 = updates, 1 = nothing to upgrade.
  EXPECT_TRUE(PackageManager::UpdateCheckSucceeded("pacman", 0, true, true));
  EXPECT_TRUE(PackageManager::UpdateCheckSucceeded("pacman", 1, true, true));
  EXPECT_FALSE(PackageManager::UpdateCheckSucceeded("pacman", 2, true, true));
  EXPECT_FALSE(PackageManager::UpdateCheckSucceeded("pacman", 0, false));
  EXPECT_FALSE(PackageManager::UpdateCheckSucceeded("pacman", 0, false, true));
  EXPECT_TRUE(PackageManager::UpdateCheckSucceeded("apt", 0, true));
  EXPECT_FALSE(PackageManager::UpdateCheckSucceeded("apt", 1, true));
  EXPECT_TRUE(PackageManager::UpdateCheckSucceeded("dnf", 0, true));
  EXPECT_TRUE(PackageManager::UpdateCheckSucceeded("dnf", 100, true));
  EXPECT_FALSE(PackageManager::UpdateCheckSucceeded("dnf", 1, true));
  EXPECT_TRUE(PackageManager::UpdateCheckSucceeded("zypper", 0, true));
  EXPECT_TRUE(PackageManager::UpdateCheckSucceeded("apk", 0, true));
  EXPECT_FALSE(PackageManager::UpdateCheckSucceeded("", 0, true));
}

TEST(ParseUpdates, Pacman) {
  const std::vector<tauriel::PackageUpdate> kUpdates =
      PackageManager::ParseUpdates(
          "pacman",
          "linux 6.6.1-1 -> 6.6.2-1\nbash 5.2-1 -> 5.2-2\ngarbage line\n");
  ASSERT_EQ(kUpdates.size(), 2U);
  EXPECT_EQ(kUpdates[0].name, "linux");
  EXPECT_EQ(kUpdates[0].installed_version, "6.6.1-1");
  EXPECT_EQ(kUpdates[0].available_version, "6.6.2-1");
  EXPECT_EQ(kUpdates[1].name, "bash");
  EXPECT_EQ(kUpdates[1].installed_version, "5.2-1");
  EXPECT_EQ(kUpdates[1].available_version, "5.2-2");
}

TEST(ParseUpdates, Apt) {
  const std::vector<tauriel::PackageUpdate> kUpdates =
      PackageManager::ParseUpdates(
          "apt",
          "Listing...\n"
          "bash/noble-updates 5.2.21-1ubuntu1 amd64 [upgradable from: "
          "5.2.21-1]\n"
          "libfoo:amd64/noble 1.0 amd64 [upgradable from: 0.9]\n"
          "bad line\n");
  ASSERT_EQ(kUpdates.size(), 2U);
  EXPECT_EQ(kUpdates[0].name, "bash");
  EXPECT_EQ(kUpdates[0].installed_version, "5.2.21-1");
  EXPECT_EQ(kUpdates[0].available_version, "5.2.21-1ubuntu1");
  EXPECT_EQ(kUpdates[1].name, "libfoo");
  EXPECT_EQ(kUpdates[1].installed_version, "0.9");
  EXPECT_EQ(kUpdates[1].available_version, "1.0");
}

TEST(ParseUpdates, Dnf) {
  const std::vector<tauriel::PackageUpdate> kUpdates =
      PackageManager::ParseUpdates(
          "dnf",
          "Last metadata expiration check: 0:01:00 ago on Wed.\n"
          "alpha.x86_64   1.1-1.fc40   updates\n"
          "python3.11.noarch 3.11.3-1.fc40 updates\n"
          "Obsoleting Packages\n");
  ASSERT_EQ(kUpdates.size(), 2U);
  EXPECT_EQ(kUpdates[0].name, "alpha");
  EXPECT_EQ(kUpdates[0].installed_version, "");
  EXPECT_EQ(kUpdates[0].available_version, "1.1-1.fc40");
  EXPECT_EQ(kUpdates[1].name, "python3.11");
  EXPECT_EQ(kUpdates[1].available_version, "3.11.3-1.fc40");
}

TEST(ParseUpdates, Zypper) {
  const std::vector<tauriel::PackageUpdate> kUpdates =
      PackageManager::ParseUpdates(
          "zypper",
          "S | Repository | Name | Current Version | Available Version | Arch\n"
          "--+------------+------+-----------------+-------------------+-----\n"
          "v | repo-oss | alpha | 1.0-1 | 1.1-1 | x86_64\n"
          "v | repo-update | beta | 2.0-1 | 2.0-2 | noarch\n");
  ASSERT_EQ(kUpdates.size(), 2U);
  EXPECT_EQ(kUpdates[0].name, "alpha");
  EXPECT_EQ(kUpdates[0].installed_version, "1.0-1");
  EXPECT_EQ(kUpdates[0].available_version, "1.1-1");
  EXPECT_EQ(kUpdates[1].name, "beta");
  EXPECT_EQ(kUpdates[1].installed_version, "2.0-1");
  EXPECT_EQ(kUpdates[1].available_version, "2.0-2");
}

TEST(ParseUpdates, Apk) {
  const std::vector<tauriel::PackageUpdate> kUpdates =
      PackageManager::ParseUpdates("apk",
                                   "libcrypto3-3.5.8-r0 < 3.5.9-r0\n"
                                   "linux-lts-6.6.30-r0 < 6.6.31-r0\n"
                                   "zlib-1.3.2-r0 = 1.3.2-r0\n");
  ASSERT_EQ(kUpdates.size(), 2U);
  EXPECT_EQ(kUpdates[0].name, "libcrypto3");
  EXPECT_EQ(kUpdates[0].installed_version, "3.5.8-r0");
  EXPECT_EQ(kUpdates[0].available_version, "3.5.9-r0");
  EXPECT_EQ(kUpdates[1].name, "linux-lts");
  EXPECT_EQ(kUpdates[1].installed_version, "6.6.30-r0");
  EXPECT_EQ(kUpdates[1].available_version, "6.6.31-r0");
}

TEST(ParseUpdates, UnknownToolIsEmpty) {
  EXPECT_TRUE(
      PackageManager::ParseUpdates("emerge", "foo 1.0 -> 1.1\n").empty());
  EXPECT_TRUE(PackageManager::ParseUpdates("", "foo 1.0 -> 1.1\n").empty());
}

TEST(UpdatePackagesCommand, MappingAndPrivilegePrefix) {
  const bool kRoot = geteuid() == 0;
  auto expect_cmd = [kRoot](std::string_view tool,
                            const std::vector<std::string>& names,
                            const std::string& base_program,
                            const std::vector<std::string>& base_args) {
    const tauriel::PackageCommand kCmd =
        PackageManager::UpdatePackagesCommand(tool, names);
    if (kRoot) {
      EXPECT_EQ(kCmd.program, base_program);
      EXPECT_EQ(kCmd.args, base_args);
    } else {
      EXPECT_EQ(kCmd.program, "pkexec");
      std::vector<std::string> expected{base_program};
      expected.insert(expected.end(), base_args.begin(), base_args.end());
      EXPECT_EQ(kCmd.args, expected);
    }
  };
  const std::vector<std::string> kNames{"alpha", "beta"};
  expect_cmd("pacman", kNames, "pacman",
             {"-Sy", "--noconfirm", "alpha", "beta"});
  expect_cmd("apt", kNames, "apt-get",
             {"install", "--only-upgrade", "-y", "alpha", "beta"});
  expect_cmd("dnf", kNames, "dnf", {"upgrade", "-y", "alpha", "beta"});
  expect_cmd("zypper", kNames, "zypper",
             {"--non-interactive", "update", "alpha", "beta"});
  expect_cmd("apk", kNames, "apk", {"upgrade", "alpha", "beta"});
}

TEST(UpdatePackagesCommand, RejectsBadNamesAndUnsupportedTool) {
  EXPECT_TRUE(
      PackageManager::UpdatePackagesCommand("pacman", {}).program.empty());
  EXPECT_TRUE(PackageManager::UpdatePackagesCommand("pacman", {"foo;bar"})
                  .program.empty());
  EXPECT_TRUE(
      PackageManager::UpdatePackagesCommand("pacman", {"-S"}).program.empty());
  EXPECT_TRUE(PackageManager::UpdatePackagesCommand("pacman", {"ok name"})
                  .program.empty());
  EXPECT_TRUE(
      PackageManager::UpdatePackagesCommand("pacman", {""}).program.empty());
  EXPECT_TRUE(
      PackageManager::UpdatePackagesCommand("emerge", {"foo"}).program.empty());
}

TEST(CommandLine, JoinsProgramAndArguments) {
  const tauriel::PackageCommand kCmd{
      .program = "pkexec",
      .args = {"pacman", "-S", "--noconfirm", "alpha"},
  };
  EXPECT_EQ(PackageManager::CommandLine(kCmd),
            "pkexec pacman -S --noconfirm alpha");
  EXPECT_EQ(PackageManager::CommandLine({}), "");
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