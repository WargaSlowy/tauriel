#include <fcntl.h>
#include <gtest/gtest.h>
#include <poll.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "tauriel/services/cleaner.hpp"
#include "test_helpers.hpp"

namespace {

namespace fs = std::filesystem;

using tauriel::CleanerCategory;
using tauriel::CleanerCleanupResult;
using tauriel::CleanerCustomMode;
using tauriel::CleanerOutcome;
using tauriel::CleanerScanOptions;
using tauriel::CleanerScanResult;
using tauriel::CleanerSelection;
using tauriel::CleanerService;
using tauriel_test::MakeTempRoot;
using tauriel_test::WriteTextFile;

class EnvVarGuard {
 public:
  EnvVarGuard(std::string name, std::optional<std::string> value)
      : name_(std::move(name)) {
    if (const char* old = std::getenv(name_.c_str()); old != nullptr) {
      old_ = std::string(old);
    }
    Apply(value);
  }
  ~EnvVarGuard() {
    if (old_.has_value()) {
      ::setenv(name_.c_str(), old_->c_str(), 1);
    } else {
      ::unsetenv(name_.c_str());
    }
  }
  EnvVarGuard(const EnvVarGuard&) = delete;
  EnvVarGuard& operator=(const EnvVarGuard&) = delete;
  EnvVarGuard(EnvVarGuard&&) = delete;
  EnvVarGuard& operator=(EnvVarGuard&&) = delete;

  void SetTo(std::optional<std::string> value) { Apply(value); }

 private:
  void Apply(const std::optional<std::string>& value) {
    if (value.has_value()) {
      ::setenv(name_.c_str(), value->c_str(), 1);
    } else {
      ::unsetenv(name_.c_str());
    }
  }

  std::string name_;
  std::optional<std::string> old_;
};

struct CleanerFixture {
  std::string root = MakeTempRoot();
  std::string home = root + "/home";
  std::string cache = root + "/cache";
  std::string data = root + "/data";
  std::string state = root + "/state";
  std::string custom = root + "/custom";
  std::string external = root + "/external";

  std::unique_ptr<EnvVarGuard> home_guard;
  std::unique_ptr<EnvVarGuard> cache_guard;
  std::unique_ptr<EnvVarGuard> data_guard;
  std::unique_ptr<EnvVarGuard> state_guard;

  CleanerFixture() {
    std::error_code ec;
    for (const std::string& dir :
         {home, cache, data, state, custom, external}) {
      fs::create_directories(dir, ec);
      if (ec) {
        throw std::runtime_error("cannot create fixture dir " + dir + ": " +
                                 ec.message());
      }
    }
    home_guard = std::make_unique<EnvVarGuard>("HOME", home);
    cache_guard = std::make_unique<EnvVarGuard>("XDG_CACHE_HOME", cache);
    data_guard = std::make_unique<EnvVarGuard>("XDG_DATA_HOME", data);
    state_guard = std::make_unique<EnvVarGuard>("XDG_STATE_HOME", state);
  }

  ~CleanerFixture() {
    if (!root.empty()) {
      std::error_code ec;
      fs::remove_all(root, ec);
    }
  }

  CleanerFixture(const CleanerFixture&) = delete;
  CleanerFixture& operator=(const CleanerFixture&) = delete;

  std::string CachePath(const std::string& relative) const {
    return cache + "/" + relative;
  }
  std::string DataPath(const std::string& relative) const {
    return data + "/" + relative;
  }
  std::string CustomPath(const std::string& relative) const {
    return custom + "/" + relative;
  }
};

void SetMtimeSecondsAgo(const std::string& path, std::int64_t seconds) {
  struct timespec times[2]{};
  const std::time_t kNow = std::time(nullptr);
  times[0].tv_sec = kNow - static_cast<std::time_t>(seconds);
  times[1].tv_sec = kNow - static_cast<std::time_t>(seconds);
  ASSERT_EQ(::utimensat(AT_FDCWD, path.c_str(), times, AT_SYMLINK_NOFOLLOW), 0)
      << path;
}

void SetMtimeDaysAgo(const std::string& path, int days) {
  SetMtimeSecondsAgo(path, static_cast<std::int64_t>(days) * 86400);
}

std::string ReadFile(const std::string& path) {
  std::ifstream input(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(input),
                     std::istreambuf_iterator<char>());
}

void WriteBinary(const std::string& path, const std::string& content) {
  WriteTextFile(path, content);
}

void WriteSparseFile(const std::string& path, std::uint64_t bytes) {
  WriteBinary(path, {});
  ASSERT_EQ(::truncate(path.c_str(), static_cast<off_t>(bytes)), 0) << path;
}

void CreateDeepTree(const std::string& root, int branches) {
  std::string shared = root;
  for (int i = 0; i < 200; ++i) {
    shared += "/a";
  }
  std::error_code ec;
  fs::create_directories(shared, ec);
  ASSERT_FALSE(ec) << ec.message();
  for (int branch = 0; branch < branches; ++branch) {
    std::string path = shared + "/b" + std::to_string(100 + branch);
    for (int i = 0; i < 57; ++i) {
      path += "/c";
    }
    fs::create_directories(path, ec);
    ASSERT_FALSE(ec) << ec.message();
  }
}

int WatchOpen(const std::string& path) {
  const int kFd = ::inotify_init1(IN_CLOEXEC);
  if (kFd < 0) {
    return -1;
  }
  if (::inotify_add_watch(kFd, path.c_str(), IN_OPEN) < 0) {
    ::close(kFd);
    return -1;
  }
  return kFd;
}

std::optional<std::size_t> FindItem(const CleanerScanResult& scan,
                                    const std::string& label,
                                    CleanerCategory category) {
  for (std::size_t i = 0; i < scan.items.size(); ++i) {
    if (scan.items[i].category == category && scan.items[i].label == label) {
      return i;
    }
  }
  return std::nullopt;
}

CleanerScanOptions WithCustom(CleanerCustomMode mode, const std::string& root,
                              int days = 90) {
  CleanerScanOptions options;
  options.custom_root = root;
  options.custom_mode = mode;
  options.old_age_days = days;
  return options;
}

TEST(CleanerService, CacheScanAndCleanupDeleteOnlySelectedImmediateChild) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  fs::create_directories(fixture.CachePath("alpha/nested"));
  WriteBinary(fixture.CachePath("alpha/a.bin"), std::string(4096, 'a'));
  WriteBinary(fixture.CachePath("alpha/nested/b.bin"), std::string(2048, 'b'));
  WriteBinary(fixture.CachePath("beta.bin"), std::string(1024, 'c'));
  std::error_code ec;
  fs::create_symlink(fixture.CachePath("alpha"), fixture.CachePath("link"), ec);
  ASSERT_FALSE(ec);

  CleanerScanOptions options;
  options.include_app_cache = true;
  const CleanerScanResult kScan = CleanerService::Scan(options);
  ASSERT_FALSE(kScan.cancelled);
  EXPECT_TRUE(kScan.warnings.empty());
  ASSERT_EQ(kScan.items.size(), 2U);
  EXPECT_EQ(kScan.skipped, 1U);
  EXPECT_EQ(kScan.items[0].category, CleanerCategory::kApplicationCache);
  EXPECT_EQ(kScan.items[0].label, fixture.CachePath("alpha"));
  EXPECT_EQ(kScan.items[0].reclaimable_bytes, 6144U);
  ASSERT_EQ(kScan.items[0].targets.size(), 1U);
  EXPECT_TRUE(kScan.items[0].targets[0].directory);
  EXPECT_EQ(kScan.items[0].targets[0].files, 2U);
  EXPECT_EQ(kScan.items[1].label, fixture.CachePath("beta.bin"));
  EXPECT_EQ(kScan.items[1].reclaimable_bytes, 1024U);

  const CleanerCleanupResult kCleanup =
      CleanerService::Cleanup(kScan, {CleanerSelection{.item_index = 0}});
  EXPECT_FALSE(kCleanup.cancelled);
  ASSERT_EQ(kCleanup.items.size(), 1U);
  EXPECT_EQ(kCleanup.items[0].outcome, CleanerOutcome::kDeleted);
  EXPECT_EQ(kCleanup.deleted_targets, 1U);
  EXPECT_EQ(kCleanup.freed_bytes, 6144U);
  EXPECT_FALSE(fs::exists(fixture.CachePath("alpha")));
  EXPECT_TRUE(fs::exists(fixture.CachePath("beta.bin")));
  EXPECT_TRUE(fs::exists(fixture.cache));
  EXPECT_TRUE(fs::is_symlink(fixture.CachePath("link")));
}

TEST(CleanerService, TrashCleanupRemovesDataAndMatchingInfo) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  fs::create_directories(fixture.DataPath("Trash/files"));
  fs::create_directories(fixture.DataPath("Trash/info"));
  WriteBinary(fixture.DataPath("Trash/files/old.bin"), std::string(2048, 'x'));
  WriteTextFile(fixture.DataPath("Trash/info/old.bin.trashinfo"),
                "Path=/old.bin\n");
  WriteBinary(fixture.DataPath("Trash/files/plain.bin"), std::string(512, 'p'));

  CleanerScanOptions options;
  options.include_trash = true;
  CleanerScanResult scan = CleanerService::Scan(options);
  ASSERT_FALSE(scan.cancelled);
  EXPECT_TRUE(scan.warnings.empty());
  ASSERT_EQ(scan.items.size(), 2U);
  const auto kOldIndex = FindItem(scan, fixture.DataPath("Trash/files/old.bin"),
                                  CleanerCategory::kTrash);
  const auto kPlainIndex = FindItem(
      scan, fixture.DataPath("Trash/files/plain.bin"), CleanerCategory::kTrash);
  ASSERT_TRUE(kOldIndex.has_value());
  ASSERT_TRUE(kPlainIndex.has_value());
  EXPECT_FALSE(scan.items[*kOldIndex].missing_trash_info);
  EXPECT_EQ(scan.items[*kOldIndex].targets[0].companion_path,
            fixture.DataPath("Trash/info/old.bin.trashinfo"));
  EXPECT_TRUE(scan.items[*kPlainIndex].missing_trash_info);

  const std::string kChanged = "changed-after-scan";
  WriteBinary(fixture.DataPath("Trash/files/old.bin"), kChanged);
  const CleanerCleanupResult kSkippedData = CleanerService::Cleanup(
      scan, {CleanerSelection{.item_index = static_cast<int>(*kOldIndex)}});
  EXPECT_EQ(kSkippedData.items[0].outcome, CleanerOutcome::kSkipped);
  EXPECT_NE(kSkippedData.items[0].targets[0].reason.find("changed"),
            std::string::npos);
  EXPECT_NE(kSkippedData.items[0].targets[0].reason.find(
                "verification: path still exists"),
            std::string::npos);
  EXPECT_TRUE(fs::exists(fixture.DataPath("Trash/files/old.bin")));
  EXPECT_TRUE(fs::exists(fixture.DataPath("Trash/info/old.bin.trashinfo")));

  scan = CleanerService::Scan(options);
  ASSERT_EQ(scan.items.size(), 2U);
  const CleanerCleanupResult kCleanupAll = CleanerService::Cleanup(
      scan,
      {CleanerSelection{.item_index = 0}, CleanerSelection{.item_index = 1}});
  EXPECT_EQ(kCleanupAll.deleted_targets, 2U);
  EXPECT_EQ(kCleanupAll.freed_bytes, kChanged.size() + 512U);
  EXPECT_FALSE(fs::exists(fixture.DataPath("Trash/files/old.bin")));
  EXPECT_FALSE(fs::exists(fixture.DataPath("Trash/info/old.bin.trashinfo")));
  EXPECT_FALSE(fs::exists(fixture.DataPath("Trash/files/plain.bin")));
  EXPECT_TRUE(fs::exists(fixture.DataPath("Trash")));
  EXPECT_TRUE(fs::exists(fixture.DataPath("Trash/files")));
  EXPECT_TRUE(fs::exists(fixture.DataPath("Trash/info")));
}

