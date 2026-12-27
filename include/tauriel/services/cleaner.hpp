#ifndef TAURIEL_SERVICES_CLEANER_HPP
#define TAURIEL_SERVICES_CLEANER_HPP

#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace tauriel {

enum class CleanerCategory : std::uint8_t {
  kApplicationCache,
  kTrash,
  kDuplicateFiles,
  kOldFiles,
  kOldFolders,
};

enum class CleanerCustomMode : std::uint8_t {
  kDuplicates,
  kOldFiles,
  kOldFolders,
};

enum class CleanerOutcome : std::uint8_t {
  kDeleted,
  kPartial,
  kSkipped,
  kFailed,
};

enum class CleanerPhase : std::uint8_t {
  kScanning,
  kCleaning,
};

struct CleanerProgress {
  CleanerPhase phase = CleanerPhase::kScanning;
  std::uint64_t completed = 0;
  std::uint64_t total = 0;
  std::string current_path;
};

using CleanerProgressCallback =
    std::function<void(const CleanerProgress& progress)>;

struct CleanerFileIdentity {
  std::uint64_t device = 0;
  std::uint64_t inode = 0;
  std::uint64_t size = 0;
  std::int64_t mtime_sec = 0;
  std::int64_t mtime_nsec = 0;
};

struct CleanerTarget {
  std::string path;
  std::string companion_path;
  bool directory = false;
  std::uint64_t bytes = 0;
  std::uint64_t files = 0;
  CleanerFileIdentity identity;
  std::uint64_t content_digest = 0;
  std::uint64_t snapshot_digest = 0;
};

struct CleanerItem {
  CleanerCategory category = CleanerCategory::kApplicationCache;
  std::string label;
  std::uint64_t reclaimable_bytes = 0;
  std::uint64_t copy_count = 1;
  std::uint64_t file_count = 0;
  int age_days = 0;
  bool missing_trash_info = false;
  std::int64_t cutoff_sec = 0;
  std::vector<CleanerTarget> targets;
};

struct CleanerScanOptions {
  bool include_app_cache = false;
  bool include_trash = false;
  std::optional<std::string> custom_root;
  CleanerCustomMode custom_mode = CleanerCustomMode::kDuplicates;
  int old_age_days = 90;
};

struct CleanerScanResult {
  std::vector<CleanerItem> items;
  bool cancelled = false;
  bool truncated = false;
  std::uint64_t skipped = 0;
  std::uint64_t omitted_warnings = 0;
  std::vector<std::string> warnings;
  std::string canonical_custom_root;
};

struct CleanerSelection {
  int item_index = -1;
  std::optional<std::string> keep_path = std::nullopt;
};

struct CleanerTargetOutcome {
  std::string path;
  CleanerOutcome outcome = CleanerOutcome::kFailed;
  std::uint64_t bytes_freed = 0;
  std::string reason;
};

struct CleanerItemResult {
  int item_index = -1;
  CleanerOutcome outcome = CleanerOutcome::kSkipped;
  std::vector<CleanerTargetOutcome> targets;
};

struct CleanerCleanupResult {
  std::vector<CleanerItemResult> items;
  std::uint64_t deleted_targets = 0;
  std::uint64_t partial_targets = 0;
  std::uint64_t skipped_targets = 0;
  std::uint64_t failed_targets = 0;
  std::uint64_t freed_bytes = 0;
  bool cancelled = false;
  std::string log_warning;
};

class CleanerService {
 public:
  // Scans only user-owned locations and the explicitly selected custom root.
  // It never follows symlinks and never crosses filesystem boundaries.
  static CleanerScanResult Scan(const CleanerScanOptions& options,
                                const std::atomic_bool* cancel = nullptr,
                                const CleanerProgressCallback& progress = {});

  // Revalidates every target against the scan result and current user roots
  // before deleting. The UI passes result indices, never raw paths.
  static CleanerCleanupResult Cleanup(
      const CleanerScanResult& scan,
      const std::vector<CleanerSelection>& selections,
      const std::atomic_bool* cancel = nullptr,
      const CleanerProgressCallback& progress = {});
};

}  // namespace tauriel

#endif  // TAURIEL_SERVICES_CLEANER_HPP