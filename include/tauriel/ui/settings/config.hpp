#ifndef TAURIEL_CONFIG_HPP
#define TAURIEL_CONFIG_HPP

#include <QSettings>
#include <QString>

namespace tauriel {

// One settings identity everywhere: the probe never runs main.cpp, so no
// application-name globals may be relied on. Each call returns a fresh
// instance over the same file; QSettings shares one backend per path and
// the destructor syncs, so a write is visible to the next read.
inline QSettings AppSettings() {
  return {QSettings::IniFormat, QSettings::UserScope, QStringLiteral("tauriel"),
          QStringLiteral("tauriel")};
}

// Installs the translator for code and sets layout direction (right to
// left for Arabic). "en" is the source language and always succeeds;
// any other code returns false when the build ships no translation for
// it, in which case no translator stays installed.
bool ApplyLanguage(const QString& code);

}  // namespace tauriel

#endif  // TAURIEL_CONFIG_HPP
