#include "storage_page.hpp"

#include <QEvent>
#include <QHeaderView>
#include <QLabel>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <map>
#include <string>
#include <system_error>
#include <utility>

#include "system_info.hpp"

namespace tauriel {

namespace {

constexpr double kSectorBytes = 512.0;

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

QString HumanRate(double bytes_per_s) {
  constexpr std::array<const char*, 5> kUnits = {"B", "K", "M", "G", "T"};
  if (bytes_per_s < 1024.0) {
    return QStringLiteral("%1 B/s").arg(QString::number(bytes_per_s, 'f', 0));
  }
  std::size_t unit = 0;
  while (bytes_per_s >= 1024.0 && unit + 1 < kUnits.size()) {
    bytes_per_s /= 1024.0;
    ++unit;
  }
  return QStringLiteral("%1 %2/s").arg(QString::number(bytes_per_s, 'f', 1),
                                       QLatin1StringView(kUnits[unit]));
}

// Kernel name for a mounted device: /dev/nvme0n1p6 -> nvme0n1p6 and
// /dev/mapper/vg-lv -> dm-0 after resolving the symlink.
std::string DiskName(const std::string& device) {
  std::error_code ec;
  const std::filesystem::path kReal = std::filesystem::canonical(device, ec);
  const std::string kPath = ec ? device : kReal.string();
  return std::filesystem::path(kPath).filename().string();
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
  mount_table_->setColumnCount(8);
  mount_table_->setShowGrid(false);
  mount_table_->setHorizontalHeaderLabels({
      tr("DEVICE"),
      tr("MOUNT POINT"),
      tr("TYPE"),
      tr("SIZE"),
      tr("USED"),
      QStringLiteral("USE%"),
      tr("READ"),
      tr("WRITE"),
  });
  mount_table_->verticalHeader()->setVisible(false);
  mount_table_->setAlternatingRowColors(true);
  mount_table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  mount_table_->viewport()->installEventFilter(this);
  mount_table_->setMinimumHeight(320);
  card_.body->addWidget(mount_table_, 1);
  page->addWidget(card_.widget, 1);
  Refresh();
}

void StoragePage::Refresh() {
  const std::vector<MountedFilesystem> kMounts =
      SystemInfo::ListMountedFilesystems();
  const std::map<std::string, DiskCounters> kCounters =
      SystemInfo::ListDiskCounters();
  const auto kNow = std::chrono::steady_clock::now();
  std::map<std::string, std::pair<QString, QString>> rates;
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

    QString read_text = QStringLiteral("n/a");
    QString write_text = QStringLiteral("n/a");
    const std::string kName = DiskName(m.device);
    const auto kCounterIt = kCounters.find(kName);
    if (kCounterIt != kCounters.end()) {
      const auto kRateIt = rates.find(kName);
      if (kRateIt != rates.end()) {
        read_text = kRateIt->second.first;
        write_text = kRateIt->second.second;
      } else {
        const DiskCounters& counters = kCounterIt->second;
        DiskSample& sample = disk_samples_[kName];
        double read_bytes_s = 0;
        double write_bytes_s = 0;
        if (sample.primed) {
          const double kElapsed =
              std::chrono::duration<double>(kNow - sample.time).count();
          if (kElapsed > 0 && counters.read_sectors >= sample.read_sectors &&
              counters.written_sectors >= sample.written_sectors) {
            read_bytes_s = static_cast<double>(counters.read_sectors -
                                               sample.read_sectors) *
                           kSectorBytes / kElapsed;
            write_bytes_s = static_cast<double>(counters.written_sectors -
                                                sample.written_sectors) *
                            kSectorBytes / kElapsed;
          }
        }
        sample = {
            .read_sectors = counters.read_sectors,
            .written_sectors = counters.written_sectors,
            .time = kNow,
            .primed = true,
        };
        read_text = HumanRate(read_bytes_s);
        write_text = HumanRate(write_bytes_s);
        rates[kName] = {read_text, write_text};
      }
    }
    mount_table_->setItem(row, 6, new QTableWidgetItem(read_text));
    mount_table_->setItem(row, 7, new QTableWidgetItem(write_text));
  }
  FitColumns();
}

void StoragePage::FitColumns() {
  if (fitting_ || mount_table_ == nullptr) {
    return;
  }
  fitting_ = true;
  int others = 0;
  for (int column = 0; column < 8; ++column) {
    if (column == 1) {
      continue;
    }
    mount_table_->resizeColumnToContents(column);
    others += mount_table_->columnWidth(column);
  }
  // Mount point takes the leftover width but never less than its header
  // text; when the viewport is too narrow the table scrolls instead of
  // eliding a column header.
  const int kMountWidth =
      std::max(mount_table_->horizontalHeader()->sectionSizeHint(1),
               mount_table_->viewport()->width() - others);
  mount_table_->setColumnWidth(1, kMountWidth);
  fitting_ = false;
}

bool StoragePage::eventFilter(QObject* watched, QEvent* event) {
  if (watched == mount_table_->viewport() && event->type() == QEvent::Resize) {
    FitColumns();
  }
  return QWidget::eventFilter(watched, event);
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
      tr("READ"),
      tr("WRITE"),
  });
  FitColumns();
}

}  // namespace tauriel