TEST(CleanerService, TrashInfoFailureIsPartialAndRootsSurvive) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  fs::create_directories(fixture.DataPath("Trash/files"));
  fs::create_directories(fixture.DataPath("Trash/info"));
  WriteBinary(fixture.DataPath("Trash/files/item.dat"), std::string(300, 'i'));
  WriteTextFile(fixture.DataPath("Trash/info/item.dat.trashinfo"), "x\n");
  CleanerScanOptions options;
  options.include_trash = true;
  const CleanerScanResult kScan = CleanerService::Scan(options);
  ASSERT_EQ(kScan.items.size(), 1U);
  std::error_code ec;
  fs::remove(fixture.DataPath("Trash/info/item.dat.trashinfo"), ec);
  ASSERT_FALSE(ec);
  fs::create_directories(fixture.DataPath("Trash/info/item.dat.trashinfo"), ec);
  ASSERT_FALSE(ec);

  const CleanerCleanupResult kCleanup =
      CleanerService::Cleanup(kScan, {CleanerSelection{.item_index = 0}});
  ASSERT_EQ(kCleanup.items.size(), 1U);
  EXPECT_EQ(kCleanup.items[0].outcome, CleanerOutcome::kPartial);
  EXPECT_EQ(kCleanup.items[0].targets[0].outcome, CleanerOutcome::kPartial);
  EXPECT_NE(kCleanup.items[0].targets[0].reason.find(
                "data removed but info removal failed"),
            std::string::npos);
  EXPECT_NE(kCleanup.items[0].targets[0].reason.find(
                "verification: path verified gone"),
            std::string::npos);
  EXPECT_EQ(kCleanup.freed_bytes, 300U);
  EXPECT_FALSE(fs::exists(fixture.DataPath("Trash/files/item.dat")));
  EXPECT_TRUE(fs::exists(fixture.DataPath("Trash/info/item.dat.trashinfo")));
  EXPECT_TRUE(fs::exists(fixture.DataPath("Trash")));
}

TEST(CleanerService,
     DuplicateDetectionGroupsContentAndIgnoresHardlinksAndZero) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  const std::string kContent = "duplicate payload for tauriel";
  WriteBinary(fixture.CustomPath("a.txt"), kContent);
  fs::create_directories(fixture.CustomPath("sub"));
  WriteBinary(fixture.CustomPath("sub/b.txt"), kContent);
  WriteBinary(fixture.CustomPath("c.txt"), kContent);
  WriteBinary(fixture.CustomPath("unique.txt"),
              std::string(kContent.size(), 'z'));
  WriteBinary(fixture.CustomPath("zero-a.txt"), {});
  WriteBinary(fixture.CustomPath("zero-b.txt"), {});
  std::error_code ec;
  fs::create_hard_link(fixture.CustomPath("a.txt"),
                       fixture.CustomPath("hard.txt"), ec);
  ASSERT_FALSE(ec);
  fs::create_symlink(fixture.CustomPath("a.txt"),
                     fixture.CustomPath("link.txt"), ec);
  ASSERT_FALSE(ec);
  SetMtimeDaysAgo(fixture.CustomPath("a.txt"), 1);

  const CleanerScanResult kScan = CleanerService::Scan(
      WithCustom(CleanerCustomMode::kDuplicates, fixture.custom));
  ASSERT_FALSE(kScan.cancelled);
  EXPECT_TRUE(kScan.warnings.empty());
  EXPECT_EQ(kScan.skipped, 1U);
  ASSERT_EQ(kScan.items.size(), 1U);
  const tauriel::CleanerItem& item = kScan.items[0];
  EXPECT_EQ(item.category, CleanerCategory::kDuplicateFiles);
  EXPECT_EQ(item.copy_count, 3U);
  EXPECT_EQ(item.reclaimable_bytes, 2U * kContent.size());
  ASSERT_EQ(item.targets.size(), 3U);
  EXPECT_EQ(item.targets[0].path, fixture.CustomPath("a.txt"));
  EXPECT_EQ(item.targets[1].path, fixture.CustomPath("c.txt"));
  EXPECT_EQ(item.targets[2].path, fixture.CustomPath("sub/b.txt"));
  EXPECT_EQ(item.targets[0].content_digest, item.targets[1].content_digest);
}

TEST(CleanerService, DuplicateCleanupKeepsChosenCopyAndLogsOnlyRemovedCopies) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  const std::string kContent = "keep-one duplicate payload";
  for (const char* const kName : {"a.txt", "b.txt", "c.txt"}) {
    WriteBinary(fixture.CustomPath(kName), kContent);
  }
  const CleanerScanResult kScan = CleanerService::Scan(
      WithCustom(CleanerCustomMode::kDuplicates, fixture.custom));
  ASSERT_EQ(kScan.items.size(), 1U);
  ASSERT_EQ(kScan.items[0].targets.size(), 3U);
  const std::string kKeep = kScan.items[0].targets[1].path;

  const CleanerCleanupResult kCleanup = CleanerService::Cleanup(
      kScan, {CleanerSelection{.item_index = 0, .keep_path = kKeep}});
  ASSERT_EQ(kCleanup.items.size(), 1U);
  EXPECT_EQ(kCleanup.items[0].outcome, CleanerOutcome::kDeleted);
  ASSERT_EQ(kCleanup.items[0].targets.size(), 2U);
  EXPECT_EQ(kCleanup.deleted_targets, 2U);
  EXPECT_EQ(kCleanup.freed_bytes, 2U * kContent.size());
  EXPECT_FALSE(fs::exists(fixture.CustomPath("a.txt")));
  EXPECT_TRUE(fs::exists(kKeep));
  EXPECT_FALSE(fs::exists(fixture.CustomPath("c.txt")));
  EXPECT_TRUE(fs::exists(fixture.custom));

  const std::string kLog = ReadFile(fixture.state + "/tauriel/cleaner.log");
  EXPECT_NE(kLog.find("duplicate_files"), std::string::npos);
  EXPECT_NE(kLog.find(fixture.CustomPath("a.txt")), std::string::npos);
  EXPECT_NE(kLog.find(fixture.CustomPath("c.txt")), std::string::npos);
  EXPECT_EQ(kLog.find(kKeep), std::string::npos);
  EXPECT_EQ(kLog.find(kContent), std::string::npos);
  struct stat log_stat{};
  ASSERT_EQ(::stat((fixture.state + "/tauriel/cleaner.log").c_str(), &log_stat),
            0);
  EXPECT_EQ(log_stat.st_mode & 0777, 0600U);
  struct stat dir_stat{};
  ASSERT_EQ(::stat((fixture.state + "/tauriel").c_str(), &dir_stat), 0);
  EXPECT_EQ(dir_stat.st_mode & 0777, 0700U);
}

TEST(CleanerService, DuplicateCleanupRequiresValidKeepAndReportsPartial) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  const std::string kContent = "partial duplicate group";
  for (const char* const kName : {"a.txt", "b.txt", "c.txt"}) {
    WriteBinary(fixture.CustomPath(kName), kContent);
  }
  CleanerScanResult scan = CleanerService::Scan(
      WithCustom(CleanerCustomMode::kDuplicates, fixture.custom));
  ASSERT_EQ(scan.items.size(), 1U);

  CleanerCleanupResult cleanup =
      CleanerService::Cleanup(scan, {CleanerSelection{.item_index = 0}});
  EXPECT_EQ(cleanup.items[0].outcome, CleanerOutcome::kSkipped);
  EXPECT_EQ(cleanup.deleted_targets, 0U);
  EXPECT_EQ(cleanup.skipped_targets, 3U);
  EXPECT_TRUE(fs::exists(fixture.CustomPath("a.txt")));
  EXPECT_TRUE(fs::exists(fixture.CustomPath("b.txt")));
  EXPECT_TRUE(fs::exists(fixture.CustomPath("c.txt")));

  const std::string kKeep = fixture.CustomPath("a.txt");
  WriteBinary(fixture.CustomPath("a.txt"), "changed keep copy");
  cleanup = CleanerService::Cleanup(
      scan, {CleanerSelection{.item_index = 0, .keep_path = kKeep}});
  EXPECT_EQ(cleanup.items[0].outcome, CleanerOutcome::kSkipped);
  EXPECT_EQ(cleanup.deleted_targets, 0U);
  EXPECT_TRUE(fs::exists(fixture.CustomPath("b.txt")));
  EXPECT_TRUE(fs::exists(fixture.CustomPath("c.txt")));

  WriteBinary(fixture.CustomPath("a.txt"), kContent);
  scan = CleanerService::Scan(
      WithCustom(CleanerCustomMode::kDuplicates, fixture.custom));
  ASSERT_EQ(scan.items.size(), 1U);
  WriteBinary(fixture.CustomPath("b.txt"), "changed middle copy");
  cleanup = CleanerService::Cleanup(
      scan, {CleanerSelection{.item_index = 0, .keep_path = kKeep}});
  EXPECT_EQ(cleanup.items[0].outcome, CleanerOutcome::kPartial);
  EXPECT_EQ(cleanup.deleted_targets, 1U);
  EXPECT_EQ(cleanup.skipped_targets, 1U);
  EXPECT_EQ(cleanup.freed_bytes, kContent.size());
  bool found_changed = false;
  for (const tauriel::CleanerTargetOutcome& outcome :
       cleanup.items[0].targets) {
    if (outcome.outcome == CleanerOutcome::kSkipped) {
      found_changed = outcome.reason.find("changed") != std::string::npos &&
                      outcome.reason.find("verification: path still exists") !=
                          std::string::npos;
    }
  }
  EXPECT_TRUE(found_changed);
  EXPECT_TRUE(fs::exists(fixture.CustomPath("a.txt")));
  EXPECT_TRUE(fs::exists(fixture.CustomPath("b.txt")));
  EXPECT_FALSE(fs::exists(fixture.CustomPath("c.txt")));
}

