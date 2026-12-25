#include "tauriel/applications/startup_manager.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "tauriel/core/text_utils.hpp"

namespace tauriel {

namespace {

// getenv that treats "set but empty" as unset: XDG counts both as unset.
std::string EnvOr(const char* name) {
  const char* value = std::getenv(name);
  return value == nullptr ? std::string{} : std::string{value};
}

// User autostart dir per the XDG spec. "" only when neither
// XDG_CONFIG_HOME nor HOME exists, so nothing ever falls back to a
// root-level "/autostart".
std::string AutostartUserDir() {
  std::string base = EnvOr("XDG_CONFIG_HOME");
  if (base.empty()) {
    base = EnvOr("HOME");
  }
  if (base.empty()) {
    return {};
  }
  return base + "/autostart";
}

// System autostart dirs in XDG_CONFIG_DIRS order; the first entry that
// holds a filename wins when two of them share it.
std::vector<std::string> AutostartSystemDirs() {
  std::string dirs = EnvOr("XDG_CONFIG_DIRS");
  if (dirs.empty()) {
    dirs = "/etc/xdg";
  }
  std::vector<std::string> out;
  std::istringstream stream(dirs);
  std::string entry;
  while (std::getline(stream, entry, ':')) {
    if (!entry.empty()) {
      out.push_back(entry + "/autostart");
    }
  }
  return out;
}

std::string UserAutostartPath(const std::string& filename) {
  const std::string kDir = AutostartUserDir();
  if (kDir.empty()) {
    return {};
  }
  return kDir + "/" + filename;
}

// Where the system keeps this file, "" when it has none.
std::string FindSystemAutostartFile(const std::string& filename) {
  for (const std::string& dir : AutostartSystemDirs()) {
    std::string path = dir;
    path.append("/").append(filename);
    std::error_code ec;
    if (std::filesystem::is_regular_file(path, ec)) {
      return path;
    }
  }
  return {};
}

// "*.desktop" files in one dir; a missing or unreadable dir just
// contributes nothing, there is nothing for the caller to act on.
std::vector<std::string> ListDesktopFiles(const std::string& dir) {
  std::vector<std::string> names;
  std::error_code ec;
  std::filesystem::directory_iterator it(dir, ec);
  const std::filesystem::directory_iterator kEnd;
  while (!ec && it != kEnd) {
    const std::filesystem::directory_entry& entry = *it;
    std::error_code entry_ec;
    if (entry.is_regular_file(entry_ec)) {
      const std::string kName = entry.path().filename().string();
      if (kName.ends_with(".desktop")) {
        names.push_back(kName);
      }
    }
    it.increment(ec);
  }
  return names;
}

bool ReadWholeFile(const std::string& path, std::string* out) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return false;
  }
  std::ostringstream buf;
  buf << in.rdbuf();
  *out = buf.str();
  return true;
}

// Every failure names the path, the UI shows these strings verbatim.
std::string WriteWholeFile(const std::string& path,
                           const std::string& content) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) {
    return "cannot write " + path;
  }
  out.write(content.data(), static_cast<std::streamsize>(content.size()));
  out.close();
  return out ? "" : "cannot write " + path;
}

std::string EnsureDir(const std::string& path) {
  std::error_code ec;
  std::filesystem::create_directories(path, ec);
  if (ec) {
    return "cannot create directory " + path + ": " + ec.message();
  }
  return "";
}

// Makes target a user-owned copy of sys_path when it is not there yet,
// so the row keeps its Name/Exec the moment the user file governs.
std::string CopySystemFileToUser(const std::string& sys_path,
                                 const std::string& target) {
  std::string err = EnsureDir(AutostartUserDir());
  if (!err.empty()) {
    return err;
  }
  std::error_code ec;
  if (std::filesystem::is_regular_file(target, ec)) {
    return "";  // an override already exists, never clobber it
  }
  std::string content;
  if (!ReadWholeFile(sys_path, &content)) {
    return "cannot read " + sys_path;
  }
  return WriteWholeFile(target, content);
}

// One .desktop file's [Desktop Entry] values. An unreadable file or an
// absent key yields the empty/false value, never a guess.
struct ParsedDesktop {
  std::string name;
  std::string generic_name;
  std::string comment;
  std::string icon;
  std::string exec;
  bool hidden = false;
};

