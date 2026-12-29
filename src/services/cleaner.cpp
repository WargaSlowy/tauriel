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
constexpr std::size_t kMaxScanItems = 1000;
constexpr std::uint64_t kMaxScanTargets = 2000;
constexpr std::size_t kMaxScanWarnings = 20;

bool CancelRequested(const std::atomic_bool* cancel) {
  return cancel != nullptr && cancel->load(std::memory_order_relaxed);
}

struct OwnedFd {
  OwnedFd() = default;
  explicit OwnedFd(int descriptor) : fd(descriptor) {}
  ~OwnedFd() { Reset(); }
  OwnedFd(const OwnedFd&) = delete;
  OwnedFd& operator=(const OwnedFd&) = delete;
  OwnedFd(OwnedFd&& other) noexcept : fd(other.fd) { other.fd = -1; }
  OwnedFd& operator=(OwnedFd&& other) noexcept {
    if (this != &other) {
      Reset();
      fd = other.fd;
      other.fd = -1;
    }
    return *this;
  }
  void Reset(int new_fd = -1) {
    if (fd >= 0) {
      ::close(fd);
    }
    fd = new_fd;
  }
  [[nodiscard]] bool Valid() const { return fd >= 0; }
  int fd = -1;
};

struct DirStream {
  explicit DirStream(DIR* stream) : dir(stream) {}
  ~DirStream() {
    if (dir != nullptr) {
      ::closedir(dir);
    }
  }
  DirStream(const DirStream&) = delete;
  DirStream& operator=(const DirStream&) = delete;
  DirStream(DirStream&& other) noexcept : dir(other.dir) {
    other.dir = nullptr;
  }
  DirStream& operator=(DirStream&& other) noexcept {
    if (this != &other) {
      if (dir != nullptr) {
        ::closedir(dir);
      }
      dir = other.dir;
      other.dir = nullptr;
    }
    return *this;
  }
  DIR* dir = nullptr;
};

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

bool ListNamesAt(int dir_fd, const std::atomic_bool* cancel,
                 std::vector<std::string>& names, bool& cancelled,
                 std::string& error) {
  names.clear();
  cancelled = false;
  if (CancelRequested(cancel)) {
    cancelled = true;
    return false;
  }
  const int kDup = ::fcntl(dir_fd, F_DUPFD_CLOEXEC, 0);
  if (kDup < 0) {
    error = ErrnoMessage(errno);
    return false;
  }
  DirStream stream(::fdopendir(kDup));
  if (stream.dir == nullptr) {
    const int kError = errno;
    ::close(kDup);
    error = ErrnoMessage(kError);
    return false;
  }
  while (true) {
    if (CancelRequested(cancel)) {
      cancelled = true;
      return false;
    }
    errno = 0;
    const struct dirent* entry = ::readdir(stream.dir);
    if (entry == nullptr) {
      if (errno != 0) {
        error = ErrnoMessage(errno);
        return false;
      }
      break;
    }
    if (std::strcmp(entry->d_name, ".") == 0 ||
        std::strcmp(entry->d_name, "..") == 0) {
      continue;
    }
    names.emplace_back(entry->d_name);
  }
  std::ranges::sort(names);
  return true;
}

struct ScanContext {
  CleanerScanResult& result;
  std::uint64_t stored_targets = 0;

  void AddWarning(const std::string& warning) {
    if (result.warnings.size() < kMaxScanWarnings) {
      result.warnings.push_back(warning);
    } else {
      ++result.omitted_warnings;
    }
  }

  void AddItem(CleanerItem item) {
    if (result.items.size() >= kMaxScanItems) {
      result.truncated = true;
      return;
    }
    const std::uint64_t kItemTargets = item.targets.size();
    if (stored_targets + kItemTargets > kMaxScanTargets) {
      result.truncated = true;
      if (item.category != CleanerCategory::kDuplicateFiles) {
        return;
      }
      const std::uint64_t kRemaining = kMaxScanTargets - stored_targets;
      if (kRemaining < 2) {
        return;
      }
      item.targets.resize(static_cast<std::size_t>(kRemaining));
      item.copy_count = kRemaining;
      const std::uint64_t kPerTarget = item.targets[0].bytes;
      item.reclaimable_bytes = kPerTarget * (kRemaining - 1);
    }
    stored_targets += item.targets.size();
    result.items.push_back(std::move(item));
  }

  void FinalizeWarnings() {
    if (!result.truncated) {
      return;
    }
    const std::string kWarning = "scan results truncated";
    if (result.warnings.size() < kMaxScanWarnings) {
      result.warnings.push_back(kWarning);
    } else {
      result.warnings.back() = kWarning;
      ++result.omitted_warnings;
    }
  }
};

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

