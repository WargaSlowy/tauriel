#ifndef TAURIEL_SETTINGS_PAGE_HPP
#define TAURIEL_SETTINGS_PAGE_HPP

#include <QWidget>

#include "tauriel/ui/widgets/card.hpp"

class QComboBox;
class QLabel;

namespace tauriel {

// The SETTINGS section: which UI language the app runs in and the ABOUT
// card (app name, version, engine, license, credit). Persists through
// AppSettings and notifies the owner through a signal; the page never
// reaches into sibling pages.
class SettingsPage : public QWidget {
  Q_OBJECT

 public:
  explicit SettingsPage(QWidget* parent = nullptr);

 signals:
  void LanguageChanged(const QString& code);

 private:
  void Retranslate();

  QComboBox* lang_combo_ = nullptr;
  QLabel* lang_label_ = nullptr;
  QLabel* about_ver_ = nullptr;
  QLabel* about_meta_ = nullptr;
  QLabel* about_credit_ = nullptr;
  Card appearance_card_;
  Card about_card_;
};

}  // namespace tauriel

#endif  // TAURIEL_SETTINGS_PAGE_HPP