ParsedDesktop ParseDesktopContent(const std::string& path) {
  ParsedDesktop entry;
  std::string content;
  if (!ReadWholeFile(path, &content)) {
    return entry;
  }
  bool in_desktop = false;
  std::istringstream stream(content);
  std::string line;
  while (std::getline(stream, line)) {
    const std::string kTrimmed = TrimStr(line);
    if (kTrimmed.empty() || kTrimmed.front() == '#' ||
        kTrimmed.front() == ';') {
      continue;  // blank or comment line
    }
    if (kTrimmed.front() == '[') {
      in_desktop = kTrimmed == "[Desktop Entry]";
      continue;  // other groups (Desktop Action and friends) never count
    }
    if (!in_desktop) {
      continue;
    }
    const std::size_t kEq = line.find('=');
    if (kEq == std::string::npos) {
      continue;
    }
    const std::string kKey = line.substr(0, kEq);
    const std::string kValue = TrimStr(line.substr(kEq + 1));
    if (kKey == "Name") {
      entry.name = kValue;
    } else if (kKey == "GenericName") {
      entry.generic_name = kValue;
    } else if (kKey == "Comment") {
      entry.comment = kValue;
    } else if (kKey == "Icon") {
      entry.icon = kValue;
    } else if (kKey == "Exec") {
      entry.exec = kValue;
    } else if (kKey == "Hidden") {
      entry.hidden = LowerStr(kValue) == "true";
    }
  }
  return entry;
}

// Splits keeping the trailing newline visible: rejoining always
// reproduces the input byte for byte.
std::vector<std::string> SplitLines(const std::string& content) {
  std::vector<std::string> lines;
  std::string current;
  for (char c : content) {
    if (c == '\n') {
      lines.push_back(current);
      current.clear();
    } else {
      current.push_back(c);
    }
  }
  lines.push_back(current);
  return lines;
}

std::string JoinLines(const std::vector<std::string>& lines) {
  std::string out;
  for (std::size_t i = 0; i < lines.size(); ++i) {
    if (i != 0) {
      out.push_back('\n');
    }
    out += lines[i];
  }
  return out;
}

// Where the [Desktop Entry] body sits inside a split desktop file.
struct DesktopGroup {
  std::size_t start = 0;  // first body line, right after the header
  std::size_t end = 0;    // one past the last body line
  bool found = false;
};

// Finds [Desktop Entry] and ignores every other group. The trailing
// empty split line stands for the file's last newline, so insertions
// belong before it.
DesktopGroup FindDesktopGroup(const std::vector<std::string>& lines) {
  DesktopGroup group;
  for (std::size_t i = 0; i < lines.size(); ++i) {
    if (TrimStr(lines[i]) != "[Desktop Entry]") {
      continue;
    }
    group.found = true;
    group.start = i + 1;
    group.end = lines.size();
    for (std::size_t j = i + 1; j < lines.size(); ++j) {
      const std::string kTrimmed = TrimStr(lines[j]);
      if (!kTrimmed.empty() && kTrimmed.front() == '[') {
        group.end = j;
        break;
      }
    }
    if (group.end == lines.size() && lines.back().empty()) {
      --group.end;
    }
    break;
  }
  return group;
}

// Rewrites the given keys inside [Desktop Entry] and leaves every other
// line byte-identical. A key the group does not have yet is appended at
// its end, unless its value is empty (no point inventing blank keys).
std::string WriteDesktopKeys(
    const std::string& path,
    const std::vector<std::pair<std::string, std::string>>& keys) {
  std::string content;
  if (!ReadWholeFile(path, &content)) {
    return "cannot read " + path;
  }
  std::vector<std::string> lines = SplitLines(content);

  DesktopGroup group = FindDesktopGroup(lines);
  if (!group.found) {
    // No [Desktop Entry] anywhere: give the keys a home of their own.
    if (lines.size() == 1 && lines[0].empty()) {
      lines.clear();
    }
    lines.emplace_back("[Desktop Entry]");
    group.start = lines.size();
    group.end = lines.size();
  }

  std::vector<bool> seen(keys.size(), false);
  for (std::size_t i = group.start; i < group.end; ++i) {
    const std::size_t kEq = lines[i].find('=');
    if (kEq == std::string::npos) {
      continue;
    }
    const std::string kKey = lines[i].substr(0, kEq);
    for (std::size_t k = 0; k < keys.size(); ++k) {
      if (kKey == keys[k].first) {
        lines[i] = keys[k].first + "=" + keys[k].second;
        seen[k] = true;
      }
    }
  }

  std::size_t inserted = 0;
  for (std::size_t k = 0; k < keys.size(); ++k) {
    if (seen[k] || keys[k].second.empty()) {
      continue;
    }
    lines.insert(
        lines.begin() + static_cast<std::ptrdiff_t>(group.end + inserted),
        keys[k].first + "=" + keys[k].second);
    ++inserted;
  }

  return WriteWholeFile(path, JoinLines(lines));
}

void ApplyDesktopFields(StartupApp* app, const ParsedDesktop& entry) {
  app->name = entry.name;
  app->generic_name = entry.generic_name;
  app->comment = entry.comment;
  app->icon = entry.icon;
  app->exec = entry.exec;
  app->hidden = entry.hidden;
}

}  // namespace