bool ValidateRootPath(const fs::path& canonical, bool require_owner,
                      std::string_view owner_label, std::string& error) {
  if (canonical == "/" || canonical == "/home" || canonical == "/tmp") {
    error = "protected folder cannot be scanned: " + canonical.string();
    return false;
  }
  static constexpr std::array<const char*, 7> kProtectedTrees = {
      "/boot", "/etc", "/usr", "/var", "/proc", "/sys", "/dev",
  };
  for (const char* const kTree : kProtectedTrees) {
    const fs::path kProtected(kTree);
    if (canonical == kProtected || IsStrictlyBelow(canonical, kProtected)) {
      error = "protected folder cannot be scanned: " + canonical.string();
      return false;
    }
  }
  const std::optional<fs::path> kHome = MaybeHomeCanonical();
  if (kHome.has_value()) {
    if (canonical == *kHome) {
      error = "home folder itself cannot be scanned";
      return false;
    }
    if (IsStrictlyBelow(*kHome, canonical)) {
      error = "folder contains the home directory: " + canonical.string();
      return false;
    }
  }
  if (!require_owner) {
    return true;
  }
  struct stat info{};
  if (::lstat(canonical.c_str(), &info) != 0) {
    error = "cannot inspect " + std::string(owner_label) + ": " +
            ErrnoMessage(errno);
    return false;
  }
  const bool kInsideHome =
      kHome.has_value() && IsStrictlyBelow(canonical, *kHome);
  if (!kInsideHome && info.st_uid != ::geteuid()) {
    error = std::string(owner_label) +
            " is not owned by the current user: " + canonical.string();
    return false;
  }
  return true;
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
  if (!ValidateRootPath(canonical, true, "custom folder", error)) {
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
  OwnedFd files_fd;
  OwnedFd info_fd;
  dev_t files_dev = 0;
};

struct TrashDirCheck {
  OwnedFd fd;
  dev_t dev = 0;
  std::string error;
};

TrashDirCheck InspectTrashDirectory(const fs::path& raw, std::string_view kind,
                                    bool quiet_if_missing) {
  TrashDirCheck result;
  struct stat info{};
  if (::lstat(raw.c_str(), &info) != 0) {
    if (!quiet_if_missing) {
      result.error =
          "trash " + std::string(kind) + " folder not found: " + raw.string();
    }
    return result;
  }
  const std::string kPrefix = "trash " + std::string(kind) + " folder ";
  if (!S_ISDIR(info.st_mode)) {
    result.error = kPrefix + "is not a real directory: " + raw.string();
    return result;
  }
  if (kind == "files" && ::access(raw.c_str(), R_OK | X_OK) != 0) {
    result.error = kPrefix + "is not readable: " + raw.string();
    return result;
  }
  std::error_code ec;
  const fs::path kCanonical = fs::canonical(raw, ec);
  if (ec || kCanonical != raw) {
    result.error = kPrefix + "is not stable: " + raw.string();
    return result;
  }
  const int kFd =
      ::open(raw.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
  if (kFd < 0) {
    result.error = kPrefix + "is not readable: " + raw.string();
    return result;
  }
  struct stat opened{};
  if (::fstat(kFd, &opened) != 0 || !S_ISDIR(opened.st_mode)) {
    ::close(kFd);
    result.error = kPrefix + "is not stable: " + raw.string();
    return result;
  }
  result.fd.Reset(kFd);
  result.dev = opened.st_dev;
  return result;
}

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
  if (!ValidateRootPath(*kRoot, true, "trash location", location.error)) {
    return location;
  }
  location.root = *kRoot;

  const fs::path kFilesRaw = *kRoot / "files";
  TrashDirCheck files = InspectTrashDirectory(kFilesRaw, "files", false);
  if (!files.error.empty()) {
    location.error = std::move(files.error);
  }
  if (files.fd.Valid()) {
    location.files = kFilesRaw;
    location.files_dev = files.dev;
    location.files_fd = std::move(files.fd);
  }

  const fs::path kInfoRaw = *kRoot / "info";
  TrashDirCheck info = InspectTrashDirectory(kInfoRaw, "info", true);
  if (!info.error.empty()) {
    location.info_error = std::move(info.error);
  }
  if (info.fd.Valid()) {
    location.info = kInfoRaw;
    location.info_fd = std::move(info.fd);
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

bool ListSorted(const fs::path& directory, const std::atomic_bool* cancel,
                std::vector<fs::path>& entries, std::string& error,
                bool& cancelled) {
  entries.clear();
  cancelled = false;
  const int kFd = ::open(directory.c_str(),
                         O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
  if (kFd < 0) {
    error = ErrnoMessage(errno);
    return false;
  }
  OwnedFd owned;
  owned.Reset(kFd);
  std::vector<std::string> names;
  if (!ListNamesAt(owned.fd, cancel, names, cancelled, error)) {
    return false;
  }
  entries.reserve(names.size());
  for (const std::string& name : names) {
    entries.push_back(directory / name);
  }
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
  bool cancelled = false;
  if (!ListSorted(directory, cancel, entries, error, cancelled)) {
    if (cancelled) {
      return false;
    }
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
                      std::vector<WalkedFile>& files, ScanContext& scan,
                      int depth) {
  if (depth > kMaxDepth) {
    ++scan.result.skipped;
    scan.AddWarning("folder depth limit reached: " + directory.string());
    return true;
  }
  std::vector<fs::path> entries;
  std::string error;
  bool cancelled = false;
  if (!ListSorted(directory, cancel, entries, error, cancelled)) {
    if (cancelled) {
      return false;
    }
    ++scan.result.skipped;
    scan.AddWarning("cannot read folder " + directory.string() + ": " + error);
    return true;
  }
  for (const fs::path& entry : entries) {
    if (CancelRequested(cancel)) {
      return false;
    }
    progress.Advance(entry.string());
    struct stat info{};
    if (::lstat(entry.c_str(), &info) != 0) {
      ++scan.result.skipped;
      continue;
    }
    if (S_ISLNK(info.st_mode)) {
      ++scan.result.skipped;
      continue;
    }
    if (S_ISDIR(info.st_mode)) {
      if (info.st_dev != allowed_dev) {
        ++scan.result.skipped;
        continue;
      }
      if (!WalkRegularFiles(entry, allowed_dev, cancel, progress, files, scan,
                            depth + 1)) {
        return false;
      }
      continue;
    }
    if (S_ISREG(info.st_mode) && info.st_dev == allowed_dev) {
      files.push_back(WalkedFile{.path = entry, .info = info});
      continue;
    }
    ++scan.result.skipped;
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

enum class IoResult : std::uint8_t { kOk, kCancelled, kError };

ssize_t ReadRetry(int fd, char* buffer, std::size_t size) {
  while (true) {
    const ssize_t kRead = ::read(fd, buffer, size);
    if (kRead >= 0 || errno != EINTR) {
      return kRead;
    }
  }
}

IoResult DigestOpenedFile(int fd, const fs::path& display_path,
                          const CleanerFileIdentity* expected,
                          const std::atomic_bool* cancel, std::uint64_t& digest,
                          std::string& error) {
  struct stat info{};
  if (::fstat(fd, &info) != 0) {
    error =
        "cannot inspect " + display_path.string() + ": " + ErrnoMessage(errno);
    return IoResult::kError;
  }
  if (!S_ISREG(info.st_mode)) {
    error = "file is no longer a regular file: " + display_path.string();
    return IoResult::kError;
  }
  if (expected != nullptr && !SameIdentity(*expected, info)) {
    error = "file identity changed after scan: " + display_path.string();
    return IoResult::kError;
  }
  digest = kFnvOffset;
  std::array<char, kIoBufferSize> buffer{};
  while (true) {
    if (CancelRequested(cancel)) {
      error = "cancelled";
      return IoResult::kCancelled;
    }
    const ssize_t kRead = ReadRetry(fd, buffer.data(), buffer.size());
    if (kRead < 0) {
      error =
          "cannot read " + display_path.string() + ": " + ErrnoMessage(errno);
      return IoResult::kError;
    }
    if (kRead == 0) {
      break;
    }
    for (ssize_t i = 0; i < kRead; ++i) {
      digest ^= static_cast<unsigned char>(buffer[static_cast<std::size_t>(i)]);
      digest *= kFnvPrime;
    }
  }
  return IoResult::kOk;
}

IoResult ComputeFileDigest(const fs::path& path,
                           const CleanerFileIdentity* expected,
                           const std::atomic_bool* cancel,
                           std::uint64_t& digest, std::string& error) {
  const int kFd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
  if (kFd < 0) {
    error = "cannot open " + path.string() + ": " + ErrnoMessage(errno);
    return IoResult::kError;
  }
  OwnedFd owned(kFd);
  return DigestOpenedFile(owned.fd, path, expected, cancel, digest, error);
}

IoResult FilesEqual(const fs::path& first,
                    const CleanerFileIdentity& first_identity,
                    const fs::path& second,
                    const CleanerFileIdentity& second_identity,
                    const std::atomic_bool* cancel, bool& equal,
                    std::string& error) {
  equal = false;
  if (CancelRequested(cancel)) {
    error = "cancelled";
    return IoResult::kCancelled;
  }
  const int kFirstFd = ::open(first.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
  if (kFirstFd < 0) {
    error = "cannot open " + first.string() + ": " + ErrnoMessage(errno);
    return IoResult::kError;
  }
  OwnedFd first_fd(kFirstFd);
  const int kSecondFd =
      ::open(second.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
  if (kSecondFd < 0) {
    error = "cannot open " + second.string() + ": " + ErrnoMessage(errno);
    return IoResult::kError;
  }
  OwnedFd second_fd(kSecondFd);
  struct stat first_info{};
  struct stat second_info{};
  if (::fstat(first_fd.fd, &first_info) != 0 ||
      ::fstat(second_fd.fd, &second_info) != 0) {
    error = "cannot inspect files for comparison: " + ErrnoMessage(errno);
    return IoResult::kError;
  }
  if (!S_ISREG(first_info.st_mode) || !S_ISREG(second_info.st_mode)) {
    error = "file is no longer a regular file";
    return IoResult::kError;
  }
  if (!SameIdentity(first_identity, first_info) ||
      !SameIdentity(second_identity, second_info)) {
    error = "file identity changed after scan";
    return IoResult::kError;
  }
  std::array<char, kIoBufferSize> first_buffer{};
  std::array<char, kIoBufferSize> second_buffer{};
  while (true) {
    if (CancelRequested(cancel)) {
      error = "cancelled";
      return IoResult::kCancelled;
    }
    const ssize_t kFirstRead =
        ReadRetry(first_fd.fd, first_buffer.data(), first_buffer.size());
    if (kFirstRead < 0) {
      error = "cannot read " + first.string() + ": " + ErrnoMessage(errno);
      return IoResult::kError;
    }
    const ssize_t kSecondRead =
        ReadRetry(second_fd.fd, second_buffer.data(), second_buffer.size());
    if (kSecondRead < 0) {
      error = "cannot read " + second.string() + ": " + ErrnoMessage(errno);
      return IoResult::kError;
    }
    if (kFirstRead != kSecondRead) {
      return IoResult::kOk;
    }
    if (kFirstRead == 0) {
      equal = true;
      return IoResult::kOk;
    }
    if (std::memcmp(first_buffer.data(), second_buffer.data(),
                    static_cast<std::size_t>(kFirstRead)) != 0) {
      return IoResult::kOk;
    }
  }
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
  bool cancelled = false;
  if (!ListSorted(directory, cancel, entries, error, cancelled)) {
    if (cancelled) {
      return false;
    }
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

bool ScanCacheEntry(const fs::path& child, dev_t root_dev,
                    const std::atomic_bool* cancel, ProgressReporter& progress,
                    ScanContext& scan) {
  CleanerScanResult& result = scan.result;
  progress.Advance(child.string());
  struct stat info{};
  if (::lstat(child.c_str(), &info) != 0) {
    ++result.skipped;
    return true;
  }
  if (S_ISLNK(info.st_mode)) {
    ++result.skipped;
    return true;
  }
  if (!S_ISREG(info.st_mode) && !S_ISDIR(info.st_mode)) {
    ++result.skipped;
    return true;
  }
  if (S_ISDIR(info.st_mode) && info.st_dev != root_dev) {
    ++result.skipped;
    return true;
  }
  std::uint64_t bytes = 0;
  std::uint64_t files = 0;
  bool directory = false;
  if (S_ISREG(info.st_mode)) {
    bytes = info.st_size > 0 ? static_cast<std::uint64_t>(info.st_size) : 0;
    files = 1;
  } else {
    TreeSummary summary;
    if (!SummarizeTree(child, root_dev, cancel, progress, summary, 0)) {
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
    directory = true;
  }
  CleanerTarget target;
  target.path = child.string();
  target.directory = directory;
  target.bytes = bytes;
  target.files = files;
  target.identity = IdentityFromStat(info);
  CleanerItem item;
  item.category = CleanerCategory::kApplicationCache;
  item.label = target.path;
  item.reclaimable_bytes = bytes;
  item.file_count = files;
  item.targets.push_back(std::move(target));
  scan.AddItem(std::move(item));
  return true;
}

bool ScanCache(const fs::path& root, const std::atomic_bool* cancel,
               ProgressReporter& progress, ScanContext& scan) {
  CleanerScanResult& result = scan.result;
  if (CancelRequested(cancel)) {
    result.cancelled = true;
    return false;
  }
  struct stat root_info{};
  if (::lstat(root.c_str(), &root_info) != 0 || !S_ISDIR(root_info.st_mode)) {
    scan.AddWarning("application cache root is unavailable: " + root.string());
    return true;
  }
  std::vector<fs::path> children;
  std::string error;
  bool cancelled = false;
  if (!ListSorted(root, cancel, children, error, cancelled)) {
    if (cancelled) {
      result.cancelled = true;
      return false;
    }
    scan.AddWarning("cannot read application cache root " + root.string() +
                    ": " + error);
    return true;
  }
  for (const fs::path& child : children) {
    if (CancelRequested(cancel)) {
      result.cancelled = true;
      return false;
    }
    if (!ScanCacheEntry(child, root_info.st_dev, cancel, progress, scan)) {
      return false;
    }
  }
  return true;
}

bool ScanTrashEntry(const fs::path& entry, const TrashLocation& trash,
                    dev_t files_dev, const std::atomic_bool* cancel,
                    ProgressReporter& progress, ScanContext& scan) {
  CleanerScanResult& result = scan.result;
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
  scan.AddItem(std::move(item));
  return true;
}

bool ScanTrash(const TrashLocation& trash, const std::atomic_bool* cancel,
               ProgressReporter& progress, ScanContext& scan) {
  CleanerScanResult& result = scan.result;
  if (CancelRequested(cancel)) {
    result.cancelled = true;
    return false;
  }
  if (!trash.error.empty()) {
    scan.AddWarning(trash.error);
    return true;
  }
  if (!trash.files.has_value()) {
    scan.AddWarning("trash location is unavailable");
    return true;
  }
  if (!trash.info_error.empty()) {
    scan.AddWarning(trash.info_error);
  }
  struct stat files_info{};
  if (::lstat(trash.files->c_str(), &files_info) != 0 ||
      !S_ISDIR(files_info.st_mode)) {
    scan.AddWarning("trash files folder is unavailable: " +
                    trash.files->string());
    return true;
  }
  const dev_t kFilesDev = files_info.st_dev;
  std::vector<fs::path> entries;
  std::string error;
  bool cancelled = false;
  if (!ListSorted(*trash.files, cancel, entries, error, cancelled)) {
    if (cancelled) {
      result.cancelled = true;
      return false;
    }
    scan.AddWarning("cannot read trash files folder " + trash.files->string() +
                    ": " + error);
    return true;
  }
  for (const fs::path& entry : entries) {
    if (CancelRequested(cancel)) {
      result.cancelled = true;
      return false;
    }
    progress.Advance(entry.string());
    if (!ScanTrashEntry(entry, trash, kFilesDev, cancel, progress, scan)) {
      return false;
    }
  }
  return true;
}

bool ScanOldFiles(const fs::path& root, const CleanerScanOptions& options,
                  std::int64_t now_sec, const std::atomic_bool* cancel,
                  ProgressReporter& progress, ScanContext& scan) {
  CleanerScanResult& result = scan.result;
  if (CancelRequested(cancel)) {
    result.cancelled = true;
    return false;
  }
  struct stat root_info{};
  if (::lstat(root.c_str(), &root_info) != 0 || !S_ISDIR(root_info.st_mode)) {
    scan.AddWarning("custom folder is unavailable: " + root.string());
    return true;
  }
  const std::int64_t kCutoff =
      now_sec -
      (static_cast<std::int64_t>(options.old_age_days) * kSecondsPerDay);
  std::vector<WalkedFile> files;
  if (!WalkRegularFiles(root, root_info.st_dev, cancel, progress, files, scan,
                        0)) {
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
    scan.AddItem(std::move(item));
  }
  return true;
}

bool ScanOldFolderEntry(const fs::path& child, dev_t root_dev,
                        std::int64_t cutoff, const std::atomic_bool* cancel,
                        ProgressReporter& progress, ScanContext& scan) {
  CleanerScanResult& result = scan.result;
  progress.Advance(child.string());
  struct stat info{};
  if (::lstat(child.c_str(), &info) != 0 || S_ISLNK(info.st_mode)) {
    ++result.skipped;
    return true;
  }
  if (!S_ISDIR(info.st_mode)) {
    return true;
  }
  if (info.st_dev != root_dev) {
    ++result.skipped;
    return true;
  }
  FolderCheck check;
  if (!CheckOldFolderTree(child, ".", root_dev, cutoff, cancel, progress, check,
                          0)) {
    result.cancelled = true;
    return false;
  }
  if (check.hard_fail) {
    ++result.skipped;
    return true;
  }
  if (!check.eligible || (check.files == 0 && check.dir_newer)) {
    return true;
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
  item.cutoff_sec = cutoff;
  item.targets.push_back(std::move(target));
  scan.AddItem(std::move(item));
  return true;
}

bool ScanOldFolders(const fs::path& root, const CleanerScanOptions& options,
                    std::int64_t now_sec, const std::atomic_bool* cancel,
                    ProgressReporter& progress, ScanContext& scan) {
  CleanerScanResult& result = scan.result;
  if (CancelRequested(cancel)) {
    result.cancelled = true;
    return false;
  }
  struct stat root_info{};
  if (::lstat(root.c_str(), &root_info) != 0 || !S_ISDIR(root_info.st_mode)) {
    scan.AddWarning("custom folder is unavailable: " + root.string());
    return true;
  }
  const std::int64_t kCutoff =
      now_sec -
      (static_cast<std::int64_t>(options.old_age_days) * kSecondsPerDay);
  std::vector<fs::path> children;
  std::string error;
  bool cancelled = false;
  if (!ListSorted(root, cancel, children, error, cancelled)) {
    if (cancelled) {
      result.cancelled = true;
      return false;
    }
    scan.AddWarning("cannot read custom folder " + root.string() + ": " +
                    error);
    return true;
  }
  for (const fs::path& child : children) {
    if (CancelRequested(cancel)) {
      result.cancelled = true;
      return false;
    }
    if (!ScanOldFolderEntry(child, root_info.st_dev, kCutoff, cancel, progress,
                            scan)) {
      return false;
    }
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
    ProgressReporter& progress, ScanContext& scan,
    std::map<std::uint64_t, std::vector<DuplicateFile>>& by_size) {
  CleanerScanResult& result = scan.result;
  std::vector<WalkedFile> files;
  if (!WalkRegularFiles(root, root_dev, cancel, progress, files, scan, 0)) {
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
    ProgressReporter& progress, ScanContext& scan,
    std::map<std::uint64_t, std::vector<DuplicateFile>>& by_digest) {
  CleanerScanResult& result = scan.result;
  for (DuplicateFile& file : group) {
    if (CancelRequested(cancel)) {
      result.cancelled = true;
      return false;
    }
    progress.Advance(file.path.string());
    std::string error;
    const IoResult kDigest = ComputeFileDigest(file.path, &file.identity,
                                               cancel, file.digest, error);
    if (kDigest == IoResult::kCancelled) {
      result.cancelled = true;
      return false;
    }
    if (kDigest == IoResult::kError) {
      ++result.skipped;
      scan.AddWarning(error);
      continue;
    }
    by_digest[file.digest].push_back(file);
  }
  return true;
}

bool GroupDuplicateContent(
    std::vector<DuplicateFile>& bucket, const std::atomic_bool* cancel,
    ProgressReporter& progress, ScanContext& scan,
    std::vector<std::vector<DuplicateFile>>& content_groups) {
  CleanerScanResult& result = scan.result;
  for (DuplicateFile& candidate : bucket) {
    if (CancelRequested(cancel)) {
      result.cancelled = true;
      return false;
    }
    progress.Advance(candidate.path.string());
    bool placed = false;
    for (auto& content_group : content_groups) {
      if (CancelRequested(cancel)) {
        result.cancelled = true;
        return false;
      }
      bool equal = false;
      std::string error;
      const IoResult kCompare =
          FilesEqual(content_group.front().path, content_group.front().identity,
                     candidate.path, candidate.identity, cancel, equal, error);
      if (kCompare == IoResult::kCancelled) {
        result.cancelled = true;
        return false;
      }
      if (kCompare == IoResult::kError) {
        ++result.skipped;
        scan.AddWarning(error);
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

void FlushDuplicateItems(std::vector<CleanerItem>& duplicate_items,
                         ScanContext& scan) {
  std::ranges::sort(duplicate_items,
                    [](const CleanerItem& left, const CleanerItem& right) {
                      return left.label < right.label;
                    });
  for (CleanerItem& item : duplicate_items) {
    scan.AddItem(std::move(item));
  }
  duplicate_items.clear();
}

bool ScanDuplicates(const fs::path& root, const std::atomic_bool* cancel,
                    ProgressReporter& progress, ScanContext& scan) {
  CleanerScanResult& result = scan.result;
  if (CancelRequested(cancel)) {
    result.cancelled = true;
    return false;
  }
  struct stat root_info{};
  if (::lstat(root.c_str(), &root_info) != 0 || !S_ISDIR(root_info.st_mode)) {
    scan.AddWarning("custom folder is unavailable: " + root.string());
    return true;
  }
  std::map<std::uint64_t, std::vector<DuplicateFile>> by_size;
  if (!GroupDuplicateCandidates(root, root_info.st_dev, cancel, progress, scan,
                                by_size)) {
    return false;
  }
  std::vector<CleanerItem> duplicate_items;
  for (auto& size_group : by_size) {
    std::vector<DuplicateFile>& group = size_group.second;
    if (group.size() < 2) {
      continue;
    }
    std::map<std::uint64_t, std::vector<DuplicateFile>> by_digest;
    if (!DigestDuplicateGroup(group, cancel, progress, scan, by_digest)) {
      FlushDuplicateItems(duplicate_items, scan);
      return false;
    }
    for (auto& digest_group : by_digest) {
      std::vector<DuplicateFile>& bucket = digest_group.second;
      if (bucket.size() < 2) {
        continue;
      }
      std::vector<std::vector<DuplicateFile>> content_groups;
      if (!GroupDuplicateContent(bucket, cancel, progress, scan,
                                 content_groups)) {
        AppendDuplicateItems(content_groups, size_group.first, duplicate_items);
        FlushDuplicateItems(duplicate_items, scan);
        return false;
      }
      AppendDuplicateItems(content_groups, size_group.first, duplicate_items);
    }
  }
  FlushDuplicateItems(duplicate_items, scan);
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
  OwnedFd log_dir_fd;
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
  const int kDirFd =
      ::open(kDir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
  if (kDirFd < 0) {
    context.log_disabled = true;
    context.log_error = "cannot open log folder: " + ErrnoMessage(errno);
    return false;
  }
  OwnedFd dir_fd(kDirFd);
  if (::fchmod(dir_fd.fd, 0700) != 0) {
    context.log_disabled = true;
    context.log_error = "cannot secure log folder: " + ErrnoMessage(errno);
    return false;
  }
  context.log_dir_fd = std::move(dir_fd);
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
  if (!context.log_dir_fd.Valid()) {
    context.log_disabled = true;
    if (context.result.log_warning.empty()) {
      context.result.log_warning =
          "cleanup log warning: log folder is unavailable";
    }
    return;
  }
  const int kFd = ::openat(
      context.log_dir_fd.fd, "cleaner.log",
      O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK,
      0600);
  if (kFd < 0) {
    context.log_disabled = true;
    if (context.result.log_warning.empty()) {
      context.result.log_warning =
          "cleanup log warning: " + ErrnoMessage(errno);
    }
    return;
  }
  OwnedFd log_fd(kFd);
  struct stat log_info{};
  if (::fstat(log_fd.fd, &log_info) != 0 || !S_ISREG(log_info.st_mode)) {
    context.log_disabled = true;
    if (context.result.log_warning.empty()) {
      context.result.log_warning =
          "cleanup log warning: log file is not a regular file";
    }
    return;
  }
  if (::fchmod(log_fd.fd, 0600) != 0) {
    context.log_disabled = true;
    if (context.result.log_warning.empty()) {
      context.result.log_warning =
          "cleanup log warning: cannot secure log file: " + ErrnoMessage(errno);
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
  const bool kWrote = WriteAll(log_fd.fd, line);
  const int kWriteError = errno;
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

enum class VerificationState : std::uint8_t { kGone, kStillExists, kUnknown };

struct Verification {
  VerificationState state = VerificationState::kUnknown;
  std::string detail;
};

Verification VerifyPathPresence(const fs::path& path) {
  struct stat info{};
  if (::lstat(path.c_str(), &info) == 0) {
    return Verification{
        .state = VerificationState::kStillExists,
        .detail = "path still exists",
    };
  }
  if (errno == ENOENT || errno == ENOTDIR) {
    return Verification{
        .state = VerificationState::kGone,
        .detail = "path verified gone",
    };
  }
  return Verification{
      .state = VerificationState::kUnknown,
      .detail = "path state unknown: " + ErrnoMessage(errno),
  };
}

Verification VerifyEntryAt(int parent_fd, const std::string& name) {
  struct stat info{};
  if (::fstatat(parent_fd, name.c_str(), &info, AT_SYMLINK_NOFOLLOW) == 0) {
    return Verification{
        .state = VerificationState::kStillExists,
        .detail = "path still exists",
    };
  }
  if (errno == ENOENT || errno == ENOTDIR) {
    return Verification{
        .state = VerificationState::kGone,
        .detail = "path verified gone",
    };
  }
  return Verification{
      .state = VerificationState::kUnknown,
      .detail = "path state unknown: " + ErrnoMessage(errno),
  };
}

void PushTargetOutcome(CleanerItemResult& result, const std::string& path,
                       CleanerOutcome outcome, std::uint64_t bytes_freed,
                       std::string reason, const Verification& verification) {
  if (outcome == CleanerOutcome::kDeleted) {
    if (verification.state != VerificationState::kGone) {
      outcome =
          bytes_freed > 0 ? CleanerOutcome::kPartial : CleanerOutcome::kFailed;
      if (reason.empty()) {
        reason = "deletion could not be verified";
      }
      reason += "; verification: " + verification.detail;
    }
  } else {
    if (!reason.empty()) {
      reason += "; ";
    }
    reason += "verification: " + verification.detail;
  }
  result.targets.push_back(CleanerTargetOutcome{
      .path = path,
      .outcome = outcome,
      .bytes_freed = bytes_freed,
      .reason = std::move(reason),
  });
}

void AddTargetOutcome(CleanerItemResult& result, const std::string& path,
                      CleanerOutcome outcome, std::uint64_t bytes_freed,
                      std::string reason) {
  PushTargetOutcome(result, path, outcome, bytes_freed, std::move(reason),
                    VerifyPathPresence(fs::path(path)));
}

void AddTargetOutcomeVerified(CleanerItemResult& result,
                              const std::string& path, CleanerOutcome outcome,
                              std::uint64_t bytes_freed, std::string reason,
                              const Verification& verification) {
  PushTargetOutcome(result, path, outcome, bytes_freed, std::move(reason),
                    verification);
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

struct ResolvedTarget {
  OwnedFd parent_fd;
  std::string name;
  fs::path path;
};

struct RootHandle {
  const fs::path* path = nullptr;
  dev_t dev = 0;
  int fd = -1;
};

bool SplitRootRelativeParts(const std::string& raw, const RootHandle& root,
                            bool immediate_child,
                            std::vector<std::string>& parts,
                            fs::path& normalized, std::string& error) {
  if (HasTraversalArtifact(raw) || raw.find("//") != std::string::npos) {
    error = "invalid target path";
    return false;
  }
  if (root.path == nullptr || root.fd < 0) {
    error = "target parent is unavailable";
    return false;
  }
  const fs::path kInput(raw);
  const fs::path kRoot = root.path->lexically_normal();
  if (!IsStrictlyBelow(kInput, kRoot)) {
    error = "target is outside allowed root";
    return false;
  }
  if (immediate_child && kInput.parent_path() != kRoot) {
    error = "target is not an immediate child";
    return false;
  }
  if (IsForbiddenTarget(kInput)) {
    error = "target is protected";
    return false;
  }
  auto input_it = kInput.begin();
  for (auto root_it = kRoot.begin(); root_it != kRoot.end();
       ++root_it, ++input_it) {
    if (input_it == kInput.end() || *input_it != *root_it) {
      error = "target is outside allowed root";
      return false;
    }
  }
  std::vector<std::string> relative;
  for (; input_it != kInput.end(); ++input_it) {
    const std::string kPart = input_it->string();
    if (kPart.empty()) {
      error = "invalid target path";
      return false;
    }
    relative.push_back(kPart);
  }
  if (relative.empty()) {
    error = "invalid target path";
    return false;
  }
  parts = std::move(relative);
  normalized = kInput;
  return true;
}

bool OpenParentDirectory(const RootHandle& root,
                         const std::vector<std::string>& parts, OwnedFd& parent,
                         std::string& error) {
  const int kDuplicate = ::fcntl(root.fd, F_DUPFD_CLOEXEC, 0);
  if (kDuplicate < 0) {
    error = "target parent is unavailable";
    return false;
  }
  OwnedFd current(kDuplicate);
  fs::path walked = root.path->lexically_normal();
  for (std::size_t i = 0; i + 1 < parts.size(); ++i) {
    walked /= parts[i];
    const int kChild =
        ::openat(current.fd, parts[i].c_str(),
                 O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (kChild < 0) {
      const int kOpenError = errno;
      if (kOpenError == ELOOP || kOpenError == ENOTDIR) {
        error = "target parent is a symlink or unstable";
      } else if (kOpenError == ENOENT) {
        error = "target parent is unavailable";
      } else {
        error = "target parent is unavailable: " + ErrnoMessage(kOpenError);
      }
      return false;
    }
    OwnedFd next(kChild);
    struct stat info{};
    if (::fstat(next.fd, &info) != 0 || !S_ISDIR(info.st_mode)) {
      error = "target parent is a symlink or unstable";
      return false;
    }
    if (info.st_dev != root.dev) {
      error = "different filesystem: " + walked.string();
      return false;
    }
    current = std::move(next);
  }
  parent = std::move(current);
  return true;
}

bool ResolveTargetParent(const std::string& raw, const RootHandle& root,
                         bool immediate_child, ResolvedTarget& resolved,
                         std::string& error) {
  std::vector<std::string> parts;
  fs::path normalized;
  if (!SplitRootRelativeParts(raw, root, immediate_child, parts, normalized,
                              error)) {
    return false;
  }
  OwnedFd parent;
  if (!OpenParentDirectory(root, parts, parent, error)) {
    return false;
  }
  resolved.parent_fd = std::move(parent);
  resolved.name = parts.back();
  resolved.path = std::move(normalized);
  return true;
}

bool InspectTargetAt(const CleanerTarget& target, const RootHandle& root,
                     bool immediate_child, ResolvedTarget& resolved,
                     struct stat& info, bool& missing, std::string& error) {
  missing = false;
  if (!ResolveTargetParent(target.path, root, immediate_child, resolved,
                           error)) {
    return false;
  }
  if (::fstatat(resolved.parent_fd.fd, resolved.name.c_str(), &info,
                AT_SYMLINK_NOFOLLOW) != 0) {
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

struct RemoveResult {
  std::uint64_t bytes = 0;
  std::uint64_t entries = 0;
  bool cancelled = false;
  std::string error;
};

void MarkRemovalCancelled(RemoveResult& result) {
  result.cancelled = true;
  result.error = "cancelled";
}

struct RemoveExpectation {
  const CleanerFileIdentity* identity = nullptr;
  bool full_identity = false;
};

void RemoveTreeAt(int parent_fd, const std::string& name,
                  const fs::path& display_path, dev_t allowed_dev,
                  const std::atomic_bool* cancel, int depth,
                  RemoveResult& result, RemoveExpectation expectation = {});

bool RemoveListedChildren(int dir_fd, const std::vector<std::string>& names,
                          const fs::path& display_path, dev_t allowed_dev,
                          const std::atomic_bool* cancel, int depth,
                          RemoveResult& result) {
  for (const std::string& child_name : names) {
    if (CancelRequested(cancel)) {
      MarkRemovalCancelled(result);
      return false;
    }
    RemoveTreeAt(dir_fd, child_name, display_path / child_name, allowed_dev,
                 cancel, depth + 1, result);
    if (!result.error.empty() || result.cancelled) {
      return false;
    }
  }
  return true;
}

void RemoveDirectoryAt(int parent_fd, const std::string& name,
                       const fs::path& display_path, const struct stat& info,
                       dev_t allowed_dev, const std::atomic_bool* cancel,
                       int depth, RemoveResult& result) {
  if (info.st_dev != allowed_dev) {
    result.error = "different filesystem: " + display_path.string();
    return;
  }
  const int kChildFd = ::openat(
      parent_fd, name.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
  if (kChildFd < 0) {
    result.error =
        "cannot open " + display_path.string() + ": " + ErrnoMessage(errno);
    return;
  }
  OwnedFd dir_fd(kChildFd);
  struct stat opened{};
  if (::fstat(dir_fd.fd, &opened) != 0 || !S_ISDIR(opened.st_mode) ||
      opened.st_dev != info.st_dev || opened.st_ino != info.st_ino) {
    result.error = "folder changed during removal: " + display_path.string();
    return;
  }
  std::vector<std::string> names;
  bool list_cancelled = false;
  std::string list_error;
  if (!ListNamesAt(dir_fd.fd, cancel, names, list_cancelled, list_error)) {
    if (list_cancelled) {
      MarkRemovalCancelled(result);
    } else {
      result.error = "cannot read " + display_path.string() + ": " + list_error;
    }
    return;
  }
  if (!RemoveListedChildren(dir_fd.fd, names, display_path, allowed_dev, cancel,
                            depth, result)) {
    return;
  }
  if (CancelRequested(cancel)) {
    MarkRemovalCancelled(result);
    return;
  }
  struct stat current{};
  if (::fstatat(parent_fd, name.c_str(), &current, AT_SYMLINK_NOFOLLOW) != 0 ||
      !S_ISDIR(current.st_mode) || current.st_dev != opened.st_dev ||
      current.st_ino != opened.st_ino) {
    result.error = "folder changed during removal: " + display_path.string();
    return;
  }
  if (::unlinkat(parent_fd, name.c_str(), AT_REMOVEDIR) != 0) {
    result.error =
        "cannot remove " + display_path.string() + ": " + ErrnoMessage(errno);
    return;
  }
  ++result.entries;
}

void RemoveLeafAt(int parent_fd, const std::string& name,
                  const fs::path& display_path, const struct stat& info,
                  dev_t allowed_dev, RemoveResult& result) {
  if (info.st_dev != allowed_dev) {
    result.error = "different filesystem: " + display_path.string();
    return;
  }
  if (::unlinkat(parent_fd, name.c_str(), 0) != 0) {
    result.error =
        "cannot remove " + display_path.string() + ": " + ErrnoMessage(errno);
    return;
  }
  if (S_ISREG(info.st_mode) && info.st_size > 0) {
    result.bytes += static_cast<std::uint64_t>(info.st_size);
  }
  ++result.entries;
}

void RemoveTreeAt(int parent_fd, const std::string& name,
                  const fs::path& display_path, dev_t allowed_dev,
                  const std::atomic_bool* cancel, int depth,
                  RemoveResult& result, RemoveExpectation expectation) {
  if (!result.error.empty() || result.cancelled) {
    return;
  }
  if (CancelRequested(cancel)) {
    MarkRemovalCancelled(result);
    return;
  }
  if (depth > kMaxDepth) {
    result.error = "folder depth limit reached";
    return;
  }
  struct stat info{};
  if (::fstatat(parent_fd, name.c_str(), &info, AT_SYMLINK_NOFOLLOW) != 0) {
    result.error =
        "cannot inspect " + display_path.string() + ": " + ErrnoMessage(errno);
    return;
  }
  if (depth == 0 && expectation.identity != nullptr) {
    const bool kMatches = expectation.full_identity
                              ? SameIdentity(*expectation.identity, info)
                              : SameInode(*expectation.identity, info);
    if (!kMatches) {
      result.error = "target changed during removal: " + display_path.string();
      return;
    }
  }
  if (S_ISLNK(info.st_mode)) {
    if (depth == 0) {
      result.error = "target is a symlink: " + display_path.string();
      return;
    }
    if (::unlinkat(parent_fd, name.c_str(), 0) != 0) {
      result.error =
          "cannot remove " + display_path.string() + ": " + ErrnoMessage(errno);
      return;
    }
    ++result.entries;
    return;
  }
  if (S_ISDIR(info.st_mode)) {
    RemoveDirectoryAt(parent_fd, name, display_path, info, allowed_dev, cancel,
                      depth, result);
    return;
  }
  RemoveLeafAt(parent_fd, name, display_path, info, allowed_dev, result);
}

bool RemoveSingleFileAt(int parent_fd, const std::string& name,
                        const fs::path& display_path, std::string& error) {
  if (::unlinkat(parent_fd, name.c_str(), 0) != 0) {
    error =
        "cannot remove " + display_path.string() + ": " + ErrnoMessage(errno);
    return false;
  }
  return true;
}

bool RemoveTrashCompanion(const CleanerTarget& target,
                          const TrashLocation& trash, std::string& error) {
  if (target.companion_path.empty()) {
    return true;
  }
  if (!trash.info.has_value() || !trash.info_fd.Valid()) {
    error = "trash info folder is unavailable";
    return false;
  }
  const std::string kInfoName =
      fs::path(target.path).filename().string() + ".trashinfo";
  const fs::path kExpected = *trash.info / kInfoName;
  if (target.companion_path != kExpected.string()) {
    error = "trash info path is invalid";
    return false;
  }
  struct stat info{};
  if (::fstatat(trash.info_fd.fd, kInfoName.c_str(), &info,
                AT_SYMLINK_NOFOLLOW) != 0) {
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
  if (::unlinkat(trash.info_fd.fd, kInfoName.c_str(), 0) != 0) {
    if (errno == ENOENT) {
      return true;
    }
    error = "cannot remove " + kExpected.string() + ": " + ErrnoMessage(errno);
    return false;
  }
  return true;
}

struct ActiveRoot {
  const char* name;
  fs::path path;
};

bool ValidateScanOptions(const CleanerScanOptions& options, ScanContext& scan) {
  if (!options.custom_root.has_value() ||
      (options.custom_mode != CleanerCustomMode::kOldFiles &&
       options.custom_mode != CleanerCustomMode::kOldFolders) ||
      options.old_age_days >= 1) {
    return true;
  }
  scan.AddWarning("older-than age must be at least one day");
  return false;
}

std::optional<fs::path> ResolveCacheScanRoot(const CleanerScanOptions& options,
                                             ScanContext& scan) {
  if (!options.include_app_cache) {
    return std::nullopt;
  }
  std::string base_error;
  const std::optional<fs::path> kCacheBase =
      UserBaseDir("XDG_CACHE_HOME", ".cache", base_error);
  if (!kCacheBase.has_value()) {
    scan.AddWarning(base_error);
    return std::nullopt;
  }
  std::string error;
  std::optional<fs::path> cache_root =
      ResolveDirectory(*kCacheBase, true, error);
  if (!cache_root.has_value() ||
      !ValidateRootPath(*cache_root, true, "application cache location",
                        error)) {
    scan.AddWarning("application cache location unavailable: " + error);
    return std::nullopt;
  }
  return cache_root;
}

bool ResolveCustomScanRoot(const CleanerScanOptions& options, ScanContext& scan,
                           std::optional<fs::path>& custom_root) {
  if (!options.custom_root.has_value()) {
    return true;
  }
  std::string error;
  custom_root = ResolveCustomRoot(*options.custom_root, error);
  if (custom_root.has_value()) {
    return true;
  }
  scan.AddWarning(error);
  return false;
}

bool CheckActiveRootOverlap(const std::optional<fs::path>& cache_root,
                            bool include_trash, const TrashLocation& trash,
                            const std::optional<fs::path>& custom_root,
                            ScanContext& scan) {
  CleanerScanResult& result = scan.result;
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
        scan.AddWarning(std::string("active scan roots overlap: ") +
                        active_roots[i].name + " and " + active_roots[j].name);
        result.items.clear();
        scan.stored_targets = 0;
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
                        ProgressReporter& progress, ScanContext& scan) {
  CleanerScanResult& result = scan.result;
  const std::int64_t kNow = NowSeconds();
  if (cache_root.has_value() &&
      !ScanCache(*cache_root, cancel, progress, scan)) {
    return;
  }
  if (options.include_trash && !ScanTrash(trash, cancel, progress, scan)) {
    return;
  }
  if (!custom_root.has_value()) {
    return;
  }
  result.canonical_custom_root = custom_root->string();
  bool ok = true;
  switch (options.custom_mode) {
    case CleanerCustomMode::kDuplicates:
      ok = ScanDuplicates(*custom_root, cancel, progress, scan);
      break;
    case CleanerCustomMode::kOldFiles:
      ok = ScanOldFiles(*custom_root, options, kNow, cancel, progress, scan);
      break;
    case CleanerCustomMode::kOldFolders:
      ok = ScanOldFolders(*custom_root, options, kNow, cancel, progress, scan);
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
  ScanContext scan{.result = result};
  ProgressReporter reporter;
  reporter.callback = progress;
  reporter.Begin(CleanerPhase::kScanning, 0);
  if (CancelRequested(cancel)) {
    result.cancelled = true;
    scan.FinalizeWarnings();
    reporter.Finish();
    return result;
  }
  if (!ValidateScanOptions(options, scan)) {
    scan.FinalizeWarnings();
    reporter.Finish();
    return result;
  }
  const auto kCacheRoot = ResolveCacheScanRoot(options, scan);

  TrashLocation trash;
  if (options.include_trash) {
    trash = ResolveTrashLocation();
  }

  std::optional<fs::path> custom_root;
  if (!ResolveCustomScanRoot(options, scan, custom_root)) {
    scan.FinalizeWarnings();
    reporter.Finish();
    return result;
  }
  if (!CheckActiveRootOverlap(kCacheRoot, options.include_trash, trash,
                              custom_root, scan)) {
    scan.FinalizeWarnings();
    reporter.Finish();
    return result;
  }
  RunConfiguredScans(options, kCacheRoot, trash, custom_root, cancel, reporter,
                     scan);
  scan.FinalizeWarnings();
  reporter.Finish();
  return result;
}

namespace {

struct CleanupRoot {
  std::optional<fs::path> path;
  dev_t dev = 0;
  OwnedFd fd;
  std::string error;
};

bool OpenVerifiedRoot(const fs::path& path, OwnedFd& fd, dev_t& dev,
                      const std::string& failure, std::string& error) {
  const int kRaw =
      ::open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
  if (kRaw < 0) {
    error = failure + ": " + ErrnoMessage(errno);
    return false;
  }
  OwnedFd opened(kRaw);
  struct stat info{};
  struct stat path_info{};
  if (::fstat(opened.fd, &info) != 0 || !S_ISDIR(info.st_mode) ||
      ::lstat(path.c_str(), &path_info) != 0 || !S_ISDIR(path_info.st_mode) ||
      info.st_dev != path_info.st_dev || info.st_ino != path_info.st_ino) {
    error = failure;
    return false;
  }
  dev = info.st_dev;
  fd = std::move(opened);
  return true;
}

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
  if (!kResolved.has_value() ||
      !ValidateRootPath(*kResolved, true, "application cache location",
                        error)) {
    root.error = error;
    return root;
  }
  if (!OpenVerifiedRoot(*kResolved, root.fd, root.dev,
                        "application cache root is unavailable", root.error)) {
    return root;
  }
  root.path = *kResolved;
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
  if (!OpenVerifiedRoot(*kResolved, root.fd, root.dev,
                        "custom folder is unavailable", root.error)) {
    return root;
  }
  root.path = *kResolved;
  return root;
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

void AddSkippedRemaining(CleanerItemResult& item_result,
                         const CleanerItem& item, std::size_t start,
                         CleanerOutcome outcome, const std::string& reason) {
  for (std::size_t i = start; i < item.targets.size(); ++i) {
    AddTargetOutcome(item_result, item.targets[i].path, outcome, 0, reason);
  }
}

void AddResolvedTargetOutcome(CleanerItemResult& item_result,
                              const CleanerTarget& target,
                              CleanerOutcome outcome, std::uint64_t bytes_freed,
                              std::string reason,
                              const ResolvedTarget& resolved) {
  if (resolved.parent_fd.Valid()) {
    AddTargetOutcomeVerified(
        item_result, target.path, outcome, bytes_freed, std::move(reason),
        VerifyEntryAt(resolved.parent_fd.fd, resolved.name));
    return;
  }
  AddTargetOutcome(item_result, target.path, outcome, bytes_freed,
                   std::move(reason));
}

bool CancellationRequested(const CleanupContext& context,
                           const std::atomic_bool* cancel) {
  return context.result.cancelled || CancelRequested(cancel);
}

void CleanupCacheItem(CleanupContext& context, const CleanerItem& item,
                      int index, const CleanupRoot& cache_root,
                      const std::atomic_bool* cancel) {
  CleanerItemResult item_result;
  item_result.item_index = index;
  if (CancellationRequested(context, cancel)) {
    context.result.cancelled = true;
    AddSkippedOutcomes(item_result, item, std::nullopt,
                       CleanerOutcome::kSkipped, "cancelled");
    FinalizeItem(context, item.category, std::move(item_result));
    return;
  }
  if (!cache_root.path.has_value() || !cache_root.fd.Valid()) {
    AddSkippedOutcomes(item_result, item, std::nullopt, CleanerOutcome::kFailed,
                       cache_root.error);
    FinalizeItem(context, item.category, std::move(item_result));
    return;
  }
  const RootHandle kRoot{
      .path = &*cache_root.path,
      .dev = cache_root.dev,
      .fd = cache_root.fd.fd,
  };
  for (std::size_t i = 0; i < item.targets.size(); ++i) {
    if (CancellationRequested(context, cancel)) {
      context.result.cancelled = true;
      AddSkippedRemaining(item_result, item, i, CleanerOutcome::kSkipped,
                          "cancelled");
      break;
    }
    const CleanerTarget& target = item.targets[i];
    ResolvedTarget resolved;
    struct stat info{};
    bool missing = false;
    std::string error;
    if (!InspectTargetAt(target, kRoot, true, resolved, info, missing, error)) {
      AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kSkipped, 0,
                               error, resolved);
      continue;
    }
    if (target.directory != S_ISDIR(info.st_mode)) {
      AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kSkipped, 0,
                               "target type changed", resolved);
      continue;
    }
    if (info.st_dev != cache_root.dev) {
      AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kSkipped, 0,
                               "target is on a different filesystem", resolved);
      continue;
    }
    if (!SameInode(target.identity, info)) {
      AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kSkipped, 0,
                               "target changed after scan", resolved);
      continue;
    }
    RemoveResult removed;
    RemoveTreeAt(resolved.parent_fd.fd, resolved.name, resolved.path,
                 cache_root.dev, cancel, 0, removed,
                 RemoveExpectation{
                     .identity = &target.identity,
                     .full_identity = false,
                 });
    if (removed.error.empty()) {
      AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kDeleted,
                               removed.bytes, {}, resolved);
    } else if (removed.cancelled) {
      context.result.cancelled = true;
      AddResolvedTargetOutcome(item_result, target,
                               removed.entries > 0 ? CleanerOutcome::kPartial
                                                   : CleanerOutcome::kSkipped,
                               removed.bytes, removed.error, resolved);
      AddSkippedRemaining(item_result, item, i + 1, CleanerOutcome::kSkipped,
                          "cancelled");
      break;
    } else {
      AddResolvedTargetOutcome(item_result, target,
                               removed.entries > 0 ? CleanerOutcome::kPartial
                                                   : CleanerOutcome::kFailed,
                               removed.bytes, removed.error, resolved);
    }
  }
  FinalizeItem(context, item.category, std::move(item_result));
}

void CleanupTrashTarget(CleanupContext& context, CleanerItemResult& item_result,
                        const CleanerTarget& target, const TrashLocation& trash,
                        const RootHandle& files_root,
                        const std::atomic_bool* cancel) {
  if (!target.companion_path.empty()) {
    if (!trash.info.has_value() || !trash.info_fd.Valid()) {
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
  ResolvedTarget resolved;
  struct stat info{};
  bool missing = false;
  std::string error;
  if (!InspectTargetAt(target, files_root, true, resolved, info, missing,
                       error)) {
    if (!missing) {
      AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kSkipped, 0,
                               error, resolved);
      return;
    }
    std::string info_error;
    if (!RemoveTrashCompanion(target, trash, info_error)) {
      AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kPartial, 0,
                               "data already gone; " + info_error, resolved);
    } else {
      AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kDeleted, 0,
                               "data already gone", resolved);
    }
    return;
  }
  if (target.directory != S_ISDIR(info.st_mode)) {
    AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kSkipped, 0,
                             "target type changed", resolved);
    return;
  }
  if (info.st_dev != files_root.dev || !SameIdentity(target.identity, info)) {
    AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kSkipped, 0,
                             "target changed or is on a different filesystem",
                             resolved);
    return;
  }
  RemoveResult removed;
  RemoveTreeAt(resolved.parent_fd.fd, resolved.name, resolved.path,
               files_root.dev, cancel, 0, removed,
               RemoveExpectation{
                   .identity = &target.identity,
                   .full_identity = true,
               });
  if (removed.error.empty()) {
    std::string info_error;
    if (!RemoveTrashCompanion(target, trash, info_error)) {
      AddResolvedTargetOutcome(
          item_result, target, CleanerOutcome::kPartial, removed.bytes,
          "data removed but info removal failed: " + info_error, resolved);
    } else {
      AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kDeleted,
                               removed.bytes, {}, resolved);
    }
    return;
  }
  if (removed.cancelled) {
    context.result.cancelled = true;
    AddResolvedTargetOutcome(item_result, target,
                             removed.entries > 0 ? CleanerOutcome::kPartial
                                                 : CleanerOutcome::kSkipped,
                             removed.bytes, removed.error, resolved);
    return;
  }
  AddResolvedTargetOutcome(
      item_result, target,
      removed.entries > 0 ? CleanerOutcome::kPartial : CleanerOutcome::kFailed,
      removed.bytes, removed.error, resolved);
}

void CleanupTrashItem(CleanupContext& context, const CleanerItem& item,
                      int index, const TrashLocation& trash,
                      const std::atomic_bool* cancel) {
  CleanerItemResult item_result;
  item_result.item_index = index;
  if (CancellationRequested(context, cancel)) {
    context.result.cancelled = true;
    AddSkippedOutcomes(item_result, item, std::nullopt,
                       CleanerOutcome::kSkipped, "cancelled");
    FinalizeItem(context, item.category, std::move(item_result));
    return;
  }
  if (!trash.error.empty() || !trash.files.has_value() ||
      !trash.files_fd.Valid()) {
    const std::string kError =
        trash.error.empty() ? "trash files folder is unavailable" : trash.error;
    AddSkippedOutcomes(item_result, item, std::nullopt, CleanerOutcome::kFailed,
                       kError);
    FinalizeItem(context, item.category, std::move(item_result));
    return;
  }
  const RootHandle kFilesRoot{
      .path = &*trash.files,
      .dev = trash.files_dev,
      .fd = trash.files_fd.fd,
  };
  for (std::size_t i = 0; i < item.targets.size(); ++i) {
    if (CancellationRequested(context, cancel)) {
      context.result.cancelled = true;
      AddSkippedRemaining(item_result, item, i, CleanerOutcome::kSkipped,
                          "cancelled");
      break;
    }
    CleanupTrashTarget(context, item_result, item.targets[i], trash, kFilesRoot,
                       cancel);
    if (context.result.cancelled) {
      AddSkippedRemaining(item_result, item, i + 1, CleanerOutcome::kSkipped,
                          "cancelled");
      break;
    }
  }
  FinalizeItem(context, item.category, std::move(item_result));
}

void CleanupOldFileItem(CleanupContext& context, const CleanerItem& item,
                        int index, const CleanupRoot& custom_root,
                        const std::atomic_bool* cancel) {
  CleanerItemResult item_result;
  item_result.item_index = index;
  if (CancellationRequested(context, cancel)) {
    context.result.cancelled = true;
    AddSkippedOutcomes(item_result, item, std::nullopt,
                       CleanerOutcome::kSkipped, "cancelled");
    FinalizeItem(context, item.category, std::move(item_result));
    return;
  }
  if (!custom_root.path.has_value() || !custom_root.fd.Valid()) {
    AddSkippedOutcomes(item_result, item, std::nullopt, CleanerOutcome::kFailed,
                       custom_root.error);
    FinalizeItem(context, item.category, std::move(item_result));
    return;
  }
  const RootHandle kRoot{
      .path = &*custom_root.path,
      .dev = custom_root.dev,
      .fd = custom_root.fd.fd,
  };
  for (std::size_t i = 0; i < item.targets.size(); ++i) {
    if (CancellationRequested(context, cancel)) {
      context.result.cancelled = true;
      AddSkippedRemaining(item_result, item, i, CleanerOutcome::kSkipped,
                          "cancelled");
      break;
    }
    const CleanerTarget& target = item.targets[i];
    ResolvedTarget resolved;
    struct stat info{};
    bool missing = false;
    std::string error;
    if (!InspectTargetAt(target, kRoot, false, resolved, info, missing,
                         error)) {
      AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kSkipped, 0,
                               error, resolved);
      continue;
    }
    if (!S_ISREG(info.st_mode)) {
      AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kSkipped, 0,
                               "target is no longer a regular file", resolved);
      continue;
    }
    if (info.st_dev != custom_root.dev ||
        !SameIdentity(target.identity, info)) {
      AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kSkipped, 0,
                               "file changed after scan", resolved);
      continue;
    }
    if (CancellationRequested(context, cancel)) {
      context.result.cancelled = true;
      AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kSkipped, 0,
                               "cancelled", resolved);
      AddSkippedRemaining(item_result, item, i + 1, CleanerOutcome::kSkipped,
                          "cancelled");
      break;
    }
    const std::uint64_t kBytes =
        info.st_size > 0 ? static_cast<std::uint64_t>(info.st_size) : 0;
    if (!RemoveSingleFileAt(resolved.parent_fd.fd, resolved.name, resolved.path,
                            error)) {
      AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kFailed, 0,
                               error, resolved);
      continue;
    }
    AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kDeleted,
                             kBytes, {}, resolved);
  }
  FinalizeItem(context, item.category, std::move(item_result));
}

enum class FolderTargetCheck : std::uint8_t { kReady, kSkip, kCancelled };

bool CheckOldFolderTreeFd(int dir_fd, const struct stat& info,
                          const std::string& relative, dev_t root_dev,
                          std::int64_t cutoff_sec,
                          const std::atomic_bool* cancel, FolderCheck& out,
                          int depth);

std::string JoinRelative(const std::string& relative,
                         const std::string& child_name) {
  if (relative == ".") {
    return child_name;
  }
  std::string joined;
  joined.reserve(relative.size() + 1 + child_name.size());
  joined.append(relative);
  joined.push_back('/');
  joined.append(child_name);
  return joined;
}

bool CheckOldFolderEntryFd(int parent_fd, const std::string& name,
                           const std::string& relative, dev_t root_dev,
                           std::int64_t cutoff_sec,
                           const std::atomic_bool* cancel, FolderCheck& out,
                           int depth) {
  struct stat child{};
  if (::fstatat(parent_fd, name.c_str(), &child, AT_SYMLINK_NOFOLLOW) != 0) {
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
    const int kRaw = ::openat(parent_fd, name.c_str(),
                              O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (kRaw < 0) {
      out.eligible = false;
      out.hard_fail = true;
      return true;
    }
    OwnedFd child_fd(kRaw);
    struct stat opened{};
    if (::fstat(child_fd.fd, &opened) != 0 || !S_ISDIR(opened.st_mode) ||
        !SameIdentity(IdentityFromStat(child), opened)) {
      out.eligible = false;
      out.hard_fail = true;
      return true;
    }
    return CheckOldFolderTreeFd(child_fd.fd, opened, relative, root_dev,
                                cutoff_sec, cancel, out, depth + 1);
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

bool CheckOldFolderTreeFd(int dir_fd, const struct stat& info,
                          const std::string& relative, dev_t root_dev,
                          std::int64_t cutoff_sec,
                          const std::atomic_bool* cancel, FolderCheck& out,
                          int depth) {
  if (CancelRequested(cancel)) {
    return false;
  }
  if (depth > kMaxDepth) {
    out.eligible = false;
    out.hard_fail = true;
    return true;
  }
  if (!S_ISDIR(info.st_mode) || info.st_dev != root_dev) {
    out.eligible = false;
    out.hard_fail = true;
    return true;
  }
  if (static_cast<std::int64_t>(info.st_mtim.tv_sec) > cutoff_sec) {
    out.dir_newer = true;
  }
  DigestStat(out.digest, 'D', relative, info);
  std::vector<std::string> names;
  bool cancelled = false;
  std::string error;
  if (!ListNamesAt(dir_fd, cancel, names, cancelled, error)) {
    if (cancelled) {
      return false;
    }
    out.eligible = false;
    out.hard_fail = true;
    return true;
  }
  for (const std::string& child_name : names) {
    if (CancelRequested(cancel)) {
      return false;
    }
    const std::string kRelative = JoinRelative(relative, child_name);
    if (!CheckOldFolderEntryFd(dir_fd, child_name, kRelative, root_dev,
                               cutoff_sec, cancel, out, depth)) {
      return false;
    }
    if (!out.eligible) {
      return true;
    }
  }
  return true;
}

FolderTargetCheck PrepareOldFolderTarget(const CleanerTarget& target,
                                         const RootHandle& root, dev_t root_dev,
                                         std::int64_t cutoff,
                                         const std::atomic_bool* cancel,
                                         ResolvedTarget& resolved,
                                         std::string& reason) {
  struct stat info{};
  bool missing = false;
  if (!InspectTargetAt(target, root, false, resolved, info, missing, reason)) {
    return FolderTargetCheck::kSkip;
  }
  if (!S_ISDIR(info.st_mode) || info.st_dev != root_dev ||
      !SameInode(target.identity, info)) {
    reason = "folder changed after scan";
    return FolderTargetCheck::kSkip;
  }
  const int kRaw = ::openat(resolved.parent_fd.fd, resolved.name.c_str(),
                            O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
  if (kRaw < 0) {
    reason = "folder contents changed after scan";
    return FolderTargetCheck::kSkip;
  }
  OwnedFd dir_fd(kRaw);
  struct stat opened{};
  if (::fstat(dir_fd.fd, &opened) != 0 || !S_ISDIR(opened.st_mode) ||
      !SameIdentity(IdentityFromStat(info), opened)) {
    reason = "folder contents changed after scan";
    return FolderTargetCheck::kSkip;
  }
  FolderCheck check;
  if (!CheckOldFolderTreeFd(dir_fd.fd, opened, ".", root_dev, cutoff, cancel,
                            check, 0)) {
    if (CancelRequested(cancel)) {
      reason = "cancelled";
      return FolderTargetCheck::kCancelled;
    }
    reason = "folder contents changed after scan";
    return FolderTargetCheck::kSkip;
  }
  if (!check.eligible || check.hard_fail ||
      (check.files == 0 && check.dir_newer) ||
      check.digest != target.snapshot_digest || check.bytes != target.bytes ||
      check.files != target.files) {
    reason = "folder contents changed after scan";
    return FolderTargetCheck::kSkip;
  }
  return FolderTargetCheck::kReady;
}

bool CleanupOldFolderTarget(CleanupContext& context,
                            CleanerItemResult& item_result,
                            const CleanerItem& item, std::size_t index,
                            const CleanerTarget& target,
                            const CleanupRoot& custom_root,
                            const RootHandle& root,
                            const std::atomic_bool* cancel) {
  ResolvedTarget resolved;
  std::string reason;
  const FolderTargetCheck kCheck = PrepareOldFolderTarget(
      target, root, custom_root.dev, item.cutoff_sec, cancel, resolved, reason);
  if (kCheck == FolderTargetCheck::kCancelled) {
    context.result.cancelled = true;
    AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kSkipped, 0,
                             reason, resolved);
    AddSkippedRemaining(item_result, item, index + 1, CleanerOutcome::kSkipped,
                        "cancelled");
    return true;
  }
  if (kCheck == FolderTargetCheck::kSkip) {
    AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kSkipped, 0,
                             reason, resolved);
    return false;
  }
  if (CancellationRequested(context, cancel)) {
    context.result.cancelled = true;
    AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kSkipped, 0,
                             "cancelled", resolved);
    AddSkippedRemaining(item_result, item, index + 1, CleanerOutcome::kSkipped,
                        "cancelled");
    return true;
  }
  RemoveResult removed;
  RemoveTreeAt(resolved.parent_fd.fd, resolved.name, resolved.path,
               custom_root.dev, cancel, 0, removed,
               RemoveExpectation{
                   .identity = &target.identity,
                   .full_identity = true,
               });
  if (removed.error.empty()) {
    AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kDeleted,
                             removed.bytes, {}, resolved);
    return false;
  }
  if (removed.cancelled) {
    context.result.cancelled = true;
    AddResolvedTargetOutcome(item_result, target,
                             removed.entries > 0 ? CleanerOutcome::kPartial
                                                 : CleanerOutcome::kSkipped,
                             removed.bytes, removed.error, resolved);
    AddSkippedRemaining(item_result, item, index + 1, CleanerOutcome::kSkipped,
                        "cancelled");
    return true;
  }
  AddResolvedTargetOutcome(
      item_result, target,
      removed.entries > 0 ? CleanerOutcome::kPartial : CleanerOutcome::kFailed,
      removed.bytes, removed.error, resolved);
  return false;
}

void CleanupOldFolderItem(CleanupContext& context, const CleanerItem& item,
                          int index, const CleanupRoot& custom_root,
                          const std::atomic_bool* cancel) {
  CleanerItemResult item_result;
  item_result.item_index = index;
  if (CancellationRequested(context, cancel)) {
    context.result.cancelled = true;
    AddSkippedOutcomes(item_result, item, std::nullopt,
                       CleanerOutcome::kSkipped, "cancelled");
    FinalizeItem(context, item.category, std::move(item_result));
    return;
  }
  if (!custom_root.path.has_value() || !custom_root.fd.Valid()) {
    AddSkippedOutcomes(item_result, item, std::nullopt, CleanerOutcome::kFailed,
                       custom_root.error);
    FinalizeItem(context, item.category, std::move(item_result));
    return;
  }
  const RootHandle kRoot{
      .path = &*custom_root.path,
      .dev = custom_root.dev,
      .fd = custom_root.fd.fd,
  };
  for (std::size_t i = 0; i < item.targets.size(); ++i) {
    if (CancellationRequested(context, cancel)) {
      context.result.cancelled = true;
      AddSkippedRemaining(item_result, item, i, CleanerOutcome::kSkipped,
                          "cancelled");
      break;
    }
    if (CleanupOldFolderTarget(context, item_result, item, i, item.targets[i],
                               custom_root, kRoot, cancel)) {
      break;
    }
  }
  FinalizeItem(context, item.category, std::move(item_result));
}

enum class DuplicateVerifyResult : std::uint8_t {
  kOk,
  kCancelled,
  kError,
};

DuplicateVerifyResult VerifyDuplicateFile(const CleanerTarget& target,
                                          const RootHandle& root,
                                          const std::atomic_bool* cancel,
                                          ResolvedTarget& resolved,
                                          struct stat& info,
                                          std::string& error) {
  if (CancelRequested(cancel)) {
    error = "cancelled";
    return DuplicateVerifyResult::kCancelled;
  }
  bool missing = false;
  if (!InspectTargetAt(target, root, false, resolved, info, missing, error)) {
    return DuplicateVerifyResult::kError;
  }
  if (!S_ISREG(info.st_mode)) {
    error = "copy is no longer a regular file";
    return DuplicateVerifyResult::kError;
  }
  if (info.st_dev != root.dev || !SameIdentity(target.identity, info)) {
    error = "copy identity changed after scan";
    return DuplicateVerifyResult::kError;
  }
  const int kFd = ::openat(resolved.parent_fd.fd, resolved.name.c_str(),
                           O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
  if (kFd < 0) {
    error =
        "cannot open " + resolved.path.string() + ": " + ErrnoMessage(errno);
    return DuplicateVerifyResult::kError;
  }
  OwnedFd owned(kFd);
  std::uint64_t digest = 0;
  const IoResult kDigest = DigestOpenedFile(
      owned.fd, resolved.path, &target.identity, cancel, digest, error);
  if (kDigest == IoResult::kCancelled) {
    error = "cancelled";
    return DuplicateVerifyResult::kCancelled;
  }
  if (kDigest == IoResult::kError) {
    return DuplicateVerifyResult::kError;
  }
  if (digest != target.content_digest) {
    error = "copy content changed after scan";
    return DuplicateVerifyResult::kError;
  }
  return DuplicateVerifyResult::kOk;
}

DuplicateVerifyResult VerifyKeepCopyPresent(const CleanerTarget& keep_target,
                                            const RootHandle& root,
                                            const std::atomic_bool* cancel,
                                            std::string& error) {
  ResolvedTarget resolved;
  struct stat info{};
  const DuplicateVerifyResult kVerify =
      VerifyDuplicateFile(keep_target, root, cancel, resolved, info, error);
  if (kVerify == DuplicateVerifyResult::kCancelled) {
    error = "cancelled";
    return kVerify;
  }
  if (kVerify != DuplicateVerifyResult::kOk) {
    error = "keep copy changed or unavailable: " + error;
    return kVerify;
  }
  return DuplicateVerifyResult::kOk;
}

void CleanupDuplicateCopy(CleanupContext& context,
                          CleanerItemResult& item_result,
                          const CleanerTarget& target,
                          const CleanerTarget& keep_target,
                          const RootHandle& root,
                          const std::atomic_bool* cancel) {
  ResolvedTarget resolved;
  struct stat info{};
  std::string error;
  const DuplicateVerifyResult kVerify =
      VerifyDuplicateFile(target, root, cancel, resolved, info, error);
  if (kVerify == DuplicateVerifyResult::kCancelled) {
    context.result.cancelled = true;
    AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kSkipped, 0,
                             "cancelled", resolved);
    return;
  }
  if (kVerify == DuplicateVerifyResult::kError) {
    AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kSkipped, 0,
                             error, resolved);
    return;
  }
  if (CancelRequested(cancel)) {
    context.result.cancelled = true;
    AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kSkipped, 0,
                             "cancelled", resolved);
    return;
  }
  std::string keep_error;
  const DuplicateVerifyResult kKeepVerify =
      VerifyKeepCopyPresent(keep_target, root, cancel, keep_error);
  if (kKeepVerify == DuplicateVerifyResult::kCancelled) {
    context.result.cancelled = true;
    AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kSkipped, 0,
                             "cancelled", resolved);
    return;
  }
  if (kKeepVerify != DuplicateVerifyResult::kOk) {
    AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kSkipped, 0,
                             keep_error, resolved);
    return;
  }
  if (CancelRequested(cancel)) {
    context.result.cancelled = true;
    AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kSkipped, 0,
                             "cancelled", resolved);
    return;
  }
  struct stat current{};
  if (::fstatat(resolved.parent_fd.fd, resolved.name.c_str(), &current,
                AT_SYMLINK_NOFOLLOW) != 0 ||
      !S_ISREG(current.st_mode) || current.st_dev != root.dev ||
      !SameIdentity(target.identity, current)) {
    AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kSkipped, 0,
                             "copy identity changed after scan", resolved);
    return;
  }
  const std::uint64_t kBytes =
      info.st_size > 0 ? static_cast<std::uint64_t>(info.st_size) : 0;
  if (!RemoveSingleFileAt(resolved.parent_fd.fd, resolved.name, resolved.path,
                          error)) {
    AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kFailed, 0,
                             error, resolved);
    return;
  }
  AddResolvedTargetOutcome(item_result, target, CleanerOutcome::kDeleted,
                           kBytes, {}, resolved);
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
  if (CancellationRequested(context, cancel)) {
    context.result.cancelled = true;
    AddSkippedOutcomes(item_result, item, selection.keep_path,
                       CleanerOutcome::kSkipped, "cancelled");
    FinalizeItem(context, item.category, std::move(item_result));
    return;
  }
  if (!custom_root.path.has_value() || !custom_root.fd.Valid()) {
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
  const RootHandle kRoot{
      .path = &*custom_root.path,
      .dev = custom_root.dev,
      .fd = custom_root.fd.fd,
  };
  const CleanerTarget& keep_target = item.targets[keep_index];
  ResolvedTarget keep_resolved;
  struct stat keep_info{};
  std::string keep_error;
  const DuplicateVerifyResult kKeepVerify = VerifyDuplicateFile(
      keep_target, kRoot, cancel, keep_resolved, keep_info, keep_error);
  if (kKeepVerify == DuplicateVerifyResult::kCancelled) {
    context.result.cancelled = true;
    AddSkippedOutcomes(item_result, item,
                       std::optional<std::string>(keep_target.path),
                       CleanerOutcome::kSkipped, "cancelled");
    FinalizeItem(context, item.category, std::move(item_result));
    return;
  }
  if (kKeepVerify != DuplicateVerifyResult::kOk) {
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
    if (CancellationRequested(context, cancel)) {
      context.result.cancelled = true;
      AddCancelledDuplicateOutcomes(item_result, item, keep_index, i);
      break;
    }
    CleanupDuplicateCopy(context, item_result, item.targets[i], keep_target,
                         kRoot, cancel);
    if (context.result.cancelled) {
      AddCancelledDuplicateOutcomes(item_result, item, keep_index, i + 1);
      break;
    }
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