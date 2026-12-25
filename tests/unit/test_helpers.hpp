#ifndef TAURIEL_TESTS_UNIT_TEST_HELPERS_HPP
#define TAURIEL_TESTS_UNIT_TEST_HELPERS_HPP

#include <gtest/gtest.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace tauriel_test {

inline std::string MakeTempRoot() {
  // mkdtemp rewrites the six X's in place; a string buffer is writable
  // since C++17, so no C array is needed.
  std::string tmpl = "/tmp/tauriel-startup-XXXXXX";
  const char* made = mkdtemp(tmpl.data());
  return made == nullptr ? std::string{} : std::string{made};
}

inline void WriteTextFile(const std::string& path, const std::string& content) {
  std::ofstream out(path, std::ios::binary);
  ASSERT_TRUE(out) << "cannot write " << path;
  out << content;
}

inline std::string ReadTextFile(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream buf;
  buf << in.rdbuf();
  return buf.str();
}

// Minimal /proc/<pid>/stat line with every field the reader parses filled.
inline std::string ProcStatLine(int pid, const std::string& comm, int ppid,
                                std::uint64_t start_time,
                                std::uint64_t utime = 10,
                                std::uint64_t stime = 20) {
  return std::to_string(pid) + " (" + comm + ") S " + std::to_string(ppid) +
         " 1 1 0 -1 4194304 100 0 0 0 " + std::to_string(utime) + " " +
         std::to_string(stime) + " 0 0 20 0 1 0 " + std::to_string(start_time) +
         " 1000000 500 0 0 0 0";
}

inline void WriteFakeProcEntry(const std::string& root, int pid,
                               const std::string& comm, int ppid,
                               std::uint64_t start_time,
                               bool with_tail = true) {
  const std::string kDir = root + "/" + std::to_string(pid);
  std::filesystem::create_directories(kDir);
  WriteTextFile(kDir + "/stat", ProcStatLine(pid, comm, ppid, start_time));
  if (!with_tail) {
    return;
  }
  const std::string kUid = std::to_string(getuid());
  WriteTextFile(kDir + "/status", "Name:\t" + comm + "\nUid:\t" + kUid + "\t" +
                                      kUid + "\t" + kUid + "\t" + kUid + "\n");
  WriteTextFile(kDir + "/statm", "1000000 1000000 0 0 0 0 0\n");
}

struct XdgEnvGuard {
  std::string old_home;
  std::string old_dirs;
  bool had_home = false;
  bool had_dirs = false;

  XdgEnvGuard() {
    if (const char* value = std::getenv("XDG_CONFIG_HOME"); value != nullptr) {
      had_home = true;
      old_home = value;
    }
    if (const char* value = std::getenv("XDG_CONFIG_DIRS"); value != nullptr) {
      had_dirs = true;
      old_dirs = value;
    }
  }

  ~XdgEnvGuard() {
    if (had_home) {
      setenv("XDG_CONFIG_HOME", old_home.c_str(), 1);
    } else {
      unsetenv("XDG_CONFIG_HOME");
    }
    if (had_dirs) {
      setenv("XDG_CONFIG_DIRS", old_dirs.c_str(), 1);
    } else {
      unsetenv("XDG_CONFIG_DIRS");
    }
  }

  XdgEnvGuard(const XdgEnvGuard&) = delete;
  XdgEnvGuard& operator=(const XdgEnvGuard&) = delete;
};

// Same deal for PATH: the uninstall stub tests prepend their own bin dir
// and must put the real PATH back for whatever runs after them.
struct PathEnvGuard {
  std::string old_path;
  bool had_path = false;

  PathEnvGuard() {
    if (const char* value = std::getenv("PATH"); value != nullptr) {
      had_path = true;
      old_path = value;
    }
  }

  ~PathEnvGuard() {
    if (had_path) {
      setenv("PATH", old_path.c_str(), 1);
    } else {
      unsetenv("PATH");
    }
  }

  PathEnvGuard(const PathEnvGuard&) = delete;
  PathEnvGuard& operator=(const PathEnvGuard&) = delete;
};

// One test's isolated autostart world: user home at <root>/user_home,
// system autostart at <root>/system_root/autostart, gone with the test.
struct StartupFixture {
  XdgEnvGuard guard;
  const std::string kRoot = MakeTempRoot();
  const std::string kUserHome = kRoot + "/user_home";
  const std::string kUserAutostart = kUserHome + "/autostart";
  const std::string kSystemRoot = kRoot + "/system_root";
  const std::string kSystemAutostart = kSystemRoot + "/autostart";

  StartupFixture() {
    std::error_code ec;
    std::filesystem::create_directories(kUserAutostart, ec);
    std::filesystem::create_directories(kSystemAutostart, ec);
    setenv("XDG_CONFIG_HOME", kUserHome.c_str(), 1);
    setenv("XDG_CONFIG_DIRS", kSystemRoot.c_str(), 1);
  }

  ~StartupFixture() {
    if (!kRoot.empty()) {
      std::filesystem::remove_all(kRoot);
    }
  }

  StartupFixture(const StartupFixture&) = delete;
  StartupFixture& operator=(const StartupFixture&) = delete;

  [[nodiscard]] std::string UserFile(const std::string& filename) const {
    return kUserAutostart + "/" + filename;
  }
};

}  // namespace tauriel_test

#endif  // TAURIEL_TESTS_UNIT_TEST_HELPERS_HPP
