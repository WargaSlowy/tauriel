#include "tauriel/services/cleaner.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace tauriel {

namespace {

namespace fs = std::filesystem;

constexpr std::uint64_t kFnvOffset = 14695981039346656037ULL;
constexpr std::uint64_t kFnvPrime = 1099511628211ULL;
constexpr int kMaxDepth = 256;
constexpr std::int64_t kSecondsPerDay = 86400;
constexpr std::size_t kIoBufferSize = std::size_t{64} * 1024;

bool CancelRequested(const std::atomic_bool* cancel) {
  return cancel != nullptr && cancel->load(std::memory_order_relaxed);
}

constexpr std::chrono::milliseconds kProgressInterval{100};

struct ProgressReporter {
  CleanerProgressCallback callback;
  CleanerProgress snapshot;
  std::chrono::steady_clock::time_point last_emit;
  bool has_emitted = false;

  void Begin(CleanerPhase phase, std::uint64_t total) {
    snapshot.phase = phase;
    snapshot.total = total;
    has_emitted = false;
    Emit(true);
  }

  void Advance(const std::string& path) {
    ++snapshot.completed;
    snapshot.current_path = path;
    Emit(false);
  }

  void Finish() { Emit(true); }

  void Emit(bool force) {
    if (!callback) {
      return;
    }
    const auto kNow = std::chrono::steady_clock::now();
    if (!force && has_emitted && kNow - last_emit < kProgressInterval) {
      return;
    }
    callback(snapshot);
    last_emit = kNow;
    has_emitted = true;
  }
};

std::string ErrnoMessage(int error) {
  return std::error_code(error, std::generic_category()).message();
}

bool HasTraversalArtifact(const std::string& raw) {
  if (raw.empty() || raw.find('\0') != std::string::npos || raw.back() == '/') {
    return true;
  }
  const fs::path kPath(raw);
  if (!kPath.is_absolute()) {
    return true;
  }
  return std::ranges::any_of(
      kPath, [](const fs::path& part) { return part == ".." || part == "."; });
}

bool IsStrictlyBelow(const fs::path& child, const fs::path& root) {
  const fs::path kChild = child.lexically_normal();
  const fs::path kRoot = root.lexically_normal();
  auto child_it = kChild.begin();
  for (auto root_it = kRoot.begin(); root_it != kRoot.end();
       ++root_it, ++child_it) {
    if (child_it == kChild.end() || *child_it != *root_it) {
      return false;
    }
  }
  return child_it != kChild.end();
}

bool RootsOverlap(const fs::path& first, const fs::path& second) {
  return first == second || IsStrictlyBelow(first, second) ||
         IsStrictlyBelow(second, first);
}

std::optional<std::string> NonEmptyEnv(const char* name) {
  const char* const kValue = std::getenv(name);
  if (kValue == nullptr || kValue[0] == '\0') {
    return std::nullopt;
  }
  return std::string(kValue);
}

std::optional<fs::path> UserBaseDir(const char* xdg_var,
                                    std::string_view home_suffix,
                                    std::string& error) {
  if (const std::optional<std::string> kXdg = NonEmptyEnv(xdg_var);
      kXdg.has_value()) {
    fs::path path(*kXdg);
    if (!path.is_absolute()) {
      error = std::string(xdg_var) + " is not an absolute path";
      return std::nullopt;
    }
    return path;
  }
  if (const std::optional<std::string> kHome = NonEmptyEnv("HOME");
      kHome.has_value()) {
    const fs::path kHomePath(*kHome);
    if (!kHomePath.is_absolute()) {
      error = "HOME is not an absolute path";
      return std::nullopt;
    }
    return kHomePath / fs::path(home_suffix);
  }
  error = std::string("HOME and ") + xdg_var + " are not set";
  return std::nullopt;
}

std::optional<fs::path> MaybeHomeCanonical() {
  const std::optional<std::string> kHome = NonEmptyEnv("HOME");
  if (!kHome.has_value()) {
    return std::nullopt;
  }
  const fs::path kHomePath(*kHome);
  if (!kHomePath.is_absolute()) {
    return std::nullopt;
  }
  std::error_code ec;
  const fs::path kCanonical = fs::canonical(kHomePath, ec);
  return ec ? kHomePath.lexically_normal() : kCanonical;
}

std::optional<fs::path> ResolveDirectory(const fs::path& raw,
                                         bool require_access,
                                         std::string& error) {
  std::error_code ec;
  const fs::file_status kStatus = fs::status(raw, ec);
  if (ec) {
    error = "cannot access " + raw.string() + ": " + ec.message();
    return std::nullopt;
  }
  if (!fs::exists(kStatus)) {
    error = "not found: " + raw.string();
    return std::nullopt;
  }
  if (!fs::is_directory(kStatus)) {
    error = "not a directory: " + raw.string();
    return std::nullopt;
  }
  fs::path canonical = fs::canonical(raw, ec);
  if (ec) {
    error = "cannot resolve " + raw.string() + ": " + ec.message();
    return std::nullopt;
  }
  struct stat info{};
  if (::lstat(canonical.c_str(), &info) != 0) {
    error = "cannot inspect " + canonical.string() + ": " + ErrnoMessage(errno);
    return std::nullopt;
  }
  if (!S_ISDIR(info.st_mode)) {
    error = "not a directory: " + canonical.string();
    return std::nullopt;
  }
  if (require_access && ::access(canonical.c_str(), R_OK | X_OK) != 0) {
    error = "not readable: " + canonical.string() + ": " + ErrnoMessage(errno);
    return std::nullopt;
  }
  return canonical;
}

std::optional<fs::path> ResolveCustomRoot(const std::string& raw,
                                          std::string& error) {
  if (raw.empty()) {
    error = "custom folder path is empty";
    return std::nullopt;
  }
  std::string trimmed = raw;
  while (trimmed.size() > 1 && trimmed.back() == '/') {
    trimmed.pop_back();
  }
  if (HasTraversalArtifact(trimmed)) {
    error = "custom folder path is invalid: " + raw;
    return std::nullopt;
  }
  const std::optional<fs::path> kDir =
      ResolveDirectory(fs::path(trimmed), true, error);
  if (!kDir.has_value()) {
    return std::nullopt;
  }
  const fs::path& canonical = *kDir;
  if (canonical == "/" || canonical == "/home" || canonical == "/tmp") {
    error = "protected folder cannot be scanned: " + canonical.string();
    return std::nullopt;
  }
  static constexpr std::array<const char*, 7> kProtectedTrees = {
      "/boot", "/etc", "/usr", "/var", "/proc", "/sys", "/dev",
  };
  for (const char* const kTree : kProtectedTrees) {
    const fs::path kProtected(kTree);
    if (canonical == kProtected || IsStrictlyBelow(canonical, kProtected)) {
      error = "protected folder cannot be scanned: " + canonical.string();
      return std::nullopt;
    }
  }
  const std::optional<fs::path> kHome = MaybeHomeCanonical();
  if (kHome.has_value()) {
    if (canonical == *kHome) {
      error = "home folder itself cannot be scanned";
      return std::nullopt;
    }
    if (IsStrictlyBelow(*kHome, canonical)) {
      error = "folder contains the home directory: " + canonical.string();
      return std::nullopt;
    }
  }
  struct stat info{};
  if (::lstat(canonical.c_str(), &info) != 0) {
    error = "cannot inspect custom folder: " + ErrnoMessage(errno);
    return std::nullopt;
  }
  const bool kInsideHome =
      kHome.has_value() && IsStrictlyBelow(canonical, *kHome);
  if (!kInsideHome && info.st_uid != ::geteuid()) {
    error =
        "custom folder is not owned by the current user: " + canonical.string();
    return std::nullopt;
  }
  return canonical;
}

struct TrashLocation {
  std::optional<fs::path> root;
  std::optional<fs::path> files;
  std::optional<fs::path> info;
  std::string error;
  std::string info_error;
};

TrashLocation ResolveTrashLocation() {
  TrashLocation location;
  std::string base_error;
  const std::optional<fs::path> kData =
      UserBaseDir("XDG_DATA_HOME", ".local/share", base_error);
  if (!kData.has_value()) {
    location.error = base_error;
    return location;
  }
  const std::optional<fs::path> kRoot =
      ResolveDirectory(*kData / "Trash", true, location.error);
  if (!kRoot.has_value()) {
    return location;
  }
  location.root = *kRoot;

  const fs::path kFilesRaw = *kRoot / "files";
  struct stat files_info{};
  if (::lstat(kFilesRaw.c_str(), &files_info) != 0) {
    location.error = "trash files folder not found: " + kFilesRaw.string();
  } else if (!S_ISDIR(files_info.st_mode)) {
    location.error =
        "trash files folder is not a real directory: " + kFilesRaw.string();
  } else if (::access(kFilesRaw.c_str(), R_OK | X_OK) != 0) {
    location.error =
        "trash files folder is not readable: " + kFilesRaw.string();
  } else {
    std::error_code ec;
    const fs::path kFilesCanonical = fs::canonical(kFilesRaw, ec);
    if (ec || kFilesCanonical != kFilesRaw) {
      location.error =
          "trash files folder is not stable: " + kFilesRaw.string();
    } else {
      location.files = kFilesRaw;
    }
  }

  const fs::path kInfoRaw = *kRoot / "info";
  std::error_code ec;
  const fs::file_status kInfoStatus = fs::symlink_status(kInfoRaw, ec);
  if (!ec && fs::exists(kInfoStatus)) {
    struct stat info_stat{};
    if (::lstat(kInfoRaw.c_str(), &info_stat) != 0 ||
        !S_ISDIR(info_stat.st_mode)) {
      location.info_error =
          "trash info folder is not a real directory: " + kInfoRaw.string();
    } else {
      const fs::path kInfoCanonical = fs::canonical(kInfoRaw, ec);
      if (ec || kInfoCanonical != kInfoRaw) {
        location.info_error =
            "trash info folder is not stable: " + kInfoRaw.string();
      } else {
        location.info = kInfoRaw;
      }
    }
  }
  return location;
}

CleanerFileIdentity IdentityFromStat(const struct stat& info) {
  return CleanerFileIdentity{
      .device = static_cast<std::uint64_t>(info.st_dev),
      .inode = static_cast<std::uint64_t>(info.st_ino),
      .size = info.st_size > 0 ? static_cast<std::uint64_t>(info.st_size) : 0,
      .mtime_sec = static_cast<std::int64_t>(info.st_mtim.tv_sec),
      .mtime_nsec = static_cast<std::int64_t>(info.st_mtim.tv_nsec),
  };
}

bool SameIdentity(const CleanerFileIdentity& expected,
                  const struct stat& info) {
  const CleanerFileIdentity kActual = IdentityFromStat(info);
  return expected.device == kActual.device && expected.inode == kActual.inode &&
         expected.size == kActual.size &&
         expected.mtime_sec == kActual.mtime_sec &&
         expected.mtime_nsec == kActual.mtime_nsec;
}

bool SameInode(const CleanerFileIdentity& expected, const struct stat& info) {
  return expected.device == static_cast<std::uint64_t>(info.st_dev) &&
         expected.inode == static_cast<std::uint64_t>(info.st_ino);
}

bool ListSorted(const fs::path& directory, std::vector<fs::path>& entries,
                std::string& error) {
  entries.clear();
  std::error_code ec;
  fs::directory_iterator iterator(directory, ec);
  if (ec) {
    error = ec.message();
    return false;
  }
  const fs::directory_iterator kEnd;
  for (; iterator != kEnd; iterator.increment(ec)) {
    if (ec) {
      error = ec.message();
      return false;
    }
    entries.push_back(iterator->path());
  }
  std::ranges::sort(entries, [](const fs::path& left, const fs::path& right) {
    return left.filename().native() < right.filename().native();
  });
  return true;
}

struct TreeSummary {
  std::uint64_t bytes = 0;
  std::uint64_t files = 0;
  std::uint64_t skipped = 0;
  bool foreign = false;
  bool unreadable = false;
};

std::uint64_t PositiveBytes(off_t size) {
  return size > 0 ? static_cast<std::uint64_t>(size) : 0;
}

bool SummarizeTree(const fs::path& directory, dev_t allowed_dev,
                   const std::atomic_bool* cancel, ProgressReporter& progress,
                   TreeSummary& out, int depth);

bool SummarizeTreeEntry(const fs::path& entry, dev_t allowed_dev,
                        const std::atomic_bool* cancel,
                        ProgressReporter& progress, TreeSummary& out,
                        int depth) {
  progress.Advance(entry.string());
  struct stat info{};
  if (::lstat(entry.c_str(), &info) != 0 || S_ISLNK(info.st_mode)) {
    ++out.skipped;
    return true;
  }
  if (S_ISDIR(info.st_mode)) {
    if (info.st_dev != allowed_dev) {
      out.foreign = true;
      return true;
    }
    return SummarizeTree(entry, allowed_dev, cancel, progress, out, depth + 1);
  }
  if (S_ISREG(info.st_mode)) {
    out.bytes += PositiveBytes(info.st_size);
    ++out.files;
    return true;
  }
  ++out.skipped;
  return true;
}

bool SummarizeTree(const fs::path& directory, dev_t allowed_dev,
                   const std::atomic_bool* cancel, ProgressReporter& progress,
                   TreeSummary& out, int depth) {
  if (depth > kMaxDepth) {
    out.unreadable = true;
    return true;
  }
  std::vector<fs::path> entries;
  std::string error;
  if (!ListSorted(directory, entries, error)) {
    out.unreadable = true;
    return true;
  }
  for (const fs::path& entry : entries) {
    if (CancelRequested(cancel) ||
        !SummarizeTreeEntry(entry, allowed_dev, cancel, progress, out, depth)) {
      return false;
    }
    if (out.foreign || out.unreadable) {
      return true;
    }
  }
  return true;
}

struct WalkedFile {
  fs::path path;
  struct stat info{};
};

bool WalkRegularFiles(const fs::path& directory, dev_t allowed_dev,
                      const std::atomic_bool* cancel,
                      ProgressReporter& progress,
                      std::vector<WalkedFile>& files, std::uint64_t& skipped,
                      std::vector<std::string>& warnings, int depth) {
  if (depth > kMaxDepth) {
    ++skipped;
    warnings.push_back("folder depth limit reached: " + directory.string());
    return true;
  }
  std::vector<fs::path> entries;
  std::string error;
  if (!ListSorted(directory, entries, error)) {
    ++skipped;
    warnings.push_back("cannot read folder " + directory.string() + ": " +
                       error);
    return true;
  }
  for (const fs::path& entry : entries) {
    if (CancelRequested(cancel)) {
      return false;
    }
    progress.Advance(entry.string());
    struct stat info{};
    if (::lstat(entry.c_str(), &info) != 0) {
      ++skipped;
      continue;
    }
    if (S_ISLNK(info.st_mode)) {
      ++skipped;
      continue;
    }
    if (S_ISDIR(info.st_mode)) {
      if (info.st_dev != allowed_dev) {
        ++skipped;
        continue;
      }
      if (!WalkRegularFiles(entry, allowed_dev, cancel, progress, files,
                            skipped, warnings, depth + 1)) {
        return false;
      }
      continue;
    }
    if (S_ISREG(info.st_mode) && info.st_dev == allowed_dev) {
      files.push_back(WalkedFile{.path = entry, .info = info});
      continue;
    }
    ++skipped;
  }
  return true;
}

void DigestString(std::uint64_t& hash, std::string_view text) {
  for (const char kChar : text) {
    hash ^= static_cast<unsigned char>(kChar);
    hash *= kFnvPrime;
  }
  hash ^= 0xFFU;
  hash *= kFnvPrime;
}

void DigestStat(std::uint64_t& hash, char tag, std::string_view relative,
                const struct stat& info) {
  DigestString(hash, std::string_view(&tag, 1));
  DigestString(hash, relative);
  DigestString(hash, std::to_string(static_cast<std::uint64_t>(info.st_dev)));
  DigestString(hash, std::to_string(static_cast<std::uint64_t>(info.st_ino)));
  DigestString(hash, std::to_string(info.st_size > 0 ? info.st_size : 0));
  DigestString(hash, std::to_string(info.st_mtim.tv_sec));
  DigestString(hash, std::to_string(info.st_mtim.tv_nsec));
}

bool ComputeFileDigest(const fs::path& path, std::uint64_t& digest,
                       std::string& error) {
  const int kFd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
  if (kFd < 0) {
    error = "cannot open " + path.string() + ": " + ErrnoMessage(errno);
    return false;
  }
  digest = kFnvOffset;
  std::array<char, kIoBufferSize> buffer{};
  while (true) {
    const ssize_t kRead = ::read(kFd, buffer.data(), buffer.size());
    if (kRead < 0) {
      if (errno == EINTR) {
        continue;
      }
      error = "cannot read " + path.string() + ": " + ErrnoMessage(errno);
      ::close(kFd);
      return false;
    }
    if (kRead == 0) {
      break;
    }
    for (ssize_t i = 0; i < kRead; ++i) {
      digest ^= static_cast<unsigned char>(buffer[static_cast<std::size_t>(i)]);
      digest *= kFnvPrime;
    }
  }
  ::close(kFd);
  return true;
}

bool FilesEqual(const fs::path& first, const fs::path& second, bool& equal,
                std::string& error) {
  equal = false;
  const int kFirstFd = ::open(first.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
  if (kFirstFd < 0) {
    error = "cannot open " + first.string() + ": " + ErrnoMessage(errno);
    return false;
  }
  const int kSecondFd =
      ::open(second.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
  if (kSecondFd < 0) {
    error = "cannot open " + second.string() + ": " + ErrnoMessage(errno);
    ::close(kFirstFd);
    return false;
  }
  std::array<char, kIoBufferSize> first_buffer{};
  std::array<char, kIoBufferSize> second_buffer{};
  bool ok = true;
  while (true) {
    const ssize_t kFirstRead =
        ::read(kFirstFd, first_buffer.data(), first_buffer.size());
    if (kFirstRead < 0) {
      if (errno == EINTR) {
        continue;
      }
      error = "cannot read " + first.string() + ": " + ErrnoMessage(errno);
      ok = false;
      break;
    }
    const ssize_t kSecondRead =
        ::read(kSecondFd, second_buffer.data(), second_buffer.size());
    if (kSecondRead < 0) {
      if (errno == EINTR) {
        continue;
      }
      error = "cannot read " + second.string() + ": " + ErrnoMessage(errno);
      ok = false;
      break;
    }
    if (kFirstRead != kSecondRead) {
      equal = false;
      break;
    }
    if (kFirstRead == 0) {
      equal = true;
      break;
    }
    if (std::memcmp(first_buffer.data(), second_buffer.data(),
                    static_cast<std::size_t>(kFirstRead)) != 0) {
      equal = false;
      break;
    }
  }
  ::close(kFirstFd);
  ::close(kSecondFd);
  if (!ok) {
    error = error.empty() ? "file comparison failed" : error;
  }
  return ok;
}

struct FolderCheck {
  std::uint64_t bytes = 0;
  std::uint64_t files = 0;
  std::uint64_t digest = kFnvOffset;
  bool eligible = true;
  bool hard_fail = false;
  bool dir_newer = false;
};

bool CheckOldFolderTree(const fs::path& directory, const std::string& relative,
                        dev_t root_dev, std::int64_t cutoff_sec,
                        const std::atomic_bool* cancel,
                        ProgressReporter& progress, FolderCheck& out,
                        int depth);

bool CheckOldFolderEntry(const fs::path& entry, const std::string& relative,
                         dev_t root_dev, std::int64_t cutoff_sec,
                         const std::atomic_bool* cancel,
                         ProgressReporter& progress, FolderCheck& out,
                         int depth) {
  struct stat child{};
  if (::lstat(entry.c_str(), &child) != 0) {
    out.eligible = false;
    out.hard_fail = true;
    return true;
  }
  if (S_ISLNK(child.st_mode)) {
    out.eligible = false;
    out.hard_fail = true;
    return true;
  }
  if (S_ISDIR(child.st_mode)) {
    if (child.st_dev != root_dev) {
      out.eligible = false;
      out.hard_fail = true;
      return true;
    }
    return CheckOldFolderTree(entry, relative, root_dev, cutoff_sec, cancel,
                              progress, out, depth + 1);
  }
  if (!S_ISREG(child.st_mode)) {
    out.eligible = false;
    out.hard_fail = true;
    return true;
  }
  if (static_cast<std::int64_t>(child.st_mtim.tv_sec) > cutoff_sec) {
    out.eligible = false;
    return true;
  }
  if (child.st_size > 0) {
    out.bytes += static_cast<std::uint64_t>(child.st_size);
  }
  ++out.files;
  DigestStat(out.digest, 'F', relative, child);
  return true;
}

bool CheckOldFolderTree(const fs::path& directory, const std::string& relative,
                        dev_t root_dev, std::int64_t cutoff_sec,
                        const std::atomic_bool* cancel,
                        ProgressReporter& progress, FolderCheck& out,
                        int depth) {
  if (CancelRequested(cancel)) {
    return false;
  }
  if (depth > kMaxDepth) {
    out.eligible = false;
    out.hard_fail = true;
    return true;
  }
  struct stat info{};
  if (::lstat(directory.c_str(), &info) != 0 || !S_ISDIR(info.st_mode) ||
      info.st_dev != root_dev) {
    out.eligible = false;
    out.hard_fail = true;
    return true;
  }
  if (static_cast<std::int64_t>(info.st_mtim.tv_sec) > cutoff_sec) {
    out.dir_newer = true;
  }
  DigestStat(out.digest, 'D', relative, info);
  std::vector<fs::path> entries;
  std::string error;
  if (!ListSorted(directory, entries, error)) {
    out.eligible = false;
    out.hard_fail = true;
    return true;
  }
  for (const fs::path& entry : entries) {
    if (CancelRequested(cancel)) {
      return false;
    }
    progress.Advance(entry.string());
    const std::string kRelative =
        relative == "." ? entry.filename().string()
                        : relative + "/" + entry.filename().string();
    if (!CheckOldFolderEntry(entry, kRelative, root_dev, cutoff_sec, cancel,
                             progress, out, depth)) {
      return false;
    }
    if (!out.eligible) {
      return true;
    }
  }
  return true;
}

bool ScanCache(const fs::path& root, const std::atomic_bool* cancel,
               ProgressReporter& progress, CleanerScanResult& result) {
  dev_t root_dev = 0;
  struct stat root_info{};
  if (::lstat(root.c_str(), &root_info) != 0 || !S_ISDIR(root_info.st_mode)) {
    result.warnings.push_back("application cache root is unavailable: " +
                              root.string());
    return true;
  }
  root_dev = root_info.st_dev;
  std::vector<fs::path> children;
  std::string error;
  if (!ListSorted(root, children, error)) {
    result.warnings.push_back("cannot read application cache root " +
                              root.string() + ": " + error);
    return true;
  }
  for (const fs::path& child : children) {
    if (CancelRequested(cancel)) {
      result.cancelled = true;
      return false;
    }
    progress.Advance(child.string());
    struct stat info{};
    if (::lstat(child.c_str(), &info) != 0) {
      ++result.skipped;
      continue;
    }
    if (S_ISLNK(info.st_mode)) {
      ++result.skipped;
      continue;
    }
    if (S_ISREG(info.st_mode)) {
      CleanerTarget target;
      target.path = child.string();
      target.directory = false;
      target.bytes =
          info.st_size > 0 ? static_cast<std::uint64_t>(info.st_size) : 0;
      target.files = 1;
      target.identity = IdentityFromStat(info);
      CleanerItem item;
      item.category = CleanerCategory::kApplicationCache;
      item.label = target.path;
      item.reclaimable_bytes = target.bytes;
      item.file_count = 1;
      item.targets.push_back(std::move(target));
      result.items.push_back(std::move(item));
      continue;
    }
    if (!S_ISDIR(info.st_mode)) {
      ++result.skipped;
      continue;
    }
    if (info.st_dev != root_dev) {
      ++result.skipped;
      continue;
    }
    TreeSummary summary;
    if (!SummarizeTree(child, root_dev, cancel, progress, summary, 0)) {
      result.cancelled = true;
      return false;
    }
    result.skipped += summary.skipped;
    if (summary.foreign || summary.unreadable) {
      ++result.skipped;
      continue;
    }
    CleanerTarget target;
    target.path = child.string();
    target.directory = true;
    target.bytes = summary.bytes;
    target.files = summary.files;
    target.identity = IdentityFromStat(info);
    CleanerItem item;
    item.category = CleanerCategory::kApplicationCache;
    item.label = target.path;
    item.reclaimable_bytes = summary.bytes;
    item.file_count = summary.files;
    item.targets.push_back(std::move(target));
    result.items.push_back(std::move(item));
  }
  return true;
}

bool ScanTrashEntry(const fs::path& entry, const TrashLocation& trash,
                    dev_t files_dev, const std::atomic_bool* cancel,
                    ProgressReporter& progress, CleanerScanResult& result) {
  struct stat info{};
  if (::lstat(entry.c_str(), &info) != 0) {
    ++result.skipped;
    return true;
  }
  if (S_ISLNK(info.st_mode)) {
    ++result.skipped;
    return true;
  }
  const bool kDirectory = S_ISDIR(info.st_mode);
  if (!kDirectory && !S_ISREG(info.st_mode)) {
    ++result.skipped;
    return true;
  }
  if (info.st_dev != files_dev) {
    ++result.skipped;
    return true;
  }
  std::uint64_t bytes = 0;
  std::uint64_t files = 0;
  if (kDirectory) {
    TreeSummary summary;
    if (!SummarizeTree(entry, files_dev, cancel, progress, summary, 0)) {
      result.cancelled = true;
      return false;
    }
    result.skipped += summary.skipped;
    if (summary.foreign || summary.unreadable) {
      ++result.skipped;
      return true;
    }
    bytes = summary.bytes;
    files = summary.files;
  } else {
    bytes = info.st_size > 0 ? static_cast<std::uint64_t>(info.st_size) : 0;
    files = 1;
  }
  CleanerTarget target;
  target.path = entry.string();
  target.directory = kDirectory;
  target.bytes = bytes;
  target.files = files;
  target.identity = IdentityFromStat(info);
  if (trash.info.has_value()) {
    const fs::path kInfoPath =
        *trash.info / (entry.filename().string() + ".trashinfo");
    struct stat info_stat{};
    if (::lstat(kInfoPath.c_str(), &info_stat) == 0 &&
        S_ISREG(info_stat.st_mode)) {
      target.companion_path = kInfoPath.string();
    }
  }
  CleanerItem item;
  item.category = CleanerCategory::kTrash;
  item.label = target.path;
  item.reclaimable_bytes = bytes;
  item.file_count = files;
  item.missing_trash_info = target.companion_path.empty();
  item.targets.push_back(std::move(target));
  result.items.push_back(std::move(item));
  return true;
}

bool ScanTrash(const TrashLocation& trash, const std::atomic_bool* cancel,
               ProgressReporter& progress, CleanerScanResult& result) {
  if (!trash.error.empty()) {
    result.warnings.push_back(trash.error);
    return true;
  }
  if (!trash.files.has_value()) {
    result.warnings.emplace_back("trash location is unavailable");
    return true;
  }
  if (!trash.info_error.empty()) {
    result.warnings.push_back(trash.info_error);
  }
  struct stat files_info{};
  if (::lstat(trash.files->c_str(), &files_info) != 0 ||
      !S_ISDIR(files_info.st_mode)) {
    result.warnings.push_back("trash files folder is unavailable: " +
                              trash.files->string());
    return true;
  }
  const dev_t kFilesDev = files_info.st_dev;
  std::vector<fs::path> entries;
  std::string error;
  if (!ListSorted(*trash.files, entries, error)) {
    result.warnings.push_back("cannot read trash files folder " +
                              trash.files->string() + ": " + error);
    return true;
  }
  for (const fs::path& entry : entries) {
    if (CancelRequested(cancel)) {
      result.cancelled = true;
      return false;
    }
    progress.Advance(entry.string());
    if (!ScanTrashEntry(entry, trash, kFilesDev, cancel, progress, result)) {
      return false;
    }
  }
  return true;
}

bool ScanOldFiles(const fs::path& root, const CleanerScanOptions& options,
                  std::int64_t now_sec, const std::atomic_bool* cancel,
                  ProgressReporter& progress, CleanerScanResult& result) {
  struct stat root_info{};
  if (::lstat(root.c_str(), &root_info) != 0 || !S_ISDIR(root_info.st_mode)) {
    result.warnings.push_back("custom folder is unavailable: " + root.string());
    return true;
  }
  const std::int64_t kCutoff =
      now_sec -
      (static_cast<std::int64_t>(options.old_age_days) * kSecondsPerDay);
  std::vector<WalkedFile> files;
  if (!WalkRegularFiles(root, root_info.st_dev, cancel, progress, files,
                        result.skipped, result.warnings, 0)) {
    result.cancelled = true;
    return false;
  }
  for (const WalkedFile& file : files) {
    if (CancelRequested(cancel)) {
      result.cancelled = true;
      return false;
    }
    const auto kMtime = static_cast<std::int64_t>(file.info.st_mtim.tv_sec);
    if (kMtime > kCutoff) {
      continue;
    }
    const std::uint64_t kBytes =
        file.info.st_size > 0 ? static_cast<std::uint64_t>(file.info.st_size)
                              : 0;
    CleanerTarget target;
    target.path = file.path.string();
    target.bytes = kBytes;
    target.files = 1;
    target.identity = IdentityFromStat(file.info);
    CleanerItem item;
    item.category = CleanerCategory::kOldFiles;
    item.label = target.path;
    item.reclaimable_bytes = kBytes;
    item.cutoff_sec = kCutoff;
    item.age_days = static_cast<int>((now_sec - kMtime) / kSecondsPerDay);
    item.targets.push_back(std::move(target));
    result.items.push_back(std::move(item));
  }
  return true;
}

bool ScanOldFolders(const fs::path& root, const CleanerScanOptions& options,
                    std::int64_t now_sec, const std::atomic_bool* cancel,
                    ProgressReporter& progress, CleanerScanResult& result) {
  struct stat root_info{};
  if (::lstat(root.c_str(), &root_info) != 0 || !S_ISDIR(root_info.st_mode)) {
    result.warnings.push_back("custom folder is unavailable: " + root.string());
    return true;
  }
  const std::int64_t kCutoff =
      now_sec -
      (static_cast<std::int64_t>(options.old_age_days) * kSecondsPerDay);
  std::vector<fs::path> children;
  std::string error;
  if (!ListSorted(root, children, error)) {
    result.warnings.push_back("cannot read custom folder " + root.string() +
                              ": " + error);
    return true;
  }
  for (const fs::path& child : children) {
    if (CancelRequested(cancel)) {
      result.cancelled = true;
      return false;
    }
    progress.Advance(child.string());
    struct stat info{};
    if (::lstat(child.c_str(), &info) != 0) {
      ++result.skipped;
      continue;
    }
    if (S_ISLNK(info.st_mode)) {
      ++result.skipped;
      continue;
    }
    if (!S_ISDIR(info.st_mode)) {
      continue;
    }
    if (info.st_dev != root_info.st_dev) {
      ++result.skipped;
      continue;
    }
    FolderCheck check;
    if (!CheckOldFolderTree(child, ".", root_info.st_dev, kCutoff, cancel,
                            progress, check, 0)) {
      result.cancelled = true;
      return false;
    }
    if (check.hard_fail) {
      ++result.skipped;
      continue;
    }
    if (!check.eligible) {
      continue;
    }
    if (check.files == 0 && check.dir_newer) {
      continue;
    }
    CleanerTarget target;
    target.path = child.string();
    target.directory = true;
    target.bytes = check.bytes;
    target.files = check.files;
    target.identity = IdentityFromStat(info);
    target.snapshot_digest = check.digest;
    CleanerItem item;
    item.category = CleanerCategory::kOldFolders;
    item.label = target.path;
    item.reclaimable_bytes = check.bytes;
    item.file_count = check.files;
    item.cutoff_sec = kCutoff;
    item.targets.push_back(std::move(target));
    result.items.push_back(std::move(item));
  }
  return true;
}

struct DuplicateFile {
  fs::path path;
  CleanerFileIdentity identity;
  std::uint64_t digest = 0;
};

bool GroupDuplicateCandidates(
    const fs::path& root, dev_t root_dev, const std::atomic_bool* cancel,
    ProgressReporter& progress, CleanerScanResult& result,
    std::map<std::uint64_t, std::vector<DuplicateFile>>& by_size) {
  std::vector<WalkedFile> files;
  if (!WalkRegularFiles(root, root_dev, cancel, progress, files, result.skipped,
                        result.warnings, 0)) {
    result.cancelled = true;
    return false;
  }
  std::unordered_set<std::string> seen_inodes;
  for (const WalkedFile& file : files) {
    if (CancelRequested(cancel)) {
      result.cancelled = true;
      return false;
    }
    const std::uint64_t kSize =
        file.info.st_size > 0 ? static_cast<std::uint64_t>(file.info.st_size)
                              : 0;
    if (kSize == 0) {
      continue;
    }
    const CleanerFileIdentity kIdentity = IdentityFromStat(file.info);
    const std::string kInodeKey = std::to_string(kIdentity.device) + ":" +
                                  std::to_string(kIdentity.inode);
    if (!seen_inodes.insert(kInodeKey).second) {
      continue;
    }
    by_size[kSize].push_back(DuplicateFile{
        .path = file.path,
        .identity = kIdentity,
    });
  }
  return true;
}

bool DigestDuplicateGroup(
    std::vector<DuplicateFile>& group, const std::atomic_bool* cancel,
    ProgressReporter& progress, CleanerScanResult& result,
    std::map<std::uint64_t, std::vector<DuplicateFile>>& by_digest) {
  for (DuplicateFile& file : group) {
    if (CancelRequested(cancel)) {
      result.cancelled = true;
      return false;
    }
    progress.Advance(file.path.string());
    std::string error;
    if (!ComputeFileDigest(file.path, file.digest, error)) {
      ++result.skipped;
      result.warnings.push_back(error);
      continue;
    }
    by_digest[file.digest].push_back(file);
  }
  return true;
}

bool GroupDuplicateContent(
    std::vector<DuplicateFile>& bucket, const std::atomic_bool* cancel,
    ProgressReporter& progress, CleanerScanResult& result,
    std::vector<std::vector<DuplicateFile>>& content_groups) {
  for (DuplicateFile& candidate : bucket) {
    if (CancelRequested(cancel)) {
      result.cancelled = true;
      return false;
    }
    progress.Advance(candidate.path.string());
    bool placed = false;
    for (auto& content_group : content_groups) {
      bool equal = false;
      std::string error;
      if (!FilesEqual(content_group.front().path, candidate.path, equal,
                      error)) {
        ++result.skipped;
        result.warnings.push_back(error);
        placed = true;
        break;
      }
      if (equal) {
        content_group.push_back(candidate);
        placed = true;
        break;
      }
    }
    if (!placed) {
      content_groups.push_back({candidate});
    }
  }
  return true;
}

void AppendDuplicateItems(
    std::vector<std::vector<DuplicateFile>>& content_groups, std::uint64_t size,
    std::vector<CleanerItem>& duplicate_items) {
  for (auto& content_group : content_groups) {
    if (content_group.size() < 2) {
      continue;
    }
    std::ranges::sort(content_group, [](const DuplicateFile& left,
                                        const DuplicateFile& right) {
      return left.path.native() < right.path.native();
    });
    CleanerItem item;
    item.category = CleanerCategory::kDuplicateFiles;
    item.label = content_group.front().path.string();
    item.copy_count = content_group.size();
    item.reclaimable_bytes = size * (content_group.size() - 1);
    for (DuplicateFile& copy : content_group) {
      CleanerTarget target;
      target.path = copy.path.string();
      target.bytes = size;
      target.files = 1;
      target.identity = copy.identity;
      target.content_digest = copy.digest;
      item.targets.push_back(std::move(target));
    }
    duplicate_items.push_back(std::move(item));
  }
}

bool ScanDuplicates(const fs::path& root, const std::atomic_bool* cancel,
                    ProgressReporter& progress, CleanerScanResult& result) {
  struct stat root_info{};
  if (::lstat(root.c_str(), &root_info) != 0 || !S_ISDIR(root_info.st_mode)) {
    result.warnings.push_back("custom folder is unavailable: " + root.string());
    return true;
  }
  std::map<std::uint64_t, std::vector<DuplicateFile>> by_size;
  if (!GroupDuplicateCandidates(root, root_info.st_dev, cancel, progress,
                                result, by_size)) {
    return false;
  }
  std::vector<CleanerItem> duplicate_items;
  for (auto& size_group : by_size) {
    std::vector<DuplicateFile>& group = size_group.second;
    if (group.size() < 2) {
      continue;
    }
    std::map<std::uint64_t, std::vector<DuplicateFile>> by_digest;
    if (!DigestDuplicateGroup(group, cancel, progress, result, by_digest)) {
      return false;
    }
    for (auto& digest_group : by_digest) {
      std::vector<DuplicateFile>& bucket = digest_group.second;
      if (bucket.size() < 2) {
        continue;
      }
      std::vector<std::vector<DuplicateFile>> content_groups;
      if (!GroupDuplicateContent(bucket, cancel, progress, result,
                                 content_groups)) {
        return false;
      }
      AppendDuplicateItems(content_groups, size_group.first, duplicate_items);
    }
  }
  std::ranges::sort(duplicate_items,
                    [](const CleanerItem& left, const CleanerItem& right) {
                      return left.label < right.label;
                    });
  for (CleanerItem& item : duplicate_items) {
    result.items.push_back(std::move(item));
  }
  return true;
}

std::int64_t NowSeconds() {
  return std::chrono::duration_cast<std::chrono::seconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

std::string_view CategoryName(CleanerCategory category) {
  switch (category) {
    case CleanerCategory::kApplicationCache:
      return "application_cache";
    case CleanerCategory::kTrash:
      return "trash";
    case CleanerCategory::kDuplicateFiles:
      return "duplicate_files";
    case CleanerCategory::kOldFiles:
      return "old_files";
    case CleanerCategory::kOldFolders:
      return "old_folders";
  }
  return "unknown";
}

std::string_view OutcomeName(CleanerOutcome outcome) {
  switch (outcome) {
    case CleanerOutcome::kDeleted:
      return "deleted";
    case CleanerOutcome::kPartial:
      return "partial";
    case CleanerOutcome::kSkipped:
      return "skipped";
    case CleanerOutcome::kFailed:
      return "failed";
  }
  return "unknown";
}

std::string EscapeLogField(std::string_view text) {
  std::string escaped;
  escaped.reserve(text.size());
  for (const char kChar : text) {
    switch (kChar) {
      case '\t':
        escaped += "\\t";
        break;
      case '\n':
        escaped += "\\n";
        break;
      case '\r':
        escaped += "\\r";
        break;
      case '\\':
        escaped += "\\\\";
        break;
      default:
        escaped.push_back(kChar);
        break;
    }
  }
  return escaped;
}

std::string TimestampUtc() {
  const std::time_t kNow = std::time(nullptr);
  std::tm parts{};
  ::gmtime_r(&kNow, &parts);
  std::array<char, 32> buffer{};
  const std::size_t kLength =
      std::strftime(buffer.data(), buffer.size(), "%Y-%m-%dT%H:%M:%SZ", &parts);
  if (kLength == 0) {
    return {"1970-01-01T00:00:00Z"};
  }
  return {buffer.data()};
}

bool WriteAll(int fd, std::string_view text) {
  std::size_t written = 0;
  while (written < text.size()) {
    const ssize_t kCount =
        ::write(fd, text.data() + written, text.size() - written);
    if (kCount < 0) {
      if (errno == EINTR) {
        continue;
      }
      return false;
    }
    written += static_cast<std::size_t>(kCount);
  }
  return true;
}

struct CleanupContext {
  CleanerCleanupResult result;
  bool log_attempted = false;
  bool log_disabled = false;
  std::string log_error;
  std::optional<fs::path> log_dir;
  ProgressReporter* progress = nullptr;
};

bool PrepareLog(CleanupContext& context) {
  if (context.log_attempted) {
    return !context.log_disabled;
  }
  context.log_attempted = true;
  std::string error;
  const std::optional<fs::path> kBase =
      UserBaseDir("XDG_STATE_HOME", ".local/state", error);
  if (!kBase.has_value()) {
    context.log_disabled = true;
    context.log_error = error;
    return false;
  }
  const fs::path kDir = *kBase / "tauriel";
  std::error_code ec;
  fs::create_directories(kDir, ec);
  if (ec) {
    context.log_disabled = true;
    context.log_error = "cannot create log folder: " + ec.message();
    return false;
  }
  if (::chmod(kDir.c_str(), 0700) != 0) {
    context.log_disabled = true;
    context.log_error = "cannot secure log folder: " + ErrnoMessage(errno);
    return false;
  }
  context.log_dir = kDir;
  return true;
}

void AppendCleanupLog(CleanupContext& context, CleanerCategory category,
                      const CleanerTargetOutcome& outcome) {
  if (context.log_disabled) {
    return;
  }
  if (!PrepareLog(context)) {
    if (context.result.log_warning.empty()) {
      context.result.log_warning = "cleanup log warning: " + context.log_error;
    }
    return;
  }
  if (!context.log_dir.has_value()) {
    context.log_disabled = true;
    if (context.result.log_warning.empty()) {
      context.result.log_warning =
          "cleanup log warning: log folder is unavailable";
    }
    return;
  }
  const fs::path kLogPath = *context.log_dir / "cleaner.log";
  const int kFd =
      ::open(kLogPath.c_str(),
             O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC | O_NOFOLLOW, 0600);
  if (kFd < 0) {
    context.log_disabled = true;
    if (context.result.log_warning.empty()) {
      context.result.log_warning =
          "cleanup log warning: " + ErrnoMessage(errno);
    }
    return;
  }
  std::string line = TimestampUtc();
  line += '\t';
  line += CategoryName(category);
  line += '\t';
  line += EscapeLogField(outcome.path);
  line += '\t';
  line += OutcomeName(outcome.outcome);
  line += '\t';
  line += std::to_string(outcome.bytes_freed);
  line += '\t';
  line += EscapeLogField(outcome.reason);
  line += '\n';
  const bool kWrote = WriteAll(kFd, line);
  const int kWriteError = errno;
  ::close(kFd);
  if (!kWrote) {
    context.log_disabled = true;
    if (context.result.log_warning.empty()) {
      context.result.log_warning =
          "cleanup log warning: " + ErrnoMessage(kWriteError);
    }
  }
}

CleanerOutcome DeriveOutcome(
    const std::vector<CleanerTargetOutcome>& outcomes) {
  if (outcomes.empty()) {
    return CleanerOutcome::kSkipped;
  }
  bool all_deleted = true;
  bool all_skipped = true;
  bool all_failed = true;
  for (const CleanerTargetOutcome& outcome : outcomes) {
    all_deleted = all_deleted && outcome.outcome == CleanerOutcome::kDeleted;
    all_skipped = all_skipped && outcome.outcome == CleanerOutcome::kSkipped;
    all_failed = all_failed && outcome.outcome == CleanerOutcome::kFailed;
  }
  if (all_deleted) {
    return CleanerOutcome::kDeleted;
  }
  if (all_skipped) {
    return CleanerOutcome::kSkipped;
  }
  if (all_failed) {
    return CleanerOutcome::kFailed;
  }
  return CleanerOutcome::kPartial;
}

void AddTargetOutcome(CleanerItemResult& result, const std::string& path,
                      CleanerOutcome outcome, std::uint64_t bytes_freed,
                      std::string reason) {
  result.targets.push_back(CleanerTargetOutcome{
      .path = path,
      .outcome = outcome,
      .bytes_freed = bytes_freed,
      .reason = std::move(reason),
  });
}

void FinalizeItem(CleanupContext& context, CleanerCategory category,
                  CleanerItemResult item_result) {
  item_result.outcome = DeriveOutcome(item_result.targets);
  for (const CleanerTargetOutcome& outcome : item_result.targets) {
    if (outcome.outcome == CleanerOutcome::kDeleted) {
      ++context.result.deleted_targets;
    } else if (outcome.outcome == CleanerOutcome::kPartial) {
      ++context.result.partial_targets;
    } else if (outcome.outcome == CleanerOutcome::kSkipped) {
      ++context.result.skipped_targets;
    } else {
      ++context.result.failed_targets;
    }
    context.result.freed_bytes += outcome.bytes_freed;
    AppendCleanupLog(context, category, outcome);
    if (context.progress != nullptr) {
      context.progress->Advance(outcome.path);
    }
  }
  context.result.items.push_back(std::move(item_result));
}

bool IsForbiddenTarget(const fs::path& raw) {
  const fs::path kPath = raw.lexically_normal();
  static constexpr std::array<const char*, 10> kForbidden = {
      "/",     "/boot", "/etc", "/usr", "/var",
      "/home", "/proc", "/sys", "/dev", "/tmp",
  };
  for (const char* const kPathName : kForbidden) {
    if (kPath == fs::path(kPathName)) {
      return true;
    }
  }
  const std::optional<fs::path> kHome = MaybeHomeCanonical();
  return kHome.has_value() && kPath == *kHome;
}

bool ValidateTargetPath(const std::string& raw, const fs::path& root,
                        bool immediate_child, fs::path& output,
                        std::string& error) {
  if (HasTraversalArtifact(raw)) {
    error = "invalid target path";
    return false;
  }
  const fs::path kInput(raw);
  const fs::path kParent = kInput.parent_path();
  std::error_code ec;
  const fs::path kCanonicalParent = fs::canonical(kParent, ec);
  if (ec) {
    error = "target parent is unavailable";
    return false;
  }
  if (kCanonicalParent != kParent) {
    error = "target parent is a symlink or unstable";
    return false;
  }
  if (!IsStrictlyBelow(kInput, root)) {
    error = "target is outside allowed root";
    return false;
  }
  if (immediate_child && kInput.parent_path() != root) {
    error = "target is not an immediate child";
    return false;
  }
  if (IsForbiddenTarget(kInput)) {
    error = "target is protected";
    return false;
  }
  output = kInput;
  return true;
}

struct RemoveResult {
  std::uint64_t bytes = 0;
  std::uint64_t entries = 0;
  std::string error;
};

void RemoveTreeNoFollow(const fs::path& path, dev_t allowed_dev, int depth,
                        RemoveResult& result) {
  if (!result.error.empty()) {
    return;
  }
  if (depth > kMaxDepth) {
    result.error = "folder depth limit reached";
    return;
  }
  struct stat info{};
  if (::lstat(path.c_str(), &info) != 0) {
    result.error =
        "cannot inspect " + path.string() + ": " + ErrnoMessage(errno);
    return;
  }
  if (S_ISLNK(info.st_mode)) {
    if (depth == 0) {
      result.error = "target is a symlink: " + path.string();
      return;
    }
    if (::unlink(path.c_str()) != 0) {
      result.error =
          "cannot remove " + path.string() + ": " + ErrnoMessage(errno);
      return;
    }
    ++result.entries;
    return;
  }
  if (S_ISDIR(info.st_mode)) {
    if (info.st_dev != allowed_dev) {
      result.error = "different filesystem: " + path.string();
      return;
    }
    std::vector<fs::path> children;
    std::string error;
    if (!ListSorted(path, children, error)) {
      result.error = "cannot read " + path.string() + ": " + error;
      return;
    }
    for (const fs::path& child : children) {
      RemoveTreeNoFollow(child, allowed_dev, depth + 1, result);
      if (!result.error.empty()) {
        return;
      }
    }
    if (::rmdir(path.c_str()) != 0) {
      result.error =
          "cannot remove " + path.string() + ": " + ErrnoMessage(errno);
      return;
    }
    ++result.entries;
    return;
  }
  if (info.st_dev != allowed_dev) {
    result.error = "different filesystem: " + path.string();
    return;
  }
  if (::unlink(path.c_str()) != 0) {
    result.error =
        "cannot remove " + path.string() + ": " + ErrnoMessage(errno);
    return;
  }
  if (S_ISREG(info.st_mode) && info.st_size > 0) {
    result.bytes += static_cast<std::uint64_t>(info.st_size);
  }
  ++result.entries;
}

bool RemoveSingleFile(const fs::path& path, std::string& error) {
  if (::unlink(path.c_str()) != 0) {
    error = "cannot remove " + path.string() + ": " + ErrnoMessage(errno);
    return false;
  }
  return true;
}

bool RemoveTrashCompanion(const CleanerTarget& target,
                          const TrashLocation& trash, std::string& error) {
  if (target.companion_path.empty()) {
    return true;
  }
  if (!trash.info.has_value()) {
    error = "trash info folder is unavailable";
    return false;
  }
  const fs::path kExpected =
      *trash.info / (fs::path(target.path).filename().string() + ".trashinfo");
  if (target.companion_path != kExpected.string()) {
    error = "trash info path is invalid";
    return false;
  }
  struct stat info{};
  if (::lstat(kExpected.c_str(), &info) != 0) {
    if (errno == ENOENT) {
      return true;
    }
    error = "cannot inspect trash info: " + ErrnoMessage(errno);
    return false;
  }
  if (!S_ISREG(info.st_mode)) {
    error = "trash info is not a regular file";
    return false;
  }
  return RemoveSingleFile(kExpected, error);
}

struct ActiveRoot {
  const char* name;
  fs::path path;
};

bool ValidateScanOptions(const CleanerScanOptions& options,
                         CleanerScanResult& result) {
  if (!options.custom_root.has_value() ||
      (options.custom_mode != CleanerCustomMode::kOldFiles &&
       options.custom_mode != CleanerCustomMode::kOldFolders) ||
      options.old_age_days >= 1) {
    return true;
  }
  result.warnings.emplace_back("older-than age must be at least one day");
  return false;
}

std::optional<fs::path> ResolveCacheScanRoot(const CleanerScanOptions& options,
                                             CleanerScanResult& result) {
  if (!options.include_app_cache) {
    return std::nullopt;
  }
  std::string base_error;
  const std::optional<fs::path> kCacheBase =
      UserBaseDir("XDG_CACHE_HOME", ".cache", base_error);
  if (!kCacheBase.has_value()) {
    result.warnings.push_back(base_error);
    return std::nullopt;
  }
  std::string error;
  const std::optional<fs::path> kCacheRoot =
      ResolveDirectory(*kCacheBase, true, error);
  if (!kCacheRoot.has_value()) {
    result.warnings.push_back("application cache location unavailable: " +
                              error);
  }
  return kCacheRoot;
}

bool ResolveCustomScanRoot(const CleanerScanOptions& options,
                           CleanerScanResult& result,
                           std::optional<fs::path>& custom_root) {
  if (!options.custom_root.has_value()) {
    return true;
  }
  std::string error;
  custom_root = ResolveCustomRoot(*options.custom_root, error);
  if (custom_root.has_value()) {
    return true;
  }
  result.warnings.push_back(error);
  return false;
}

bool CheckActiveRootOverlap(const std::optional<fs::path>& cache_root,
                            bool include_trash, const TrashLocation& trash,
                            const std::optional<fs::path>& custom_root,
                            CleanerScanResult& result) {
  std::vector<ActiveRoot> active_roots;
  if (cache_root.has_value()) {
    active_roots.push_back(
        ActiveRoot{.name = "application cache", .path = *cache_root});
  }
  if (include_trash && trash.root.has_value()) {
    active_roots.push_back(ActiveRoot{.name = "trash", .path = *trash.root});
  }
  if (custom_root.has_value()) {
    active_roots.push_back(
        ActiveRoot{.name = "custom folder", .path = *custom_root});
  }
  for (std::size_t i = 0; i < active_roots.size(); ++i) {
    for (std::size_t j = i + 1; j < active_roots.size(); ++j) {
      if (RootsOverlap(active_roots[i].path, active_roots[j].path)) {
        result.warnings.push_back(std::string("active scan roots overlap: ") +
                                  active_roots[i].name + " and " +
                                  active_roots[j].name);
        result.items.clear();
        return false;
      }
    }
  }
  return true;
}

void RunConfiguredScans(const CleanerScanOptions& options,
                        const std::optional<fs::path>& cache_root,
                        const TrashLocation& trash,
                        const std::optional<fs::path>& custom_root,
                        const std::atomic_bool* cancel,
                        ProgressReporter& progress, CleanerScanResult& result) {
  const std::int64_t kNow = NowSeconds();
  if (cache_root.has_value() &&
      !ScanCache(*cache_root, cancel, progress, result)) {
    return;
  }
  if (options.include_trash && !ScanTrash(trash, cancel, progress, result)) {
    return;
  }
  if (!custom_root.has_value()) {
    return;
  }
  result.canonical_custom_root = custom_root->string();
  bool ok = true;
  switch (options.custom_mode) {
    case CleanerCustomMode::kDuplicates:
      ok = ScanDuplicates(*custom_root, cancel, progress, result);
      break;
    case CleanerCustomMode::kOldFiles:
      ok = ScanOldFiles(*custom_root, options, kNow, cancel, progress, result);
      break;
    case CleanerCustomMode::kOldFolders:
      ok =
          ScanOldFolders(*custom_root, options, kNow, cancel, progress, result);
      break;
  }
  if (!ok) {
    result.cancelled = true;
  }
}

}  // namespace

CleanerScanResult CleanerService::Scan(
    const CleanerScanOptions& options, const std::atomic_bool* cancel,
    const CleanerProgressCallback& progress) {
  CleanerScanResult result;
  ProgressReporter reporter;
  reporter.callback = progress;
  reporter.Begin(CleanerPhase::kScanning, 0);
  if (CancelRequested(cancel)) {
    result.cancelled = true;
    reporter.Finish();
    return result;
  }
  if (!ValidateScanOptions(options, result)) {
    reporter.Finish();
    return result;
  }
  const auto kCacheRoot = ResolveCacheScanRoot(options, result);

  TrashLocation trash;
  if (options.include_trash) {
    trash = ResolveTrashLocation();
  }

  std::optional<fs::path> custom_root;
  if (!ResolveCustomScanRoot(options, result, custom_root)) {
    reporter.Finish();
    return result;
  }
  if (!CheckActiveRootOverlap(kCacheRoot, options.include_trash, trash,
                              custom_root, result)) {
    reporter.Finish();
    return result;
  }
  RunConfiguredScans(options, kCacheRoot, trash, custom_root, cancel, reporter,
                     result);
  reporter.Finish();
  return result;
}

namespace {

struct CleanupRoot {
  std::optional<fs::path> path;
  dev_t dev = 0;
  std::string error;
};

CleanupRoot LoadCacheRoot() {
  CleanupRoot root;
  std::string base_error;
  const std::optional<fs::path> kBase =
      UserBaseDir("XDG_CACHE_HOME", ".cache", base_error);
  if (!kBase.has_value()) {
    root.error = base_error;
    return root;
  }
  std::string error;
  const std::optional<fs::path> kResolved =
      ResolveDirectory(*kBase, true, error);
  if (!kResolved.has_value()) {
    root.error = error;
    return root;
  }
  struct stat info{};
  if (::lstat(kResolved->c_str(), &info) != 0 || !S_ISDIR(info.st_mode)) {
    root.error = "application cache root is unavailable";
    return root;
  }
  root.path = *kResolved;
  root.dev = info.st_dev;
  return root;
}

CleanupRoot LoadCustomRoot(const std::string& raw) {
  CleanupRoot root;
  if (raw.empty()) {
    root.error = "custom folder path is missing from scan result";
    return root;
  }
  std::string error;
  const std::optional<fs::path> kResolved = ResolveCustomRoot(raw, error);
  if (!kResolved.has_value()) {
    root.error = error;
    return root;
  }
  struct stat info{};
  if (::lstat(kResolved->c_str(), &info) != 0 || !S_ISDIR(info.st_mode)) {
    root.error = "custom folder is unavailable";
    return root;
  }
  root.path = *kResolved;
  root.dev = info.st_dev;
  return root;
}

bool InspectTarget(const CleanerTarget& target, const fs::path& root,
                   bool immediate_child, fs::path& path, struct stat& info,
                   bool& missing, std::string& error) {
  missing = false;
  if (!ValidateTargetPath(target.path, root, immediate_child, path, error)) {
    return false;
  }
  if (::lstat(path.c_str(), &info) != 0) {
    if (errno == ENOENT) {
      missing = true;
      error = "target no longer exists";
    } else {
      error = "cannot inspect target: " + ErrnoMessage(errno);
    }
    return false;
  }
  if (S_ISLNK(info.st_mode)) {
    error = "target is a symlink";
    return false;
  }
  return true;
}

void AddSkippedOutcomes(CleanerItemResult& result, const CleanerItem& item,
                        const std::optional<std::string>& exclude_path,
                        CleanerOutcome outcome, const std::string& reason) {
  for (const CleanerTarget& target : item.targets) {
    if (exclude_path.has_value() && target.path == *exclude_path) {
      continue;
    }
    AddTargetOutcome(result, target.path, outcome, 0, reason);
  }
}

void CleanupCacheItem(CleanupContext& context, const CleanerItem& item,
                      int index, const CleanupRoot& cache_root,
                      const std::atomic_bool* cancel) {
  CleanerItemResult item_result;
  item_result.item_index = index;
  if (CancelRequested(cancel)) {
    context.result.cancelled = true;
    AddSkippedOutcomes(item_result, item, std::nullopt,
                       CleanerOutcome::kSkipped, "cancelled");
    FinalizeItem(context, item.category, std::move(item_result));
    return;
  }
  if (!cache_root.path.has_value()) {
    AddSkippedOutcomes(item_result, item, std::nullopt, CleanerOutcome::kFailed,
                       cache_root.error);
    FinalizeItem(context, item.category, std::move(item_result));
    return;
  }
  for (const CleanerTarget& target : item.targets) {
    fs::path path;
    struct stat info{};
    bool missing = false;
    std::string error;
    if (!InspectTarget(target, *cache_root.path, true, path, info, missing,
                       error)) {
      AddTargetOutcome(item_result, target.path, CleanerOutcome::kSkipped, 0,
                       error);
      continue;
    }
    if (target.directory != S_ISDIR(info.st_mode)) {
      AddTargetOutcome(item_result, target.path, CleanerOutcome::kSkipped, 0,
                       "target type changed");
      continue;
    }
    if (info.st_dev != cache_root.dev) {
      AddTargetOutcome(item_result, target.path, CleanerOutcome::kSkipped, 0,
                       "target is on a different filesystem");
      continue;
    }
    if (!SameInode(target.identity, info)) {
      AddTargetOutcome(item_result, target.path, CleanerOutcome::kSkipped, 0,
                       "target changed after scan");
      continue;
    }
    RemoveResult removed;
    RemoveTreeNoFollow(path, cache_root.dev, 0, removed);
    if (removed.error.empty()) {
      AddTargetOutcome(item_result, target.path, CleanerOutcome::kDeleted,
                       removed.bytes, {});
    } else if (removed.entries > 0) {
      AddTargetOutcome(item_result, target.path, CleanerOutcome::kPartial,
                       removed.bytes, removed.error);
    } else {
      AddTargetOutcome(item_result, target.path, CleanerOutcome::kFailed,
                       removed.bytes, removed.error);
    }
  }
  FinalizeItem(context, item.category, std::move(item_result));
}

void CleanupTrashTarget(CleanerItemResult& item_result,
                        const CleanerTarget& target, const TrashLocation& trash,
                        const fs::path& files_root, dev_t files_dev) {
  if (!target.companion_path.empty()) {
    if (!trash.info.has_value()) {
      AddTargetOutcome(item_result, target.path, CleanerOutcome::kSkipped, 0,
                       "trash info folder is unavailable");
      return;
    }
    const fs::path kExpected =
        *trash.info /
        (fs::path(target.path).filename().string() + ".trashinfo");
    if (target.companion_path != kExpected.string()) {
      AddTargetOutcome(item_result, target.path, CleanerOutcome::kSkipped, 0,
                       "trash info path is invalid");
      return;
    }
  }
  fs::path path;
  struct stat info{};
  bool missing = false;
  std::string error;
  if (!InspectTarget(target, files_root, true, path, info, missing, error)) {
    if (!missing) {
      AddTargetOutcome(item_result, target.path, CleanerOutcome::kSkipped, 0,
                       error);
      return;
    }
    std::string info_error;
    if (!RemoveTrashCompanion(target, trash, info_error)) {
      AddTargetOutcome(item_result, target.path, CleanerOutcome::kPartial, 0,
                       "data already gone; " + info_error);
    } else {
      AddTargetOutcome(item_result, target.path, CleanerOutcome::kDeleted, 0,
                       "data already gone");
    }
    return;
  }
  if (target.directory != S_ISDIR(info.st_mode)) {
    AddTargetOutcome(item_result, target.path, CleanerOutcome::kSkipped, 0,
                     "target type changed");
    return;
  }
  if (info.st_dev != files_dev || !SameIdentity(target.identity, info)) {
    AddTargetOutcome(item_result, target.path, CleanerOutcome::kSkipped, 0,
                     "target changed or is on a different filesystem");
    return;
  }
  RemoveResult removed;
  RemoveTreeNoFollow(path, files_dev, 0, removed);
  if (!removed.error.empty()) {
    AddTargetOutcome(item_result, target.path,
                     removed.entries > 0 ? CleanerOutcome::kPartial
                                         : CleanerOutcome::kFailed,
                     removed.bytes, removed.error);
    return;
  }
  std::string info_error;
  if (!RemoveTrashCompanion(target, trash, info_error)) {
    AddTargetOutcome(item_result, target.path, CleanerOutcome::kPartial,
                     removed.bytes,
                     "data removed but info removal failed: " + info_error);
  } else {
    AddTargetOutcome(item_result, target.path, CleanerOutcome::kDeleted,
                     removed.bytes, {});
  }
}

void CleanupTrashItem(CleanupContext& context, const CleanerItem& item,
                      int index, const TrashLocation& trash,
                      const std::atomic_bool* cancel) {
  CleanerItemResult item_result;
  item_result.item_index = index;
  if (CancelRequested(cancel)) {
    context.result.cancelled = true;
    AddSkippedOutcomes(item_result, item, std::nullopt,
                       CleanerOutcome::kSkipped, "cancelled");
    FinalizeItem(context, item.category, std::move(item_result));
    return;
  }
  if (!trash.error.empty() || !trash.files.has_value()) {
    const std::string kError =
        trash.error.empty() ? "trash files folder is unavailable" : trash.error;
    AddSkippedOutcomes(item_result, item, std::nullopt, CleanerOutcome::kFailed,
                       kError);
    FinalizeItem(context, item.category, std::move(item_result));
    return;
  }
  struct stat files_info{};
  if (::lstat(trash.files->c_str(), &files_info) != 0) {
    AddSkippedOutcomes(item_result, item, std::nullopt, CleanerOutcome::kFailed,
                       "trash files folder is unavailable");
    FinalizeItem(context, item.category, std::move(item_result));
    return;
  }
  for (const CleanerTarget& target : item.targets) {
    CleanupTrashTarget(item_result, target, trash, *trash.files,
                       files_info.st_dev);
  }
  FinalizeItem(context, item.category, std::move(item_result));
}

void CleanupOldFileItem(CleanupContext& context, const CleanerItem& item,
                        int index, const CleanupRoot& custom_root,
                        const std::atomic_bool* cancel) {
  CleanerItemResult item_result;
  item_result.item_index = index;
  if (CancelRequested(cancel)) {
    context.result.cancelled = true;
    AddSkippedOutcomes(item_result, item, std::nullopt,
                       CleanerOutcome::kSkipped, "cancelled");
    FinalizeItem(context, item.category, std::move(item_result));
    return;
  }
  if (!custom_root.path.has_value()) {
    AddSkippedOutcomes(item_result, item, std::nullopt, CleanerOutcome::kFailed,
                       custom_root.error);
    FinalizeItem(context, item.category, std::move(item_result));
    return;
  }
  for (const CleanerTarget& target : item.targets) {
    fs::path path;
    struct stat info{};
    bool missing = false;
    std::string error;
    if (!InspectTarget(target, *custom_root.path, false, path, info, missing,
                       error)) {
      AddTargetOutcome(item_result, target.path, CleanerOutcome::kSkipped, 0,
                       error);
      continue;
    }
    if (!S_ISREG(info.st_mode)) {
      AddTargetOutcome(item_result, target.path, CleanerOutcome::kSkipped, 0,
                       "target is no longer a regular file");
      continue;
    }
    if (info.st_dev != custom_root.dev ||
        !SameIdentity(target.identity, info)) {
      AddTargetOutcome(item_result, target.path, CleanerOutcome::kSkipped, 0,
                       "file changed after scan");
      continue;
    }
    const std::uint64_t kBytes =
        info.st_size > 0 ? static_cast<std::uint64_t>(info.st_size) : 0;
    if (!RemoveSingleFile(path, error)) {
      AddTargetOutcome(item_result, target.path, CleanerOutcome::kFailed, 0,
                       error);
      continue;
    }
    AddTargetOutcome(item_result, target.path, CleanerOutcome::kDeleted, kBytes,
                     {});
  }
  FinalizeItem(context, item.category, std::move(item_result));
}

void CleanupOldFolderItem(CleanupContext& context, const CleanerItem& item,
                          int index, const CleanupRoot& custom_root,
                          const std::atomic_bool* cancel) {
  CleanerItemResult item_result;
  item_result.item_index = index;
  if (CancelRequested(cancel)) {
    context.result.cancelled = true;
    AddSkippedOutcomes(item_result, item, std::nullopt,
                       CleanerOutcome::kSkipped, "cancelled");
    FinalizeItem(context, item.category, std::move(item_result));
    return;
  }
  if (!custom_root.path.has_value()) {
    AddSkippedOutcomes(item_result, item, std::nullopt, CleanerOutcome::kFailed,
                       custom_root.error);
    FinalizeItem(context, item.category, std::move(item_result));
    return;
  }
  for (const CleanerTarget& target : item.targets) {
    fs::path path;
    struct stat info{};
    bool missing = false;
    std::string error;
    if (!InspectTarget(target, *custom_root.path, false, path, info, missing,
                       error)) {
      AddTargetOutcome(item_result, target.path, CleanerOutcome::kSkipped, 0,
                       error);
      continue;
    }
    if (!S_ISDIR(info.st_mode) || info.st_dev != custom_root.dev ||
        !SameInode(target.identity, info)) {
      AddTargetOutcome(item_result, target.path, CleanerOutcome::kSkipped, 0,
                       "folder changed after scan");
      continue;
    }
    FolderCheck check;
    ProgressReporter no_progress;
    CheckOldFolderTree(path, ".", custom_root.dev, item.cutoff_sec, nullptr,
                       no_progress, check, 0);
    if (!check.eligible || check.hard_fail ||
        (check.files == 0 && check.dir_newer) ||
        check.digest != target.snapshot_digest || check.bytes != target.bytes ||
        check.files != target.files) {
      AddTargetOutcome(item_result, target.path, CleanerOutcome::kSkipped, 0,
                       "folder contents changed after scan");
      continue;
    }
    RemoveResult removed;
    RemoveTreeNoFollow(path, custom_root.dev, 0, removed);
    if (removed.error.empty()) {
      AddTargetOutcome(item_result, target.path, CleanerOutcome::kDeleted,
                       removed.bytes, {});
    } else if (removed.entries > 0) {
      AddTargetOutcome(item_result, target.path, CleanerOutcome::kPartial,
                       removed.bytes, removed.error);
    } else {
      AddTargetOutcome(item_result, target.path, CleanerOutcome::kFailed,
                       removed.bytes, removed.error);
    }
  }
  FinalizeItem(context, item.category, std::move(item_result));
}

bool VerifyDuplicateFile(const CleanerTarget& target, const fs::path& root,
                         dev_t root_dev, fs::path& path, struct stat& info,
                         std::string& error) {
  bool missing = false;
  if (!InspectTarget(target, root, false, path, info, missing, error)) {
    return false;
  }
  if (!S_ISREG(info.st_mode)) {
    error = "copy is no longer a regular file";
    return false;
  }
  if (info.st_dev != root_dev || !SameIdentity(target.identity, info)) {
    error = "copy identity changed after scan";
    return false;
  }
  std::uint64_t digest = 0;
  if (!ComputeFileDigest(path, digest, error)) {
    return false;
  }
  if (digest != target.content_digest) {
    error = "copy content changed after scan";
    return false;
  }
  return true;
}

void CleanupDuplicateCopy(CleanerItemResult& item_result,
                          const CleanerTarget& target, const fs::path& root,
                          dev_t root_dev) {
  fs::path path;
  struct stat info{};
  std::string error;
  if (!VerifyDuplicateFile(target, root, root_dev, path, info, error)) {
    AddTargetOutcome(item_result, target.path, CleanerOutcome::kSkipped, 0,
                     error);
    return;
  }
  const auto kBytes =
      info.st_size > 0 ? static_cast<std::uint64_t>(info.st_size) : 0;
  if (!RemoveSingleFile(path, error)) {
    AddTargetOutcome(item_result, target.path, CleanerOutcome::kFailed, 0,
                     error);
    return;
  }
  AddTargetOutcome(item_result, target.path, CleanerOutcome::kDeleted, kBytes,
                   {});
}

void AddCancelledDuplicateOutcomes(CleanerItemResult& item_result,
                                   const CleanerItem& item,
                                   std::size_t keep_index,
                                   std::size_t start_index) {
  for (std::size_t j = start_index; j < item.targets.size(); ++j) {
    if (j != keep_index) {
      AddTargetOutcome(item_result, item.targets[j].path,
                       CleanerOutcome::kSkipped, 0, "cancelled");
    }
  }
}

void CleanupDuplicateItem(CleanupContext& context, const CleanerItem& item,
                          int index, const CleanerSelection& selection,
                          const CleanupRoot& custom_root,
                          const std::atomic_bool* cancel) {
  CleanerItemResult item_result;
  item_result.item_index = index;
  if (CancelRequested(cancel)) {
    context.result.cancelled = true;
    AddSkippedOutcomes(item_result, item, selection.keep_path,
                       CleanerOutcome::kSkipped, "cancelled");
    FinalizeItem(context, item.category, std::move(item_result));
    return;
  }
  if (!custom_root.path.has_value()) {
    AddSkippedOutcomes(item_result, item, selection.keep_path,
                       CleanerOutcome::kFailed, custom_root.error);
    FinalizeItem(context, item.category, std::move(item_result));
    return;
  }
  std::size_t keep_index = item.targets.size();
  if (selection.keep_path.has_value()) {
    for (std::size_t i = 0; i < item.targets.size(); ++i) {
      if (item.targets[i].path == *selection.keep_path) {
        keep_index = i;
        break;
      }
    }
  }
  if (keep_index == item.targets.size()) {
    AddSkippedOutcomes(item_result, item, selection.keep_path,
                       CleanerOutcome::kSkipped,
                       "keep copy is missing from the duplicate group");
    FinalizeItem(context, item.category, std::move(item_result));
    return;
  }
  const CleanerTarget& keep_target = item.targets[keep_index];
  fs::path keep_path;
  struct stat keep_info{};
  std::string keep_error;
  if (!VerifyDuplicateFile(keep_target, *custom_root.path, custom_root.dev,
                           keep_path, keep_info, keep_error)) {
    AddSkippedOutcomes(
        item_result, item, std::optional<std::string>(keep_target.path),
        CleanerOutcome::kSkipped, "keep copy is invalid: " + keep_error);
    FinalizeItem(context, item.category, std::move(item_result));
    return;
  }
  for (std::size_t i = 0; i < item.targets.size(); ++i) {
    if (i == keep_index) {
      continue;
    }
    if (CancelRequested(cancel)) {
      context.result.cancelled = true;
      AddCancelledDuplicateOutcomes(item_result, item, keep_index, i);
      break;
    }
    CleanupDuplicateCopy(item_result, item.targets[i], *custom_root.path,
                         custom_root.dev);
  }
  FinalizeItem(context, item.category, std::move(item_result));
}

std::uint64_t CleanupTargetTotal(
    const CleanerScanResult& scan,
    const std::vector<CleanerSelection>& selections) {
  std::unordered_set<int> seen_items;
  std::uint64_t total = 0;
  for (const CleanerSelection& selection : selections) {
    if (selection.item_index < 0 ||
        static_cast<std::size_t>(selection.item_index) >= scan.items.size() ||
        !seen_items.insert(selection.item_index).second) {
      continue;
    }
    const CleanerItem& item =
        scan.items[static_cast<std::size_t>(selection.item_index)];
    if (item.category != CleanerCategory::kDuplicateFiles) {
      total += item.targets.size();
      continue;
    }
    const bool kHasKeep =
        selection.keep_path.has_value() &&
        std::ranges::any_of(item.targets,
                            [&selection](const CleanerTarget& target) {
                              return target.path == *selection.keep_path;
                            });
    total += kHasKeep && !item.targets.empty() ? item.targets.size() - 1
                                               : item.targets.size();
  }
  return total;
}

}  // namespace

CleanerCleanupResult CleanerService::Cleanup(
    const CleanerScanResult& scan,
    const std::vector<CleanerSelection>& selections,
    const std::atomic_bool* cancel, const CleanerProgressCallback& progress) {
  CleanupContext context;
  ProgressReporter reporter;
  reporter.callback = progress;
  reporter.Begin(CleanerPhase::kCleaning, CleanupTargetTotal(scan, selections));
  context.progress = &reporter;
  if (CancelRequested(cancel)) {
    context.result.cancelled = true;
  }
  const CleanupRoot kCacheRoot = LoadCacheRoot();
  const CleanupRoot kCustomRoot = LoadCustomRoot(scan.canonical_custom_root);
  const TrashLocation kTrash = ResolveTrashLocation();
  std::unordered_set<int> seen_items;
  for (const CleanerSelection& selection : selections) {
    if (selection.item_index < 0 ||
        static_cast<std::size_t>(selection.item_index) >= scan.items.size()) {
      continue;
    }
    if (!seen_items.insert(selection.item_index).second) {
      continue;
    }
    const CleanerItem& item =
        scan.items[static_cast<std::size_t>(selection.item_index)];
    switch (item.category) {
      case CleanerCategory::kApplicationCache:
        CleanupCacheItem(context, item, selection.item_index, kCacheRoot,
                         cancel);
        break;
      case CleanerCategory::kTrash:
        CleanupTrashItem(context, item, selection.item_index, kTrash, cancel);
        break;
      case CleanerCategory::kDuplicateFiles:
        CleanupDuplicateItem(context, item, selection.item_index, selection,
                             kCustomRoot, cancel);
        break;
      case CleanerCategory::kOldFiles:
        CleanupOldFileItem(context, item, selection.item_index, kCustomRoot,
                           cancel);
        break;
      case CleanerCategory::kOldFolders:
        CleanupOldFolderItem(context, item, selection.item_index, kCustomRoot,
                             cancel);
        break;
    }
  }
  reporter.Finish();
  return context.result;
}

}  // namespace tauriel