#include "tauriel/applications/startup_manager.hpp"

#include <gtest/gtest.h>

#include "test_helpers.hpp"

namespace {

using tauriel::StartupApp;
using tauriel::StartupManager;
using tauriel_test::ReadTextFile;
using tauriel_test::StartupFixture;
using tauriel_test::WriteTextFile;

TEST(StartupApps, ParsesFields) {
  StartupFixture fx;
  const std::string kPath = fx.UserFile("tauriel-fx-a.desktop");
  WriteTextFile(kPath,
                "[Desktop Entry]\n"
                "Name=Tauriel FX\n"
                "GenericName=Effect Switcher\n"
                "Comment=Toggle the effects\n"
                "Icon=tux\n"
                "Exec=tauriel-fx --toggle\n"
                "X-Extra=keep\n"
                "[Desktop Action x]\n"
                "Name=Action Name\n");

  const std::vector<StartupApp> kRows = StartupManager::GetStartupApps();
  ASSERT_EQ(kRows.size(), 1U);
  EXPECT_EQ(kRows[0].filename, "tauriel-fx-a.desktop");
  EXPECT_EQ(kRows[0].path, kPath);
  EXPECT_EQ(kRows[0].name, "Tauriel FX");
  EXPECT_EQ(kRows[0].generic_name, "Effect Switcher");
  EXPECT_EQ(kRows[0].comment, "Toggle the effects");
  EXPECT_EQ(kRows[0].icon, "tux");
  EXPECT_EQ(kRows[0].exec, "tauriel-fx --toggle");
  EXPECT_FALSE(kRows[0].hidden);
  EXPECT_FALSE(kRows[0].from_system);
  EXPECT_FALSE(kRows[0].system_default_hidden);
}

TEST(StartupApps, MissingKeysAreEmpty) {
  StartupFixture fx;
  WriteTextFile(fx.UserFile("tauriel-min.desktop"),
                "[Desktop Entry]\nName=Min\nExec=min-run\n");

  const std::vector<StartupApp> kRows = StartupManager::GetStartupApps();
  ASSERT_EQ(kRows.size(), 1U);
  EXPECT_EQ(kRows[0].name, "Min");
  EXPECT_EQ(kRows[0].exec, "min-run");
  // Absent keys read as empty, never as a fabricated default.
  EXPECT_EQ(kRows[0].generic_name, "");
  EXPECT_EQ(kRows[0].comment, "");
  EXPECT_EQ(kRows[0].icon, "");
}

TEST(StartupApps, SystemMergeAndToggleRule) {
  StartupFixture fx;
  const std::string kSysPath = fx.kSystemAutostart + "/tauriel-fx-sys.desktop";
  WriteTextFile(kSysPath,
                "[Desktop Entry]\nName=Sys FX\nExec=sys-fx\nHidden=true\n");

  std::vector<StartupApp> rows = StartupManager::GetStartupApps();
  ASSERT_EQ(rows.size(), 1U);
  EXPECT_TRUE(rows[0].from_system);
  EXPECT_TRUE(rows[0].hidden);
  EXPECT_TRUE(rows[0].system_default_hidden);
  EXPECT_EQ(rows[0].path, kSysPath);

  // Turning it on needs a user override, the system file stays read-only.
  EXPECT_EQ(StartupManager::SetStartupEnabled(rows[0], true), "");
  const std::string kOverridePath = fx.UserFile("tauriel-fx-sys.desktop");
  ASSERT_TRUE(std::filesystem::exists(kOverridePath));
  EXPECT_NE(ReadTextFile(kOverridePath).find("Hidden=false"),
            std::string::npos);

  // The override governs now, so a fresh read shows the app enabled.
  rows = StartupManager::GetStartupApps();
  ASSERT_EQ(rows.size(), 1U);
  EXPECT_FALSE(rows[0].from_system);
  EXPECT_FALSE(rows[0].hidden);
  EXPECT_EQ(rows[0].path, kOverridePath);

  // Back to the system default state: the override says nothing new,
  // so it gets dropped.
  EXPECT_EQ(StartupManager::SetStartupEnabled(rows[0], false), "");
  EXPECT_FALSE(std::filesystem::exists(kOverridePath));
  EXPECT_TRUE(std::filesystem::exists(kSysPath));
}

TEST(StartupApps, SavePreservesOtherLinesAndSystemFile) {
  {
    // A user-owned file keeps every line except the five saved keys.
    StartupFixture fx;
    const std::string kPath = fx.UserFile("tauriel-fx-a.desktop");
    WriteTextFile(kPath,
                  "[Desktop Entry]\n"
                  "Name=Old Name\n"
                  "GenericName=Old GN\n"
                  "Comment=Old comment\n"
                  "Icon=old-icon\n"
                  "Exec=old-exec\n"
                  "X-Extra=keep\n");
    const std::vector<StartupApp> kRows = StartupManager::GetStartupApps();
    ASSERT_EQ(kRows.size(), 1U);
    EXPECT_EQ(
        StartupManager::SaveStartupApp(kRows[0], "New Name", "New GN",
                                       "New comment", "new-icon", "new-exec"),
        "");
    const std::string kSaved = ReadTextFile(kPath);
    EXPECT_NE(kSaved.find("Name=New Name\n"), std::string::npos);
    EXPECT_NE(kSaved.find("X-Extra=keep\n"), std::string::npos);
    EXPECT_EQ(kSaved.find("Old Name"), std::string::npos);
  }
  {
    // A system-owned file is never written: the user gets a copy.
    StartupFixture fx;
    const std::string kSysPath =
        fx.kSystemAutostart + "/tauriel-fx-sys.desktop";
    WriteTextFile(kSysPath,
                  "[Desktop Entry]\n"
                  "Name=Sys Name\n"
                  "Exec=sys-exec\n"
                  "Hidden=true\n");
    const std::string kBefore = ReadTextFile(kSysPath);
    const std::vector<StartupApp> kRows = StartupManager::GetStartupApps();
    ASSERT_EQ(kRows.size(), 1U);
    EXPECT_TRUE(kRows[0].from_system);
    EXPECT_EQ(StartupManager::SaveStartupApp(kRows[0], "Renamed", "", "", "",
                                             "sys-exec"),
              "");
    EXPECT_EQ(ReadTextFile(kSysPath), kBefore);
    const std::string kOverridePath = fx.UserFile("tauriel-fx-sys.desktop");
    ASSERT_TRUE(std::filesystem::exists(kOverridePath));
    const std::string kOverride = ReadTextFile(kOverridePath);
    EXPECT_NE(kOverride.find("Name=Renamed\n"), std::string::npos);
    EXPECT_NE(kOverride.find("Hidden=true\n"), std::string::npos);
  }
}

TEST(StartupApps, DeleteRefusesSystemEntries) {
  StartupFixture fx;
  const std::string kSysPath = fx.kSystemAutostart + "/tauriel-fx-sys.desktop";
  WriteTextFile(kSysPath,
                "[Desktop Entry]\nName=Sys FX\nExec=sys-fx\nHidden=true\n");
  WriteTextFile(fx.UserFile("tauriel-fx-a.desktop"),
                "[Desktop Entry]\nName=Own FX\nExec=own-fx\n");

  std::vector<StartupApp> rows = StartupManager::GetStartupApps();
  ASSERT_EQ(rows.size(), 2U);
  // Rows come out sorted by filename, the UI and the probe lean on it.
  EXPECT_EQ(rows[0].filename, "tauriel-fx-a.desktop");
  EXPECT_EQ(rows[1].filename, "tauriel-fx-sys.desktop");
  EXPECT_TRUE(rows[1].from_system);

  EXPECT_FALSE(StartupManager::DeleteStartupApp(rows[1]).empty());
  EXPECT_TRUE(std::filesystem::exists(kSysPath));

  EXPECT_EQ(StartupManager::DeleteStartupApp(rows[0]), "");
  EXPECT_FALSE(std::filesystem::exists(fx.UserFile("tauriel-fx-a.desktop")));
}

TEST(StartupApps, WriteFailureReturnsError) {
  StartupFixture fx;
  WriteTextFile(fx.kSystemAutostart + "/tauriel-fx-sys.desktop",
                "[Desktop Entry]\nName=Sys FX\nExec=sys-fx\nHidden=true\n");

  // The user dir now sits below a plain file, mkdir has nowhere to go.
  const std::string kBlocker = fx.kRoot + "/autostart-blocker";
  WriteTextFile(kBlocker, "not a directory\n");
  ASSERT_NE(setenv("XDG_CONFIG_HOME", kBlocker.c_str(), 1), -1);

  const std::vector<StartupApp> kRows = StartupManager::GetStartupApps();
  ASSERT_EQ(kRows.size(), 1U);
  EXPECT_TRUE(kRows[0].from_system);

  const std::string kErr = StartupManager::SetStartupEnabled(kRows[0], true);
  EXPECT_FALSE(kErr.empty());
  // The message has to name the path that failed, that is the point.
  EXPECT_NE(kErr.find(kBlocker + "/autostart"), std::string::npos);
}

TEST(StartupApps, UserEntryToggleRewritesHidden) {
  StartupFixture fx;
  const std::string kPath = fx.UserFile("tauriel-fx-a.desktop");
  WriteTextFile(kPath, "[Desktop Entry]\nName=Own FX\nExec=own-fx\n");

  std::vector<StartupApp> rows = StartupManager::GetStartupApps();
  ASSERT_EQ(rows.size(), 1U);
  EXPECT_FALSE(rows[0].from_system);
  EXPECT_FALSE(rows[0].hidden);  // no Hidden key means enabled

  // Disabling writes an explicit Hidden=true line, it was never there.
  EXPECT_EQ(StartupManager::SetStartupEnabled(rows[0], false), "");
  EXPECT_NE(ReadTextFile(kPath).find("Hidden=true\n"), std::string::npos);

  // Re-enabling rewrites that same line to Hidden=false: the key stays,
  // it never gets deleted on the way back to enabled.
  rows = StartupManager::GetStartupApps();
  ASSERT_EQ(rows.size(), 1U);
  EXPECT_TRUE(rows[0].hidden);
  EXPECT_EQ(StartupManager::SetStartupEnabled(rows[0], true), "");
  const std::string kSaved = ReadTextFile(kPath);
  EXPECT_NE(kSaved.find("Hidden=false\n"), std::string::npos);
  EXPECT_EQ(kSaved.find("Hidden=true"), std::string::npos);
}

}  // namespace