TEST(CleanerService, KeepContentDigestDetectsSameSizeSameMtimeChange) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  WriteBinary(fixture.CustomPath("a.txt"), "abcdef");
  WriteBinary(fixture.CustomPath("b.txt"), "abcdef");
  const CleanerScanResult kScan = CleanerService::Scan(
      WithCustom(CleanerCustomMode::kDuplicates, fixture.custom));
  ASSERT_EQ(kScan.items.size(), 1U);
  const std::string kKeep = fixture.CustomPath("a.txt");
  struct stat before{};
  ASSERT_EQ(::stat(kKeep.c_str(), &before), 0);
  WriteBinary(kKeep, "ABCDEF");
  struct timespec times[2]{};
  times[0] = before.st_atim;
  times[1] = before.st_mtim;
  ASSERT_EQ(::utimensat(AT_FDCWD, kKeep.c_str(), times, 0), 0);

  const CleanerCleanupResult kCleanup = CleanerService::Cleanup(
      kScan, {CleanerSelection{.item_index = 0, .keep_path = kKeep}});
  EXPECT_EQ(kCleanup.items[0].outcome, CleanerOutcome::kSkipped);
  EXPECT_EQ(kCleanup.deleted_targets, 0U);
  EXPECT_TRUE(fs::exists(fixture.CustomPath("a.txt")));
  EXPECT_TRUE(fs::exists(fixture.CustomPath("b.txt")));
}

TEST(CleanerService, OldFilesRespectThresholdAndSkipChangedOrSymlink) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  WriteBinary(fixture.CustomPath("old1.bin"), std::string(4000, 'o'));
  WriteBinary(fixture.CustomPath("old2.bin"), std::string(1000, 'p'));
  WriteBinary(fixture.CustomPath("new.bin"), std::string(500, 'n'));
  SetMtimeDaysAgo(fixture.CustomPath("old1.bin"), 100);
  SetMtimeDaysAgo(fixture.CustomPath("old2.bin"), 91);
  SetMtimeDaysAgo(fixture.CustomPath("new.bin"), 10);
  std::error_code ec;
  fs::create_symlink(fixture.CustomPath("old1.bin"),
                     fixture.CustomPath("old-link.bin"), ec);
  ASSERT_FALSE(ec);

  CleanerScanResult scan = CleanerService::Scan(
      WithCustom(CleanerCustomMode::kOldFiles, fixture.custom, 90));
  ASSERT_FALSE(scan.cancelled);
  EXPECT_TRUE(scan.warnings.empty());
  EXPECT_EQ(scan.skipped, 1U);
  ASSERT_EQ(scan.items.size(), 2U);
  EXPECT_EQ(scan.items[0].category, CleanerCategory::kOldFiles);
  EXPECT_EQ(scan.items[0].label, fixture.CustomPath("old1.bin"));
  EXPECT_EQ(scan.items[0].reclaimable_bytes, 4000U);
  EXPECT_GE(scan.items[0].age_days, 90);
  EXPECT_EQ(scan.items[1].label, fixture.CustomPath("old2.bin"));
  ASSERT_EQ(scan.items[0].targets.size(), 1U);
  EXPECT_FALSE(scan.items[0].targets[0].directory);

  WriteBinary(fixture.CustomPath("old2.bin"), "modified old file");
  const CleanerCleanupResult kCleanup = CleanerService::Cleanup(
      scan, {CleanerSelection{.item_index = 0, .keep_path = std::nullopt},
             CleanerSelection{.item_index = 1, .keep_path = std::nullopt}});
  ASSERT_EQ(kCleanup.items.size(), 2U);
  EXPECT_EQ(kCleanup.items[0].outcome, CleanerOutcome::kDeleted);
  EXPECT_EQ(kCleanup.items[1].outcome, CleanerOutcome::kSkipped);
  EXPECT_EQ(kCleanup.deleted_targets, 1U);
  EXPECT_EQ(kCleanup.skipped_targets, 1U);
  EXPECT_EQ(kCleanup.freed_bytes, 4000U);
  EXPECT_FALSE(fs::exists(fixture.CustomPath("old1.bin")));
  EXPECT_TRUE(fs::exists(fixture.CustomPath("old2.bin")));
  EXPECT_TRUE(fs::exists(fixture.CustomPath("new.bin")));
  EXPECT_TRUE(fs::is_symlink(fixture.CustomPath("old-link.bin")));

  const CleanerScanResult kBadAge = CleanerService::Scan(
      WithCustom(CleanerCustomMode::kOldFiles, fixture.custom, 0));
  EXPECT_FALSE(kBadAge.warnings.empty());
  EXPECT_TRUE(kBadAge.items.empty());
}

TEST(CleanerService, OldFoldersCheckNestedContentAndRevalidateSnapshot) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  fs::create_directories(fixture.CustomPath("oldfolder/sub"));
  WriteBinary(fixture.CustomPath("oldfolder/a.bin"), std::string(3000, 'a'));
  WriteBinary(fixture.CustomPath("oldfolder/sub/b.bin"),
              std::string(1000, 'b'));
  SetMtimeDaysAgo(fixture.CustomPath("oldfolder/a.bin"), 100);
  SetMtimeDaysAgo(fixture.CustomPath("oldfolder/sub/b.bin"), 100);
  SetMtimeDaysAgo(fixture.CustomPath("oldfolder/sub"), 100);
  SetMtimeDaysAgo(fixture.CustomPath("oldfolder"), 100);

  fs::create_directories(fixture.CustomPath("newerfolder"));
  WriteBinary(fixture.CustomPath("newerfolder/old.bin"), std::string(500, 'o'));
  WriteBinary(fixture.CustomPath("newerfolder/new.bin"), std::string(100, 'n'));
  SetMtimeDaysAgo(fixture.CustomPath("newerfolder/old.bin"), 100);
  SetMtimeDaysAgo(fixture.CustomPath("newerfolder/new.bin"), 1);
  SetMtimeDaysAgo(fixture.CustomPath("newerfolder"), 1);

  fs::create_directories(fixture.CustomPath("emptyold"));
  SetMtimeDaysAgo(fixture.CustomPath("emptyold"), 100);
  fs::create_directories(fixture.CustomPath("emptynew"));

  fs::create_directories(fixture.CustomPath("badfolder"));
  WriteBinary(fixture.CustomPath("badfolder/old.bin"), std::string(300, 'x'));
  SetMtimeDaysAgo(fixture.CustomPath("badfolder/old.bin"), 100);
  std::error_code ec;
  fs::create_symlink(fixture.CustomPath("badfolder/old.bin"),
                     fixture.CustomPath("badfolder/link"), ec);
  ASSERT_FALSE(ec);

  fs::create_directories(fixture.CustomPath("changingfolder"));
  WriteBinary(fixture.CustomPath("changingfolder/old.bin"),
              std::string(700, 'c'));
  SetMtimeDaysAgo(fixture.CustomPath("changingfolder/old.bin"), 100);
  SetMtimeDaysAgo(fixture.CustomPath("changingfolder"), 100);

  CleanerScanResult scan = CleanerService::Scan(
      WithCustom(CleanerCustomMode::kOldFolders, fixture.custom, 90));
  ASSERT_FALSE(scan.cancelled);
  EXPECT_TRUE(scan.warnings.empty());
  EXPECT_EQ(scan.skipped, 1U);  // badfolder rejected for symlink
  const auto kOldIndex = FindItem(scan, fixture.CustomPath("oldfolder"),
                                  CleanerCategory::kOldFolders);
  const auto kEmptyIndex = FindItem(scan, fixture.CustomPath("emptyold"),
                                    CleanerCategory::kOldFolders);
  const auto kChangingIndex = FindItem(
      scan, fixture.CustomPath("changingfolder"), CleanerCategory::kOldFolders);
  ASSERT_TRUE(kOldIndex.has_value());
  ASSERT_TRUE(kEmptyIndex.has_value());
  ASSERT_TRUE(kChangingIndex.has_value());
  EXPECT_EQ(scan.items[*kOldIndex].file_count, 2U);
  EXPECT_EQ(scan.items[*kOldIndex].reclaimable_bytes, 4000U);
  EXPECT_EQ(scan.items[*kEmptyIndex].reclaimable_bytes, 0U);
  EXPECT_EQ(scan.items[*kEmptyIndex].file_count, 0U);
  EXPECT_EQ(FindItem(scan, fixture.CustomPath("newerfolder"),
                     CleanerCategory::kOldFolders),
            std::nullopt);
  EXPECT_EQ(FindItem(scan, fixture.CustomPath("emptynew"),
                     CleanerCategory::kOldFolders),
            std::nullopt);

  // Add an old file after scan: still all-old, but the snapshot changed.
  WriteBinary(fixture.CustomPath("changingfolder/added.bin"),
              std::string(10, 'q'));
  SetMtimeDaysAgo(fixture.CustomPath("changingfolder/added.bin"), 100);
  const CleanerCleanupResult kCleanup = CleanerService::Cleanup(
      scan,
      {CleanerSelection{.item_index = static_cast<int>(*kOldIndex)},
       CleanerSelection{.item_index = static_cast<int>(*kEmptyIndex)},
       CleanerSelection{.item_index = static_cast<int>(*kChangingIndex)}});
  ASSERT_EQ(kCleanup.items.size(), 3U);
  EXPECT_EQ(kCleanup.deleted_targets, 2U);
  EXPECT_EQ(kCleanup.skipped_targets, 1U);
  EXPECT_EQ(kCleanup.freed_bytes, 4000U);
  EXPECT_FALSE(fs::exists(fixture.CustomPath("oldfolder")));
  EXPECT_FALSE(fs::exists(fixture.CustomPath("emptyold")));
  EXPECT_TRUE(fs::exists(fixture.CustomPath("changingfolder/old.bin")));
  EXPECT_TRUE(fs::exists(fixture.CustomPath("changingfolder/added.bin")));
  EXPECT_TRUE(fs::exists(fixture.CustomPath("newerfolder/new.bin")));
}

