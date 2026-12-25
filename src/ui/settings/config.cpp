#include "tauriel/ui/settings/config.hpp"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QTranslator>

#include "tauriel/ui/i18n/i18n_table.hpp"

namespace tauriel {

namespace {

// Serves translations straight from the compiled-in table, so a language
// switch has no resource file to find and can never fail to load.
class TableTranslator : public QTranslator {
 public:
  void SetCode(const QString& code) { code_ = code; }
  [[nodiscard]] bool isEmpty() const override { return false; }
  QString translate(const char* context, const char* source_text,
                    const char* /*disambiguation*/, int /*n*/) const override {
    return i18n::Lookup(code_, context, source_text);
  }

 private:
  QString code_;
};

}  // namespace

bool ApplyLanguage(const QString& code) {
  static TableTranslator translator;
  QCoreApplication::removeTranslator(&translator);
  QGuiApplication::setLayoutDirection(
      code == QStringLiteral("ar") ? Qt::RightToLeft : Qt::LeftToRight);
  if (code == QStringLiteral("en")) {
    return true;  // source language: nothing to install
  }
  if (!i18n::KnownCode(code)) {
    return false;  // unknown code: run untranslated
  }
  translator.SetCode(code);
  QCoreApplication::installTranslator(&translator);
  return true;
}

}  // namespace tauriel