std::vector<StartupApp> StartupManager::GetStartupApps() {
  // System copies first, in XDG_CONFIG_DIRS order: the first dir that
  // holds a filename wins.
  std::map<std::string, std::string> system_files;
  for (const std::string& dir : AutostartSystemDirs()) {
    for (const std::string& name : ListDesktopFiles(dir)) {
      std::string path = dir;
      path.append("/").append(name);
      system_files.emplace(name, std::move(path));
    }
  }
  std::map<std::string, std::string> user_files;
  const std::string kUserDir = AutostartUserDir();
  if (!kUserDir.empty()) {
    for (const std::string& name : ListDesktopFiles(kUserDir)) {
      std::string path = kUserDir;
      path.append("/").append(name);
      user_files.emplace(name, std::move(path));
    }
  }

  std::vector<StartupApp> apps;
  for (const auto& [kName, kSysPath] : system_files) {
    StartupApp app;
    app.filename = kName;
    const ParsedDesktop kSysEntry = ParseDesktopContent(kSysPath);
    app.system_default_hidden = kSysEntry.hidden;
    const auto kUser = user_files.find(kName);
    if (kUser != user_files.end()) {
      // The user copy governs every field the moment it exists.
      ApplyDesktopFields(&app, ParseDesktopContent(kUser->second));
      app.path = kUser->second;
    } else {
      ApplyDesktopFields(&app, kSysEntry);
      app.path = kSysPath;
      app.from_system = true;
    }
    apps.push_back(app);
  }
  for (const auto& [kName, kUserPath] : user_files) {
    if (system_files.contains(kName)) {
      continue;  // already merged into the row above
    }
    StartupApp app;
    app.filename = kName;
    ApplyDesktopFields(&app, ParseDesktopContent(kUserPath));
    app.path = kUserPath;
    apps.push_back(app);
  }
  // The UI and the probe lean on a stable order: filename ascending.
  std::ranges::sort(apps, {}, &StartupApp::filename);
  return apps;
}

std::string StartupManager::SetStartupEnabled(const StartupApp& app,
                                              bool enabled) {
  const bool kNewHidden = !enabled;
  const std::string kTarget = UserAutostartPath(app.filename);
  if (kTarget.empty()) {
    return "cannot resolve user autostart directory";
  }
  const std::string kSysPath = FindSystemAutostartFile(app.filename);

  if (kSysPath.empty()) {
    // The user's own entry: no system default to compare against, so
    // just flip Hidden in place.
    return WriteDesktopKeys(kTarget,
                            {{"Hidden", kNewHidden ? "true" : "false"}});
  }

  if (kNewHidden == app.system_default_hidden) {
    // Same state as the system file, an override would say nothing new:
    // drop it.
    std::error_code ec;
    if (std::filesystem::exists(kTarget, ec)) {
      std::filesystem::remove(kTarget, ec);
      if (ec) {
        return "cannot remove " + kTarget + ": " + ec.message();
      }
    }
    return "";
  }

  std::string err = CopySystemFileToUser(kSysPath, kTarget);
  if (!err.empty()) {
    return err;
  }
  return WriteDesktopKeys(kTarget, {{"Hidden", kNewHidden ? "true" : "false"}});
}

std::string StartupManager::SaveStartupApp(const StartupApp& app,
                                           const std::string& name,
                                           const std::string& generic_name,
                                           const std::string& comment,
                                           const std::string& icon,
                                           const std::string& exec) {
  const std::string kTarget = UserAutostartPath(app.filename);
  if (kTarget.empty()) {
    return "cannot resolve user autostart directory";
  }
  if (app.from_system) {
    // System files are read-only for us, so the user gets a full copy
    // first and edits that from now on.
    std::string err = CopySystemFileToUser(app.path, kTarget);
    if (!err.empty()) {
      return err;
    }
  }
  const std::vector<std::pair<std::string, std::string>> kKeys = {
      {"Name", name},       {"GenericName", generic_name},
      {"Comment", comment}, {"Icon", icon},
      {"Exec", exec},
  };
  return WriteDesktopKeys(kTarget, kKeys);
}

std::string StartupManager::DeleteStartupApp(const StartupApp& app) {
  if (app.from_system) {
    // The system file belongs to the distro, deleting it is not ours
    // to do.
    return "cannot delete system entry " + app.path;
  }
  const std::string kTarget = UserAutostartPath(app.filename);
  if (kTarget.empty()) {
    return "cannot resolve user autostart directory";
  }
  std::error_code ec;
  const bool kRemoved = std::filesystem::remove(kTarget, ec);
  if (ec) {
    return "cannot remove " + kTarget + ": " + ec.message();
  }
  if (!kRemoved) {
    return "cannot remove " + kTarget + ": file not found";
  }
  return "";
}

}  // namespace tauriel