TEST(CleanerService, OldFolderCleanupRejectsDirectorySwapDuringSnapshotCheck) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  const std::string kTarget = fixture.CustomPath("oldfolder");
  const std::string kMoved = fixture.root + "/moved-original";
  const std::string kVictim = fixture.root + "/victim-folder";
  constexpr int kFiles = 1000;
  fs::create_directories(kTarget);
  for (int i = 0; i < kFiles; ++i) {
    const std::string kFile = kTarget + "/f" + std::to_string(i) + ".bin";
    WriteBinary(kFile, "old payload");
    SetMtimeDaysAgo(kFile, 100);
  }
  SetMtimeDaysAgo(kTarget, 100);

  const CleanerScanResult kScan = CleanerService::Scan(
      WithCustom(CleanerCustomMode::kOldFolders, fixture.custom, 90));
  ASSERT_FALSE(kScan.cancelled);
  ASSERT_EQ(kScan.items.size(), 1U);
  ASSERT_EQ(kScan.items[0].file_count, static_cast<std::uint64_t>(kFiles));

  std::error_code ec;
  fs::create_directories(kVictim, ec);
  ASSERT_FALSE(ec);
  for (int i = 0; i < kFiles; ++i) {
    const std::string kName = "f" + std::to_string(i) + ".bin";
    fs::create_hard_link(kTarget + "/" + kName, kVictim + "/" + kName, ec);
    ASSERT_FALSE(ec) << ec.message();
  }
  struct stat victim_info{};
  ASSERT_EQ(::lstat(kVictim.c_str(), &victim_info), 0);

  const int kInotify = WatchOpen(kTarget);
  ASSERT_GE(kInotify, 0);
  std::atomic_bool stop{false};
  std::atomic_bool ready{false};
  std::atomic_bool swapped{false};
  std::thread watcher([&] {
    ready.store(true);
    while (!stop.load() && !swapped.load()) {
      pollfd descriptor{};
      descriptor.fd = kInotify;
      descriptor.events = POLLIN;
      const int kReady = ::poll(&descriptor, 1, 10);
      if (kReady <= 0 || (static_cast<unsigned>(descriptor.revents) &
                          static_cast<unsigned>(POLLIN)) == 0) {
        continue;
      }
      std::array<char, 4096> buffer{};
      const ssize_t kRead = ::read(kInotify, buffer.data(), buffer.size());
      if (kRead <= 0) {
        continue;
      }
      bool opened = false;
      std::size_t offset = 0;
      while (offset + sizeof(struct inotify_event) <=
             static_cast<std::size_t>(kRead)) {
        const auto* event = reinterpret_cast<const struct inotify_event*>(
            buffer.data() + offset);
        if ((event->mask & IN_OPEN) != 0) {
          opened = true;
        }
        offset += sizeof(struct inotify_event) + event->len;
      }
      if (!opened || swapped.load()) {
        continue;
      }
      std::error_code rename_error;
      fs::rename(kTarget, kMoved, rename_error);
      if (rename_error) {
        continue;
      }
      fs::rename(kVictim, kTarget, rename_error);
      if (rename_error) {
        fs::rename(kMoved, kTarget, rename_error);
        continue;
      }
      swapped.store(true);
    }
  });
  while (!ready.load()) {
    std::this_thread::yield();
  }
  const CleanerCleanupResult kCleanup =
      CleanerService::Cleanup(kScan, {CleanerSelection{.item_index = 0}});
  stop.store(true);
  watcher.join();
  ::close(kInotify);

  EXPECT_TRUE(swapped.load());
  EXPECT_EQ(kCleanup.deleted_targets, 0U);
  EXPECT_EQ(kCleanup.items[0].outcome, CleanerOutcome::kFailed);
  ASSERT_TRUE(fs::exists(kTarget));
  struct stat target_after{};
  ASSERT_EQ(::lstat(kTarget.c_str(), &target_after), 0);
  EXPECT_EQ(target_after.st_ino, victim_info.st_ino);
  EXPECT_TRUE(fs::exists(kMoved));
  EXPECT_NE(kCleanup.items[0].targets[0].reason.find("changed during removal"),
            std::string::npos);
}

TEST(CleanerService, OldFolderCleanupRejectsNestedSwapDuringSnapshotCheck) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  const std::string kTarget = fixture.CustomPath("oldfolder");
  const std::string kSub = kTarget + "/sub";
  const std::string kMovedSub = fixture.root + "/moved-sub";
  const std::string kCleanSub = fixture.root + "/clean-sub";
  constexpr int kFiles = 1000;
  fs::create_directories(kSub);
  for (int i = 0; i < kFiles; ++i) {
    const std::string kFile = kSub + "/f" + std::to_string(i) + ".bin";
    WriteBinary(kFile, "old payload");
    SetMtimeDaysAgo(kFile, 100);
  }
  SetMtimeDaysAgo(kSub, 100);
  SetMtimeDaysAgo(kTarget, 100);

  const CleanerScanResult kScan = CleanerService::Scan(
      WithCustom(CleanerCustomMode::kOldFolders, fixture.custom, 90));
  ASSERT_FALSE(kScan.cancelled);
  ASSERT_EQ(kScan.items.size(), 1U);
  ASSERT_EQ(kScan.items[0].file_count, static_cast<std::uint64_t>(kFiles));
  struct stat target_before{};
  ASSERT_EQ(::lstat(kTarget.c_str(), &target_before), 0);

  std::error_code ec;
  fs::create_directories(kCleanSub, ec);
  ASSERT_FALSE(ec);
  for (int i = 0; i < kFiles; ++i) {
    const std::string kName = "f" + std::to_string(i) + ".bin";
    fs::create_hard_link(kSub + "/" + kName, kCleanSub + "/" + kName, ec);
    ASSERT_FALSE(ec) << ec.message();
  }

  // Replace the last entry with a fresh inode, then restore only the folder
  // mtime so the scan identity still matches while the snapshot changed.
  struct stat sub_before{};
  ASSERT_EQ(::lstat(kSub.c_str(), &sub_before), 0);
  const std::string kChanged =
      kSub + "/f" + std::to_string(kFiles - 1) + ".bin";
  fs::remove(kChanged, ec);
  ASSERT_FALSE(ec);
  WriteBinary(kChanged, "new payload");
  struct timespec sub_times[2]{};
  sub_times[0] = sub_before.st_atim;
  sub_times[1] = sub_before.st_mtim;
  ASSERT_EQ(::utimensat(AT_FDCWD, kSub.c_str(), sub_times, AT_SYMLINK_NOFOLLOW),
            0);
  struct stat sub_after{};
  ASSERT_EQ(::lstat(kSub.c_str(), &sub_after), 0);
  ASSERT_EQ(sub_after.st_size, sub_before.st_size);

  const int kInotify = WatchOpen(kSub);
  ASSERT_GE(kInotify, 0);
  std::atomic_bool stop{false};
  std::atomic_bool ready{false};
  std::atomic_bool swapped{false};
  std::thread watcher([&] {
    ready.store(true);
    while (!stop.load() && !swapped.load()) {
      pollfd descriptor{};
      descriptor.fd = kInotify;
      descriptor.events = POLLIN;
      const int kReady = ::poll(&descriptor, 1, 10);
      if (kReady <= 0 || (static_cast<unsigned>(descriptor.revents) &
                          static_cast<unsigned>(POLLIN)) == 0) {
        continue;
      }
      std::array<char, 4096> buffer{};
      const ssize_t kRead = ::read(kInotify, buffer.data(), buffer.size());
      if (kRead <= 0) {
        continue;
      }
      bool opened = false;
      std::size_t offset = 0;
      while (offset + sizeof(struct inotify_event) <=
             static_cast<std::size_t>(kRead)) {
        const auto* event = reinterpret_cast<const struct inotify_event*>(
            buffer.data() + offset);
        if ((event->mask & IN_OPEN) != 0) {
          opened = true;
        }
        offset += sizeof(struct inotify_event) + event->len;
      }
      if (!opened || swapped.load()) {
        continue;
      }
      std::error_code rename_error;
      fs::rename(kSub, kMovedSub, rename_error);
      if (rename_error) {
        continue;
      }
      fs::rename(kCleanSub, kSub, rename_error);
      if (rename_error) {
        fs::rename(kMovedSub, kSub, rename_error);
        continue;
      }
      struct timespec restore[2]{};
      restore[0] = target_before.st_atim;
      restore[1] = target_before.st_mtim;
      ::utimensat(AT_FDCWD, kTarget.c_str(), restore, AT_SYMLINK_NOFOLLOW);
      struct stat target_now{};
      if (::lstat(kTarget.c_str(), &target_now) != 0 ||
          target_now.st_ino != target_before.st_ino ||
          target_now.st_size != target_before.st_size ||
          target_now.st_mtim.tv_sec != target_before.st_mtim.tv_sec ||
          target_now.st_mtim.tv_nsec != target_before.st_mtim.tv_nsec) {
        fs::rename(kSub, kCleanSub, rename_error);
        fs::rename(kMovedSub, kSub, rename_error);
        continue;
      }
      swapped.store(true);
    }
  });
  while (!ready.load()) {
    std::this_thread::yield();
  }
  const CleanerCleanupResult kCleanup =
      CleanerService::Cleanup(kScan, {CleanerSelection{.item_index = 0}});
  stop.store(true);
  watcher.join();
  ::close(kInotify);

  EXPECT_TRUE(swapped.load());
  EXPECT_EQ(kCleanup.deleted_targets, 0U);
  EXPECT_EQ(kCleanup.items[0].outcome, CleanerOutcome::kSkipped);
  EXPECT_TRUE(fs::exists(kTarget));
  EXPECT_TRUE(fs::exists(kTarget + "/sub/f0.bin"));
}

TEST(CleanerService, CustomRootRulesAndProtectedPaths) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  fs::create_directories(fixture.home + "/docs");
  WriteBinary(fixture.home + "/docs/a.txt", "same");
  WriteBinary(fixture.home + "/docs/b.txt", "same");
  WriteBinary(fixture.external + "/a.txt", "outside");
  WriteBinary(fixture.external + "/b.txt", "outside");

  for (const std::string& bad :
       {fixture.home, std::string("/"), std::string("/etc"),
        std::string("/tmp"), fixture.root, fixture.root + "/missing"}) {
    const CleanerScanResult kScan =
        CleanerService::Scan(WithCustom(CleanerCustomMode::kDuplicates, bad));
    EXPECT_FALSE(kScan.warnings.empty()) << bad;
    EXPECT_TRUE(kScan.items.empty()) << bad;
  }

  const CleanerScanResult kHomeDocs = CleanerService::Scan(
      WithCustom(CleanerCustomMode::kDuplicates, fixture.home + "/docs"));
  EXPECT_TRUE(kHomeDocs.warnings.empty());
  ASSERT_EQ(kHomeDocs.items.size(), 1U);

  const CleanerScanResult kExternal = CleanerService::Scan(
      WithCustom(CleanerCustomMode::kDuplicates, fixture.external));
  EXPECT_TRUE(kExternal.warnings.empty());
  ASSERT_EQ(kExternal.items.size(), 1U);

  const std::string kUnowned = fixture.root + "/unowned";
  std::error_code ec;
  fs::create_directories(kUnowned, ec);
  ASSERT_FALSE(ec);
  if (::geteuid() == 0 && ::chown(kUnowned.c_str(), 12345, 12345) == 0) {
    const CleanerScanResult kUnownedScan = CleanerService::Scan(
        WithCustom(CleanerCustomMode::kDuplicates, kUnowned));
    EXPECT_FALSE(kUnownedScan.warnings.empty());
    EXPECT_TRUE(kUnownedScan.items.empty());
  }
}

