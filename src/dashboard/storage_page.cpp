#include "storage_page.hpp"

#include <QHeaderView>
#include <QLabel>
#include <QTableWidget>
#include <QVBoxLayout>
#include <array>

#include "system_info.hpp"

namespace tauriel {

namespace {

QString HumanBytes(std::int64_t bytes) {
  constexpr std::array<const char*, 5> kUnits = {"B", "K", "M", "G", "T"};
  if (bytes < 1024) {
    return QStringLiteral("%1 B").arg(bytes);
  }
  auto value = static_cast<double>(bytes);
  std::size_t unit = 0;
  while (value >= 1024.0 && unit + 1 < kUnits.size()) {
    value /= 1024.0;
    ++unit;
  }
  return QStringLiteral("%1 %2").arg(QString::number(value, 'f', 1),
                                     QLatin1StringView(kUnits[unit]));
}

}  // namespace

StoragePage::StoragePage(QWidget* parent) : QWidget(parent) {
  setObjectName(QStringLiteral("storagePage"));
  auto* page = new QVBoxLayout(this);
  page->setContentsMargins(0, 0, 0, 0);
  page->setSpacing(14);

  card_ =
      MakeCard(tr("ALL MOUNTED FILESYSTEMS"), tr("kernel mount table"), this);
  mount_table_ = new QTableWidget;
  mount_table_->setObjectName(QStringLiteral("mountTable"));
  mount_table_->setColumnCount(6);
  mount_table_->setShowGrid(false);
  mount_table_->setHorizontalHeaderLabels({
      tr("DEVICE"),
      tr("MOUNT POINT"),
      tr("TYPE"),
      tr("SIZE"),
      tr("USED"),
      QStringLiteral("USE%"),
  });
  mount_table_->verticalHeader()->setVisible(false);
  mount_table_->setAlternatingRowColors(true);
  mount_table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  for (int column = 0; column < 6; ++column) {
    mount_table_->horizontalHeader()->setSectionResizeMode(
        column,
        column == 1 ? QHeaderView::Stretch : QHeaderView::ResizeToContents);
  }
  mount_table_->setMinimumHeight(320);
  card_.body->addWidget(mount_table_, 1);
  page->addWidget(card_.widget, 1);
  Refresh();
}

void StoragePage::Refresh() {
  const std::vector<MountedFilesystem> kMounts =
      SystemInfo::ListMountedFilesystems();
  const int kRows = static_cast<int>(kMounts.size());
  mount_table_->setRowCount(kRows);
  for (int row = 0; row < kRows; ++row) {
    const MountedFilesystem& m = kMounts[static_cast<std::size_t>(row)];
    const qint64 kPercent =
        m.total_bytes > 0 ? (m.used_bytes * 100 / m.total_bytes) : 0;
    mount_table_->setItem(
        row, 0, new QTableWidgetItem(QString::fromStdString(m.device)));
    mount_table_->setItem(
        row, 1, new QTableWidgetItem(QString::fromStdString(m.mount)));
    mount_table_->setItem(
        row, 2, new QTableWidgetItem(QString::fromStdString(m.fstype)));
    mount_table_->setItem(row, 3,
                          new QTableWidgetItem(HumanBytes(m.total_bytes)));
    mount_table_->setItem(row, 4,
                          new QTableWidgetItem(HumanBytes(m.used_bytes)));
    mount_table_->setItem(
        row, 5, new QTableWidgetItem(QStringLiteral("%1%").arg(kPercent)));
  }
}

void StoragePage::Retranslate() {
  if (auto* title =
          card_.widget->findChild<QLabel*>(QStringLiteral("cardTitle"))) {
    title->setText(tr("ALL MOUNTED FILESYSTEMS").toUpper());
  }
  card_.subtitle->setText(tr("kernel mount table").toUpper());
  mount_table_->setHorizontalHeaderLabels({
      tr("DEVICE"),
      tr("MOUNT POINT"),
      tr("TYPE"),
      tr("SIZE"),
      tr("USED"),
      QStringLiteral("USE%"),
  });
}

}  // namespace tauriel