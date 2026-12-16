#include "settings_page.hpp"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <array>

#include "card.hpp"
#include "config.hpp"
#include "system_info.hpp"

namespace tauriel {

namespace {

// Combo order is load-bearing: the probe pins index 3 to Français.
struct LanguageOption {
  const char* code;
  const char* name;
};

const std::array kLanguages = {
    LanguageOption{.code = "en", .name = "English"},
    LanguageOption{.code = "id", .name = "Bahasa Indonesia"},
    LanguageOption{.code = "ar", .name = "العربية"},
    LanguageOption{.code = "fr", .name = "Français"},
    LanguageOption{.code = "nl", .name = "Nederlands"},
    LanguageOption{.code = "es", .name = "Español"},
};

}  // namespace

SettingsPage::SettingsPage(QWidget* parent) : QWidget(parent) {
  auto* row = new QHBoxLayout(this);
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(14);

  appearance_card_ = MakeCard(tr("APPEARANCE"), tr("interface language"), this);
  lang_label_ = new QLabel(tr("LANGUAGE"));
  appearance_card_.body->addWidget(lang_label_);
  lang_combo_ = new QComboBox;
  lang_combo_->setObjectName(QStringLiteral("langCombo"));
  for (const LanguageOption& option : kLanguages) {
    lang_combo_->addItem(QString::fromUtf8(option.name),
                         QString::fromUtf8(option.code));
  }
  appearance_card_.body->addWidget(lang_combo_);
  appearance_card_.body->addStretch(1);
  row->addWidget(appearance_card_.widget, 1);

  storage_card_ = MakeCard(tr("STORAGE"), tr("device detection"), this);
  disk_label_ = new QLabel(tr("DETECT DISK"));
  storage_card_.body->addWidget(disk_label_);
  disk_combo_ = new QComboBox;
  disk_combo_->setObjectName(QStringLiteral("diskCombo"));
  disk_combo_->addItem(tr("Auto"), QString());  // empty userData = auto
  const std::vector<std::string> kDisks = SystemInfo::ListWholeDisks();
  for (const std::string& disk : kDisks) {
    const QString kName = QString::fromStdString(disk);
    disk_combo_->addItem(kName, kName);
  }
  storage_card_.body->addWidget(disk_combo_);
  storage_card_.body->addStretch(1);
  row->addWidget(storage_card_.widget, 1);

  // Restore before connecting: a restore must never rewrite what it read.
  const int kLangIndex =
      lang_combo_->findData(AppSettings().value("language", "en"));
  lang_combo_->setCurrentIndex(kLangIndex >= 0 ? kLangIndex : 0);
  const int kDiskIndex = disk_combo_->findData(AppSettings().value("disk"));
  disk_combo_->setCurrentIndex(kDiskIndex >= 0 ? kDiskIndex : 0);

  connect(lang_combo_, &QComboBox::currentIndexChanged, this,
          [this](int index) {
            const QString kCode = lang_combo_->itemData(index).toString();
            AppSettings().setValue(QStringLiteral("language"), kCode);
            emit LanguageChanged(kCode);
            // tr() must resolve under the translator the emit just installed.
            Retranslate();
          });
  connect(disk_combo_, &QComboBox::currentIndexChanged, this,
          [this](int index) {
            const QString kDevice = disk_combo_->itemData(index).toString();
            AppSettings().setValue(QStringLiteral("disk"), kDevice);
            emit DiskChanged(kDevice);
          });
}

void SettingsPage::Retranslate() {
  // MakeCard uppercases title and subtitle at build time; mirror that so
  // retranslated text gets the same treatment.
  if (auto* title = appearance_card_.widget->findChild<QLabel*>(
          QStringLiteral("cardTitle"))) {
    title->setText(tr("APPEARANCE").toUpper());
  }
  appearance_card_.subtitle->setText(tr("interface language").toUpper());
  lang_label_->setText(tr("LANGUAGE"));
  if (auto* title = storage_card_.widget->findChild<QLabel*>(
          QStringLiteral("cardTitle"))) {
    title->setText(tr("STORAGE").toUpper());
  }
  storage_card_.subtitle->setText(tr("device detection").toUpper());
  disk_label_->setText(tr("DETECT DISK"));
  disk_combo_->setItemText(0, tr("Auto"));
}

}  // namespace tauriel