TEST(CleanerService, MissingEnvironmentAndOverlappingRootsAreHonest) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  fs::create_directories(fixture.CachePath("sub"));
  WriteBinary(fixture.CachePath("sub/a.txt"), "same");
  WriteBinary(fixture.CachePath("sub/b.txt"), "same");

  CleanerScanOptions overlap;
  overlap.include_app_cache = true;
  overlap.custom_root = fixture.CachePath("sub");
  const CleanerScanResult kOverlap = CleanerService::Scan(overlap);
  EXPECT_FALSE(kOverlap.warnings.empty());
  EXPECT_TRUE(kOverlap.items.empty());

  {
    EnvVarGuard no_home("HOME", std::nullopt);
    EnvVarGuard no_cache("XDG_CACHE_HOME", std::nullopt);
    EnvVarGuard no_data("XDG_DATA_HOME", std::nullopt);
    CleanerScanOptions options;
    options.include_app_cache = true;
    options.include_trash = true;
    const CleanerScanResult kMissing = CleanerService::Scan(options);
    EXPECT_GE(kMissing.warnings.size(), 2U);
    EXPECT_TRUE(kMissing.items.empty());
  }

  const std::string kMissingCache = fixture.root + "/no-cache";
  {
    EnvVarGuard missing_cache("XDG_CACHE_HOME", kMissingCache);
    CleanerScanOptions options;
    options.include_app_cache = true;
    const CleanerScanResult kScan = CleanerService::Scan(options);
    EXPECT_FALSE(kScan.warnings.empty());
    EXPECT_TRUE(kScan.items.empty());
  }
  const std::string kFileCache = fixture.root + "/cache-file";
  WriteTextFile(kFileCache, "not a folder");
  {
    EnvVarGuard file_cache("XDG_CACHE_HOME", kFileCache);
    CleanerScanOptions options;
    options.include_app_cache = true;
    const CleanerScanResult kScan = CleanerService::Scan(options);
    EXPECT_FALSE(kScan.warnings.empty());
    EXPECT_TRUE(kScan.items.empty());
  }
}

TEST(CleanerService, PathSafetyRejectsForgedTargetsAndSymlinkParents) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  WriteBinary(fixture.CachePath("real.bin"), "real cache");
  CleanerScanOptions cache_options;
  cache_options.include_app_cache = true;
  CleanerScanResult cache_scan = CleanerService::Scan(cache_options);
  ASSERT_EQ(cache_scan.items.size(), 1U);
  const std::string kVictim = fixture.root + "/victim.bin";
  WriteBinary(kVictim, "victim");
  struct stat victim_info{};
  ASSERT_EQ(::lstat(kVictim.c_str(), &victim_info), 0);
  cache_scan.items[0].targets[0].path = kVictim;
  cache_scan.items[0].targets[0].identity.device =
      static_cast<std::uint64_t>(victim_info.st_dev);
  cache_scan.items[0].targets[0].identity.inode =
      static_cast<std::uint64_t>(victim_info.st_ino);
  CleanerCleanupResult cleanup =
      CleanerService::Cleanup(cache_scan, {CleanerSelection{.item_index = 0}});
  EXPECT_EQ(cleanup.deleted_targets, 0U);
  EXPECT_EQ(cleanup.items[0].outcome, CleanerOutcome::kSkipped);
  EXPECT_NE(cleanup.items[0].targets[0].reason.find("verification:"),
            std::string::npos);
  EXPECT_TRUE(fs::exists(kVictim));

  cache_scan.items[0].targets[0].path = fixture.cache + "/../victim.bin";
  cleanup =
      CleanerService::Cleanup(cache_scan, {CleanerSelection{.item_index = 0}});
  EXPECT_EQ(cleanup.deleted_targets, 0U);
  EXPECT_NE(cleanup.items[0].targets[0].reason.find("verification:"),
            std::string::npos);
  EXPECT_TRUE(fs::exists(kVictim));
  EXPECT_TRUE(fs::exists(fixture.CachePath("real.bin")));

  fs::create_directories(fixture.CustomPath("inside"));
  WriteBinary(fixture.CustomPath("inside/a.txt"), "old");
  SetMtimeDaysAgo(fixture.CustomPath("inside/a.txt"), 100);
  CleanerScanResult old_scan = CleanerService::Scan(
      WithCustom(CleanerCustomMode::kOldFiles, fixture.custom, 90));
  ASSERT_EQ(old_scan.items.size(), 1U);
  fs::create_directories(fixture.root + "/outside");
  WriteBinary(fixture.root + "/outside/a.txt", "old");
  SetMtimeDaysAgo(fixture.root + "/outside/a.txt", 100);
  struct stat outside_info{};
  ASSERT_EQ(::lstat((fixture.root + "/outside/a.txt").c_str(), &outside_info),
            0);
  std::error_code ec;
  fs::remove_all(fixture.CustomPath("inside"), ec);
  ASSERT_FALSE(ec);
  fs::create_directory_symlink(fixture.root + "/outside",
                               fixture.CustomPath("inside"), ec);
  ASSERT_FALSE(ec);
  old_scan.items[0].targets[0].path = fixture.CustomPath("inside/a.txt");
  old_scan.items[0].targets[0].identity = tauriel::CleanerFileIdentity{
      .device = static_cast<std::uint64_t>(outside_info.st_dev),
      .inode = static_cast<std::uint64_t>(outside_info.st_ino),
      .size = 3,
      .mtime_sec = static_cast<std::int64_t>(outside_info.st_mtim.tv_sec),
      .mtime_nsec = static_cast<std::int64_t>(outside_info.st_mtim.tv_nsec),
  };
  cleanup =
      CleanerService::Cleanup(old_scan, {CleanerSelection{.item_index = 0}});
  EXPECT_EQ(cleanup.deleted_targets, 0U);
  EXPECT_EQ(cleanup.items[0].outcome, CleanerOutcome::kSkipped);
  EXPECT_NE(cleanup.items[0].targets[0].reason.find(
                "target parent is a symlink or unstable"),
            std::string::npos);
  EXPECT_NE(cleanup.items[0].targets[0].reason.find("verification:"),
            std::string::npos);
  EXPECT_TRUE(fs::exists(fixture.root + "/outside/a.txt"));

  CleanerScanResult forged_root;
  forged_root.canonical_custom_root = "/etc";
  tauriel::CleanerItem item;
  item.category = CleanerCategory::kOldFiles;
  item.label = "/etc/tauriel-should-not-exist";
  tauriel::CleanerTarget target;
  target.path = "/etc/tauriel-should-not-exist";
  item.targets.push_back(target);
  forged_root.items.push_back(item);
  cleanup =
      CleanerService::Cleanup(forged_root, {CleanerSelection{.item_index = 0}});
  EXPECT_EQ(cleanup.deleted_targets, 0U);
  EXPECT_EQ(cleanup.items[0].outcome, CleanerOutcome::kFailed);
  EXPECT_NE(cleanup.items[0].targets[0].reason.find("verification:"),
            std::string::npos);
}

TEST(CleanerService,
     TargetSymlinkSwapAndTypeChangeAreRejectedWithVerification) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  WriteBinary(fixture.CustomPath("old.bin"), "original old file");
  SetMtimeDaysAgo(fixture.CustomPath("old.bin"), 100);
  CleanerScanResult old_scan = CleanerService::Scan(
      WithCustom(CleanerCustomMode::kOldFiles, fixture.custom, 90));
  ASSERT_EQ(old_scan.items.size(), 1U);
  const std::string kVictim = fixture.root + "/victim-target.bin";
  WriteBinary(kVictim, "victim survives");
  std::error_code ec;
  fs::remove(fixture.CustomPath("old.bin"), ec);
  ASSERT_FALSE(ec);
  fs::create_symlink(kVictim, fixture.CustomPath("old.bin"), ec);
  ASSERT_FALSE(ec);
  CleanerCleanupResult cleanup =
      CleanerService::Cleanup(old_scan, {CleanerSelection{.item_index = 0}});
  EXPECT_EQ(cleanup.deleted_targets, 0U);
  EXPECT_EQ(cleanup.items[0].outcome, CleanerOutcome::kSkipped);
  EXPECT_NE(cleanup.items[0].targets[0].reason.find("target is a symlink"),
            std::string::npos);
  EXPECT_NE(cleanup.items[0].targets[0].reason.find(
                "verification: path still exists"),
            std::string::npos);
  EXPECT_TRUE(fs::exists(kVictim));
  EXPECT_TRUE(fs::is_symlink(fixture.CustomPath("old.bin")));

  WriteBinary(fixture.CachePath("change.bin"), "cache file");
  CleanerScanOptions cache_options;
  cache_options.include_app_cache = true;
  CleanerScanResult cache_scan = CleanerService::Scan(cache_options);
  ASSERT_EQ(cache_scan.items.size(), 1U);
  fs::remove(fixture.CachePath("change.bin"), ec);
  ASSERT_FALSE(ec);
  fs::create_directories(fixture.CachePath("change.bin"), ec);
  ASSERT_FALSE(ec);
  cleanup =
      CleanerService::Cleanup(cache_scan, {CleanerSelection{.item_index = 0}});
  EXPECT_EQ(cleanup.deleted_targets, 0U);
  EXPECT_NE(cleanup.items[0].targets[0].reason.find("target type changed"),
            std::string::npos);
  EXPECT_NE(cleanup.items[0].targets[0].reason.find(
                "verification: path still exists"),
            std::string::npos);
  EXPECT_TRUE(fs::is_directory(fixture.CachePath("change.bin")));
}

