#ifndef TAURIEL_APPLICATIONS_STARTUP_MANAGER_HPP
#define TAURIEL_APPLICATIONS_STARTUP_MANAGER_HPP

#include <string>
#include <vector>

namespace tauriel {

// One row of the Startup Apps list, merged from the XDG autostart
// files. The UI only ever sees these rows and StartupManager, it never
// opens a .desktop file itself.
struct StartupApp {
  std::string filename;  // "foo.desktop"
  std::string path;  // governing file: user copy if present, else system file
  std::string name;
  std::string generic_name;
  std::string comment;
  std::string icon;
  std::string exec;
  // effective state (user override wins, else system default)
  bool hidden = false;
  // true when no user copy exists
  bool from_system = false;
  // Hidden in the system file, false when no system file
  bool system_default_hidden = false;
};

// XDG autostart manager. The only place .desktop files get read or
// written: system files stay read-only, string results are "" on success
// or a message naming the path that failed.
class StartupManager {
 public:
  static std::vector<StartupApp> GetStartupApps();
  static std::string SetStartupEnabled(const StartupApp& app, bool enabled);
  static std::string SaveStartupApp(const StartupApp& app,
                                    const std::string& name,
                                    const std::string& generic_name,
                                    const std::string& comment,
                                    const std::string& icon,
                                    const std::string& exec);
  static std::string DeleteStartupApp(const StartupApp& app);
};

}  // namespace tauriel

#endif  // TAURIEL_APPLICATIONS_STARTUP_MANAGER_HPP