TEST(CleanerService, PreCancelledScanAndCleanupReturnPartialState) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  WriteBinary(fixture.CachePath("cached.bin"), std::string(777, 'c'));
  CleanerScanOptions options;
  options.include_app_cache = true;
  std::atomic_bool cancel{true};
  const CleanerScanResult kCancelledScan =
      CleanerService::Scan(options, &cancel);
  EXPECT_TRUE(kCancelledScan.cancelled);
  EXPECT_TRUE(kCancelledScan.items.empty());

  cancel.store(false);
  const CleanerScanResult kScan = CleanerService::Scan(options);
  ASSERT_EQ(kScan.items.size(), 1U);
  cancel.store(true);
  const CleanerCleanupResult kCancelledCleanup = CleanerService::Cleanup(
      kScan, {CleanerSelection{.item_index = 0}}, &cancel);
  EXPECT_TRUE(kCancelledCleanup.cancelled);
  EXPECT_EQ(kCancelledCleanup.deleted_targets, 0U);
  EXPECT_EQ(kCancelledCleanup.skipped_targets, 1U);
  EXPECT_EQ(kCancelledCleanup.items[0].outcome, CleanerOutcome::kSkipped);
  EXPECT_TRUE(fs::exists(fixture.CachePath("cached.bin")));

  WriteBinary(fixture.CustomPath("a.txt"), "dup");
  WriteBinary(fixture.CustomPath("b.txt"), "dup");
  const CleanerScanResult kDupScan = CleanerService::Scan(
      WithCustom(CleanerCustomMode::kDuplicates, fixture.custom));
  ASSERT_EQ(kDupScan.items.size(), 1U);
  const CleanerCleanupResult kDupCancel = CleanerService::Cleanup(
      kDupScan,
      {CleanerSelection{.item_index = 0,
                        .keep_path = fixture.CustomPath("a.txt")}},
      &cancel);
  EXPECT_TRUE(kDupCancel.cancelled);
  EXPECT_EQ(kDupCancel.deleted_targets, 0U);
  EXPECT_EQ(kDupCancel.skipped_targets, 1U);
  EXPECT_TRUE(fs::exists(fixture.CustomPath("a.txt")));
  EXPECT_TRUE(fs::exists(fixture.CustomPath("b.txt")));
}

TEST(CleanerService, LogFailureIsReportedWithoutBlockingCleanup) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  WriteBinary(fixture.CachePath("cached.bin"), "log test");
  CleanerScanOptions options;
  options.include_app_cache = true;
  const CleanerScanResult kScan = CleanerService::Scan(options);
  ASSERT_EQ(kScan.items.size(), 1U);
  const std::string kStateFile = fixture.root + "/state-is-a-file";
  WriteTextFile(kStateFile, "x");
  EnvVarGuard bad_state("XDG_STATE_HOME", kStateFile);
  const CleanerCleanupResult kCleanup =
      CleanerService::Cleanup(kScan, {CleanerSelection{.item_index = 0}});
  EXPECT_EQ(kCleanup.deleted_targets, 1U);
  EXPECT_FALSE(kCleanup.log_warning.empty());
  EXPECT_FALSE(fs::exists(fixture.CachePath("cached.bin")));
}

TEST(CleanerService, ScanReportsInitialMonotonicAndFinalProgress) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  WriteBinary(fixture.CachePath("cached.bin"), "progress");
  ASSERT_TRUE(fs::create_directories(fixture.CachePath("dir")));
  WriteBinary(fixture.CachePath("dir/inner.bin"), "inner");
  CleanerScanOptions options;
  options.include_app_cache = true;
  std::vector<tauriel::CleanerProgress> events;
  const CleanerScanResult kScan = CleanerService::Scan(
      options, nullptr, [&events](const tauriel::CleanerProgress& progress) {
        events.push_back(progress);
      });
  ASSERT_FALSE(kScan.items.empty());
  ASSERT_GE(events.size(), 2U);
  EXPECT_EQ(events.front().phase, tauriel::CleanerPhase::kScanning);
  EXPECT_EQ(events.front().completed, 0U);
  EXPECT_EQ(events.front().total, 0U);
  std::uint64_t last = 0;
  for (const tauriel::CleanerProgress& event : events) {
    EXPECT_EQ(event.phase, tauriel::CleanerPhase::kScanning);
    EXPECT_EQ(event.total, 0U);
    EXPECT_GE(event.completed, last);
    last = event.completed;
  }
  EXPECT_GT(events.back().completed, 0U);
  EXPECT_FALSE(events.back().current_path.empty());
}

TEST(CleanerService, CleanupProgressCountsDeleteTargetsAndHandlesMissingKeep) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  WriteBinary(fixture.CustomPath("a.txt"), "dup");
  WriteBinary(fixture.CustomPath("b.txt"), "dup");
  WriteBinary(fixture.CustomPath("c.txt"), "dup");
  const CleanerScanResult kScan = CleanerService::Scan(
      WithCustom(CleanerCustomMode::kDuplicates, fixture.custom));
  ASSERT_EQ(kScan.items.size(), 1U);
  std::vector<tauriel::CleanerProgress> events;
  const CleanerCleanupResult kCleanup = CleanerService::Cleanup(
      kScan,
      {CleanerSelection{.item_index = 0,
                        .keep_path = fixture.CustomPath("a.txt")}},
      nullptr, [&events](const tauriel::CleanerProgress& progress) {
        events.push_back(progress);
      });
  ASSERT_GE(events.size(), 2U);
  EXPECT_EQ(events.front().phase, tauriel::CleanerPhase::kCleaning);
  EXPECT_EQ(events.front().completed, 0U);
  EXPECT_EQ(events.front().total, 2U);
  std::uint64_t last = 0;
  for (const tauriel::CleanerProgress& event : events) {
    EXPECT_EQ(event.phase, tauriel::CleanerPhase::kCleaning);
    EXPECT_EQ(event.total, 2U);
    EXPECT_GE(event.completed, last);
    last = event.completed;
  }
  EXPECT_EQ(kCleanup.deleted_targets, 2U);
  EXPECT_EQ(events.back().completed, events.back().total);
  EXPECT_FALSE(events.back().current_path.empty());
  EXPECT_TRUE(fs::exists(fixture.CustomPath("a.txt")));

  std::vector<tauriel::CleanerProgress> cancel_events;
  std::atomic_bool cancel{true};
  const CleanerCleanupResult kCancelled = CleanerService::Cleanup(
      kScan, {CleanerSelection{.item_index = 0}}, &cancel,
      [&cancel_events](const tauriel::CleanerProgress& progress) {
        cancel_events.push_back(progress);
      });
  EXPECT_TRUE(kCancelled.cancelled);
  ASSERT_FALSE(cancel_events.empty());
  EXPECT_LE(cancel_events.back().completed, cancel_events.back().total);
}

TEST(CleanerService, ScanCapsItemsAndReportsTruncation) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  for (int i = 0; i < 1005; ++i) {
    WriteBinary(fixture.CachePath("file-" + std::to_string(i) + ".bin"), "x");
  }
  CleanerScanOptions options;
  options.include_app_cache = true;
  const CleanerScanResult kScan = CleanerService::Scan(options);
  EXPECT_TRUE(kScan.truncated);
  EXPECT_EQ(kScan.items.size(), 1000U);
  EXPECT_FALSE(kScan.warnings.empty());
  EXPECT_NE(kScan.warnings.back().find("truncated"), std::string::npos);
}

TEST(CleanerService, ScanCapsDuplicateTargetsAndTrimsGroup) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  for (int i = 0; i < 2003; ++i) {
    WriteBinary(fixture.CustomPath("dup-" + std::to_string(i) + ".txt"), "dup");
  }
  const CleanerScanResult kScan = CleanerService::Scan(
      WithCustom(CleanerCustomMode::kDuplicates, fixture.custom));
  EXPECT_TRUE(kScan.truncated);
  std::uint64_t targets = 0;
  for (const tauriel::CleanerItem& item : kScan.items) {
    targets += item.targets.size();
  }
  EXPECT_EQ(targets, 2000U);
  ASSERT_FALSE(kScan.items.empty());
  EXPECT_GE(kScan.items[0].targets.size(), 2U);
  EXPECT_EQ(kScan.items[0].copy_count, kScan.items[0].targets.size());
  EXPECT_EQ(kScan.items[0].reclaimable_bytes,
            kScan.items[0].targets[0].bytes * (kScan.items[0].copy_count - 1));
}

TEST(CleanerService, ScanWarningsAreCappedAndCountOmitted) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  CreateDeepTree(fixture.custom, 25);
  const CleanerScanResult kScan = CleanerService::Scan(
      WithCustom(CleanerCustomMode::kDuplicates, fixture.custom));
  EXPECT_FALSE(kScan.truncated);
  EXPECT_EQ(kScan.warnings.size(), 20U);
  EXPECT_EQ(kScan.omitted_warnings, 5U);
  for (const std::string& warning : kScan.warnings) {
    EXPECT_NE(warning.find("folder depth limit reached"), std::string::npos);
  }
}

TEST(CleanerService, ScanTruncationReplacesLastWarningWhenFull) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  for (int i = 0; i < 1005; ++i) {
    WriteBinary(fixture.CachePath("file-" + std::to_string(i) + ".bin"), "x");
  }
  CreateDeepTree(fixture.custom, 25);
  CleanerScanOptions options =
      WithCustom(CleanerCustomMode::kDuplicates, fixture.custom);
  options.include_app_cache = true;
  const CleanerScanResult kScan = CleanerService::Scan(options);
  EXPECT_TRUE(kScan.truncated);
  EXPECT_EQ(kScan.warnings.size(), 20U);
  EXPECT_EQ(kScan.omitted_warnings, 6U);
  EXPECT_EQ(kScan.warnings.back(), "scan results truncated");
}

TEST(CleanerService, CancellingRecursiveDeleteReportsPartialAndSkipsLater) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  fs::create_directories(fixture.CachePath("a-big"));
  fs::create_directories(fixture.CachePath("z-later"));
  constexpr int kFileCount = 10000;
  for (int i = 0; i < kFileCount; ++i) {
    const std::string kName = "f-" +
                              std::string(5 - std::to_string(i).size(), '0') +
                              std::to_string(i);
    WriteBinary(fixture.CachePath("a-big/" + kName), "x");
  }
  WriteBinary(fixture.CachePath("z-later/keep.bin"), "keep");
  CleanerScanOptions options;
  options.include_app_cache = true;
  const CleanerScanResult kScan = CleanerService::Scan(options);
  ASSERT_EQ(kScan.items.size(), 2U);
  EXPECT_EQ(kScan.items[0].label, fixture.CachePath("a-big"));
  EXPECT_EQ(kScan.items[1].label, fixture.CachePath("z-later"));

  const std::string kFirst = fixture.CachePath("a-big/f-00000");
  std::atomic_bool cancel{false};
  std::atomic_bool stop{false};
  std::atomic_bool ready{false};
  std::thread watcher([&] {
    ready.store(true);
    while (!stop.load()) {
      struct stat info{};
      if (::lstat(kFirst.c_str(), &info) != 0) {
        cancel.store(true);
        break;
      }
      std::this_thread::yield();
    }
  });
  while (!ready.load()) {
    std::this_thread::yield();
  }
  const CleanerCleanupResult kCleanup = CleanerService::Cleanup(
      kScan,
      {CleanerSelection{.item_index = 0}, CleanerSelection{.item_index = 1}},
      &cancel);
  stop.store(true);
  watcher.join();
  EXPECT_TRUE(kCleanup.cancelled);
  ASSERT_EQ(kCleanup.items.size(), 2U);
  ASSERT_EQ(kCleanup.items[0].targets.size(), 1U);
  EXPECT_EQ(kCleanup.items[0].targets[0].outcome, CleanerOutcome::kPartial);
  EXPECT_EQ(kCleanup.items[0].targets[0].reason.rfind("cancelled", 0), 0U);
  EXPECT_NE(kCleanup.items[0].targets[0].reason.find(
                "verification: path still exists"),
            std::string::npos);
  EXPECT_EQ(kCleanup.items[1].outcome, CleanerOutcome::kSkipped);
  EXPECT_EQ(kCleanup.items[1].targets[0].reason.rfind("cancelled", 0), 0U);
  EXPECT_EQ(kCleanup.deleted_targets, 0U);
  EXPECT_EQ(kCleanup.partial_targets, 1U);
  EXPECT_EQ(kCleanup.skipped_targets, 1U);
  EXPECT_TRUE(fs::exists(fixture.CachePath("a-big")));
  EXPECT_FALSE(fs::exists(kFirst));
  EXPECT_TRUE(fs::exists(fixture.CachePath("z-later/keep.bin")));
}

TEST(CleanerService,
     CancellingDuplicateScanDuringHashingStopsWithPartialState) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  constexpr std::uint64_t kSize = 64ULL * 1024 * 1024;
  WriteSparseFile(fixture.CustomPath("a.bin"), kSize);
  WriteSparseFile(fixture.CustomPath("b.bin"), kSize);
  const int kInotify = WatchOpen(fixture.CustomPath("a.bin"));
  ASSERT_GE(kInotify, 0);
  std::atomic_bool cancel{false};
  std::atomic_bool stop{false};
  std::atomic_bool ready{false};
  std::atomic_bool triggered{false};
  std::thread watcher([&] {
    ready.store(true);
    while (!stop.load() && !triggered.load()) {
      pollfd descriptor{};
      descriptor.fd = kInotify;
      descriptor.events = POLLIN;
      const int kReady = ::poll(&descriptor, 1, 10);
      if (kReady > 0 && (static_cast<unsigned>(descriptor.revents) &
                         static_cast<unsigned>(POLLIN)) != 0) {
        std::array<char, 4096> buffer{};
        const ssize_t kRead = ::read(kInotify, buffer.data(), buffer.size());
        if (kRead > 0) {
          cancel.store(true);
          triggered.store(true);
        }
      }
    }
  });
  while (!ready.load()) {
    std::this_thread::yield();
  }
  const CleanerScanResult kScan = CleanerService::Scan(
      WithCustom(CleanerCustomMode::kDuplicates, fixture.custom), &cancel);
  stop.store(true);
  watcher.join();
  ::close(kInotify);
  EXPECT_TRUE(triggered.load());
  EXPECT_TRUE(kScan.cancelled);
  EXPECT_TRUE(kScan.items.empty());
}

TEST(CleanerService, ManagedRootsRejectProtectedHomeAndAncestorPaths) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  WriteTextFile(fixture.home + "/notes.txt", "keep me");

  for (const std::string& bad_cache :
       {std::string("/etc"), fixture.home, fixture.root}) {
    EnvVarGuard bad_cache_env("XDG_CACHE_HOME", bad_cache);
    CleanerScanOptions options;
    options.include_app_cache = true;
    const CleanerScanResult kScan = CleanerService::Scan(options);
    EXPECT_FALSE(kScan.warnings.empty()) << bad_cache;
    EXPECT_TRUE(kScan.items.empty()) << bad_cache;
  }
  EXPECT_TRUE(fs::exists(fixture.home + "/notes.txt"));

  std::error_code ec;
  fs::create_directories(fixture.home + "/files", ec);
  ASSERT_FALSE(ec);
  WriteTextFile(fixture.home + "/files/stale.bin", "keep me too");
  fs::create_directory_symlink(fixture.home, fixture.data + "/Trash", ec);
  ASSERT_FALSE(ec);
  CleanerScanOptions trash_options;
  trash_options.include_trash = true;
  const CleanerScanResult kTrashScan = CleanerService::Scan(trash_options);
  EXPECT_FALSE(kTrashScan.warnings.empty());
  EXPECT_TRUE(kTrashScan.items.empty());
  EXPECT_TRUE(fs::exists(fixture.home + "/files/stale.bin"));
}

TEST(CleanerService, CleanupLogRejectsSymlinkFifoAndSecuresExistingLog) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  CleanerScanOptions options;
  options.include_app_cache = true;

  WriteBinary(fixture.CachePath("one.bin"), "one");
  const CleanerScanResult kFirstScan = CleanerService::Scan(options);
  ASSERT_EQ(kFirstScan.items.size(), 1U);
  const std::string kVictimDir = fixture.root + "/victim-log-dir";
  std::error_code ec;
  fs::create_directories(kVictimDir, ec);
  ASSERT_FALSE(ec);
  ASSERT_EQ(::chmod(kVictimDir.c_str(), 0750), 0);
  const std::string kLogDir = fixture.state + "/tauriel";
  fs::create_directory_symlink(kVictimDir, kLogDir, ec);
  ASSERT_FALSE(ec);
  const CleanerCleanupResult kSymlinkCleanup =
      CleanerService::Cleanup(kFirstScan, {CleanerSelection{.item_index = 0}});
  EXPECT_EQ(kSymlinkCleanup.deleted_targets, 1U);
  EXPECT_FALSE(kSymlinkCleanup.log_warning.empty());
  EXPECT_FALSE(fs::exists(kVictimDir + "/cleaner.log"));
  struct stat victim_stat{};
  ASSERT_EQ(::stat(kVictimDir.c_str(), &victim_stat), 0);
  EXPECT_EQ(victim_stat.st_mode & 0777, 0750U);

  fs::remove(kLogDir, ec);
  ASSERT_FALSE(ec);
  fs::create_directories(kLogDir, ec);
  ASSERT_FALSE(ec);
  const std::string kLogPath = kLogDir + "/cleaner.log";
  WriteTextFile(kLogPath, "existing\n");
  ASSERT_EQ(::chmod(kLogPath.c_str(), 0644), 0);
  WriteBinary(fixture.CachePath("two.bin"), "two");
  const CleanerScanResult kSecondScan = CleanerService::Scan(options);
  ASSERT_EQ(kSecondScan.items.size(), 1U);
  const CleanerCleanupResult kModeCleanup =
      CleanerService::Cleanup(kSecondScan, {CleanerSelection{.item_index = 0}});
  EXPECT_TRUE(kModeCleanup.log_warning.empty());
  ASSERT_EQ(::stat(kLogPath.c_str(), &victim_stat), 0);
  EXPECT_EQ(victim_stat.st_mode & 0777, 0600U);
  const std::string kLog = ReadFile(kLogPath);
  EXPECT_NE(kLog.find("existing\n"), std::string::npos);
  EXPECT_NE(kLog.find(fixture.CachePath("two.bin")), std::string::npos);

  ASSERT_EQ(::unlink(kLogPath.c_str()), 0);
  ASSERT_EQ(::mkfifo(kLogPath.c_str(), 0600), 0);
  const int kReader =
      ::open(kLogPath.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
  ASSERT_GE(kReader, 0);
  WriteBinary(fixture.CachePath("three.bin"), "three");
  const CleanerScanResult kThirdScan = CleanerService::Scan(options);
  ASSERT_EQ(kThirdScan.items.size(), 1U);
  const CleanerCleanupResult kFifoCleanup =
      CleanerService::Cleanup(kThirdScan, {CleanerSelection{.item_index = 0}});
  ::close(kReader);
  EXPECT_EQ(kFifoCleanup.deleted_targets, 1U);
  EXPECT_FALSE(kFifoCleanup.log_warning.empty());
  EXPECT_NE(kFifoCleanup.log_warning.find("not a regular file"),
            std::string::npos);
}

TEST(CleanerService, DuplicateCleanupStopsWhenKeepCopyDisappearsMidGroup) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  constexpr std::uint64_t kSize = 64ULL * 1024 * 1024;
  const std::string kKeep = fixture.CustomPath("a.bin");
  const std::string kSecond = fixture.CustomPath("b.bin");
  const std::string kThird = fixture.CustomPath("c.bin");
  for (const std::string& path : {kKeep, kSecond, kThird}) {
    WriteSparseFile(path, kSize);
  }
  const CleanerScanResult kScan = CleanerService::Scan(
      WithCustom(CleanerCustomMode::kDuplicates, fixture.custom));
  ASSERT_FALSE(kScan.cancelled);
  ASSERT_EQ(kScan.items.size(), 1U);
  ASSERT_EQ(kScan.items[0].targets.size(), 3U);

  const int kInotify = WatchOpen(kThird);
  ASSERT_GE(kInotify, 0);
  std::atomic_bool stop{false};
  std::atomic_bool ready{false};
  std::atomic_bool removed{false};
  std::thread watcher([&] {
    ready.store(true);
    while (!stop.load() && !removed.load()) {
      pollfd descriptor{};
      descriptor.fd = kInotify;
      descriptor.events = POLLIN;
      const int kReady = ::poll(&descriptor, 1, 10);
      if (kReady > 0 && (static_cast<unsigned>(descriptor.revents) &
                         static_cast<unsigned>(POLLIN)) != 0) {
        std::array<char, 4096> buffer{};
        const ssize_t kRead = ::read(kInotify, buffer.data(), buffer.size());
        if (kRead > 0) {
          std::error_code ec;
          fs::remove(kKeep, ec);
          removed.store(!ec && !fs::exists(kKeep));
        }
      }
    }
  });
  while (!ready.load()) {
    std::this_thread::yield();
  }
  const CleanerCleanupResult kCleanup = CleanerService::Cleanup(
      kScan, {CleanerSelection{.item_index = 0, .keep_path = kKeep}});
  stop.store(true);
  watcher.join();
  ::close(kInotify);

  EXPECT_TRUE(removed.load());
  EXPECT_FALSE(kCleanup.cancelled);
  EXPECT_EQ(kCleanup.items[0].outcome, CleanerOutcome::kPartial);
  EXPECT_EQ(kCleanup.deleted_targets, 1U);
  EXPECT_EQ(kCleanup.skipped_targets, 1U);
  EXPECT_TRUE(fs::exists(kThird));
  EXPECT_FALSE(fs::exists(kSecond));
  bool found_keep_reason = false;
  for (const tauriel::CleanerTargetOutcome& outcome :
       kCleanup.items[0].targets) {
    if (outcome.path == kThird) {
      EXPECT_EQ(outcome.outcome, CleanerOutcome::kSkipped);
      found_keep_reason = outcome.reason.find("keep copy") != std::string::npos;
    }
  }
  EXPECT_TRUE(found_keep_reason);
}

TEST(CleanerService, DuplicateCleanupStopsWhenKeepContentChangesMidGroup) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  constexpr std::uint64_t kSize = 128ULL * 1024 * 1024;
  const std::string kKeep = fixture.CustomPath("a.bin");
  const std::string kSecond = fixture.CustomPath("b.bin");
  const std::string kThird = fixture.CustomPath("c.bin");
  for (const std::string& path : {kKeep, kSecond, kThird}) {
    WriteSparseFile(path, kSize);
  }
  const CleanerScanResult kScan = CleanerService::Scan(
      WithCustom(CleanerCustomMode::kDuplicates, fixture.custom));
  ASSERT_FALSE(kScan.cancelled);
  ASSERT_EQ(kScan.items.size(), 1U);
  ASSERT_EQ(kScan.items[0].targets.size(), 3U);
  struct stat keep_before{};
  ASSERT_EQ(::stat(kKeep.c_str(), &keep_before), 0);

  const int kInotify = WatchOpen(kThird);
  ASSERT_GE(kInotify, 0);
  std::atomic_bool stop{false};
  std::atomic_bool ready{false};
  std::atomic_bool changed{false};
  std::thread watcher([&] {
    ready.store(true);
    while (!stop.load() && !changed.load()) {
      pollfd descriptor{};
      descriptor.fd = kInotify;
      descriptor.events = POLLIN;
      const int kReady = ::poll(&descriptor, 1, 10);
      if (kReady > 0 && (static_cast<unsigned>(descriptor.revents) &
                         static_cast<unsigned>(POLLIN)) != 0) {
        std::array<char, 4096> buffer{};
        const ssize_t kRead = ::read(kInotify, buffer.data(), buffer.size());
        if (kRead > 0) {
          const int kFd = ::open(kKeep.c_str(), O_WRONLY | O_CLOEXEC);
          if (kFd >= 0) {
            const char kReplacement = 'x';
            const ssize_t kWrote = ::pwrite(kFd, &kReplacement, 1, 0);
            struct timespec times[2]{};
            times[0] = keep_before.st_atim;
            times[1] = keep_before.st_mtim;
            const int kTouched = ::futimens(kFd, times);
            ::close(kFd);
            changed.store(kWrote == 1 && kTouched == 0);
          }
        }
      }
    }
  });
  while (!ready.load()) {
    std::this_thread::yield();
  }
  const CleanerCleanupResult kCleanup = CleanerService::Cleanup(
      kScan, {CleanerSelection{.item_index = 0, .keep_path = kKeep}});
  stop.store(true);
  watcher.join();
  ::close(kInotify);

  EXPECT_TRUE(changed.load());
  EXPECT_FALSE(kCleanup.cancelled);
  EXPECT_EQ(kCleanup.deleted_targets, 1U);
  EXPECT_EQ(kCleanup.skipped_targets, 1U);
  EXPECT_EQ(kCleanup.items[0].outcome, CleanerOutcome::kPartial);
  EXPECT_FALSE(fs::exists(kSecond));
  EXPECT_TRUE(fs::exists(kThird));
  EXPECT_TRUE(fs::exists(kKeep));
  bool found_keep_reason = false;
  for (const tauriel::CleanerTargetOutcome& outcome :
       kCleanup.items[0].targets) {
    if (outcome.path == kThird) {
      EXPECT_EQ(outcome.outcome, CleanerOutcome::kSkipped);
      found_keep_reason = outcome.reason.find("keep copy") != std::string::npos;
    }
  }
  EXPECT_TRUE(found_keep_reason);
}

TEST(CleanerService, DuplicateCleanupRejectsCopySwapDuringKeepVerification) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  constexpr std::uint64_t kSize = 128ULL * 1024 * 1024;
  const std::string kKeep = fixture.CustomPath("a.bin");
  const std::string kSecond = fixture.CustomPath("b.bin");
  const std::string kThird = fixture.CustomPath("c.bin");
  for (const std::string& path : {kKeep, kSecond, kThird}) {
    WriteSparseFile(path, kSize);
  }
  const CleanerScanResult kScan = CleanerService::Scan(
      WithCustom(CleanerCustomMode::kDuplicates, fixture.custom));
  ASSERT_FALSE(kScan.cancelled);
  ASSERT_EQ(kScan.items.size(), 1U);
  ASSERT_EQ(kScan.items[0].targets.size(), 3U);
  const std::string kVictimSource = fixture.root + "/victim-source.bin";
  WriteBinary(kVictimSource, "victim survives");

  const int kInotify = WatchOpen(kKeep);
  ASSERT_GE(kInotify, 0);
  std::atomic_bool stop{false};
  std::atomic_bool ready{false};
  std::atomic_bool swapped{false};
  std::thread watcher([&] {
    ready.store(true);
    int opens = 0;
    while (!stop.load() && !swapped.load()) {
      pollfd descriptor{};
      descriptor.fd = kInotify;
      descriptor.events = POLLIN;
      const int kReady = ::poll(&descriptor, 1, 10);
      if (kReady <= 0 || (static_cast<unsigned>(descriptor.revents) &
                          static_cast<unsigned>(POLLIN)) == 0) {
        continue;
      }
      std::array<char, 4096> buffer{};
      const ssize_t kRead = ::read(kInotify, buffer.data(), buffer.size());
      if (kRead <= 0) {
        continue;
      }
      std::size_t offset = 0;
      while (offset + sizeof(struct inotify_event) <=
             static_cast<std::size_t>(kRead)) {
        const auto* event = reinterpret_cast<const struct inotify_event*>(
            buffer.data() + offset);
        if ((event->mask & IN_OPEN) != 0) {
          ++opens;
          if (opens == 3) {
            std::error_code ec;
            fs::rename(kVictimSource, kThird, ec);
            swapped.store(!ec && fs::exists(kThird) &&
                          !fs::exists(kVictimSource));
          }
        }
        offset += sizeof(struct inotify_event) + event->len;
      }
    }
  });
  while (!ready.load()) {
    std::this_thread::yield();
  }
  const CleanerCleanupResult kCleanup = CleanerService::Cleanup(
      kScan, {CleanerSelection{.item_index = 0, .keep_path = kKeep}});
  stop.store(true);
  watcher.join();
  ::close(kInotify);

  EXPECT_TRUE(swapped.load());
  EXPECT_FALSE(kCleanup.cancelled);
  EXPECT_EQ(kCleanup.deleted_targets, 1U);
  EXPECT_EQ(kCleanup.skipped_targets, 1U);
  EXPECT_EQ(kCleanup.items[0].outcome, CleanerOutcome::kPartial);
  EXPECT_FALSE(fs::exists(kSecond));
  EXPECT_TRUE(fs::exists(kThird));
  EXPECT_EQ(ReadFile(kThird), "victim survives");
  bool found_changed_reason = false;
  for (const tauriel::CleanerTargetOutcome& outcome :
       kCleanup.items[0].targets) {
    if (outcome.path == kThird) {
      EXPECT_EQ(outcome.outcome, CleanerOutcome::kSkipped);
      found_changed_reason =
          outcome.reason.find("copy identity changed") != std::string::npos;
    }
  }
  EXPECT_TRUE(found_changed_reason);
}

TEST(CleanerService,
     CancellingDuplicateCleanupVerificationSkipsRemainingCopies) {
  CleanerFixture fixture;
  ASSERT_FALSE(fixture.root.empty());
  constexpr std::uint64_t kSize = 64ULL * 1024 * 1024;
  for (const char* const kName : {"a.bin", "b.bin", "c.bin"}) {
    WriteSparseFile(fixture.CustomPath(kName), kSize);
  }
  const CleanerScanResult kScan = CleanerService::Scan(
      WithCustom(CleanerCustomMode::kDuplicates, fixture.custom));
  ASSERT_FALSE(kScan.cancelled);
  ASSERT_EQ(kScan.items.size(), 1U);
  ASSERT_EQ(kScan.items[0].targets.size(), 3U);
  const int kInotify = WatchOpen(fixture.CustomPath("b.bin"));
  ASSERT_GE(kInotify, 0);
  std::atomic_bool cancel{false};
  std::atomic_bool stop{false};
  std::atomic_bool ready{false};
  std::atomic_bool triggered{false};
  std::thread watcher([&] {
    ready.store(true);
    while (!stop.load() && !triggered.load()) {
      pollfd descriptor{};
      descriptor.fd = kInotify;
      descriptor.events = POLLIN;
      const int kReady = ::poll(&descriptor, 1, 10);
      if (kReady > 0 && (static_cast<unsigned>(descriptor.revents) &
                         static_cast<unsigned>(POLLIN)) != 0) {
        std::array<char, 4096> buffer{};
        const ssize_t kRead = ::read(kInotify, buffer.data(), buffer.size());
        if (kRead > 0) {
          cancel.store(true);
          triggered.store(true);
        }
      }
    }
  });
  while (!ready.load()) {
    std::this_thread::yield();
  }
  const std::string kKeepPath = fixture.CustomPath("a.bin");
  const CleanerCleanupResult kCleanup = CleanerService::Cleanup(
      kScan, {CleanerSelection{.item_index = 0, .keep_path = kKeepPath}},
      &cancel);
  stop.store(true);
  watcher.join();
  ::close(kInotify);
  EXPECT_TRUE(triggered.load());
  EXPECT_TRUE(kCleanup.cancelled);
  EXPECT_EQ(kCleanup.deleted_targets, 0U);
  EXPECT_EQ(kCleanup.skipped_targets, 2U);
  ASSERT_EQ(kCleanup.items.size(), 1U);
  EXPECT_EQ(kCleanup.items[0].outcome, CleanerOutcome::kSkipped);
  ASSERT_EQ(kCleanup.items[0].targets.size(), 2U);
  for (const tauriel::CleanerTargetOutcome& outcome :
       kCleanup.items[0].targets) {
    EXPECT_EQ(outcome.outcome, CleanerOutcome::kSkipped);
    EXPECT_EQ(outcome.reason.rfind("cancelled", 0), 0U);
    EXPECT_NE(outcome.reason.find("verification: path still exists"),
              std::string::npos);
  }
  EXPECT_TRUE(fs::exists(fixture.CustomPath("a.bin")));
  EXPECT_TRUE(fs::exists(fixture.CustomPath("b.bin")));
  EXPECT_TRUE(fs::exists(fixture.CustomPath("c.bin")));
}

}  // namespace