#include "storage_page.hpp"

#include <QCompleter>
#include <QDir>
#include <QEvent>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMetaObject>
#include <QPushButton>
#include <QStringListModel>
#include <QTableWidget>
#include <QThread>
#include <QTimer>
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
  mount_table_->setMinimumHeight(160);
  card_.body->addWidget(mount_table_, 1);
  page->addWidget(card_.widget, 3);

  dir_card_ =
      MakeCard(tr("LARGEST DIRECTORIES"), tr("folder size scanner"), this);
  auto* controls = new QHBoxLayout;
  controls->setSpacing(8);
  dir_path_ = new QLineEdit;
  dir_path_->setObjectName(QStringLiteral("dirScanPath"));
  dir_path_->setText(QDir::homePath());
  dir_path_->setPlaceholderText(tr("folder to scan"));
  dir_completion_model_ = new QStringListModel(this);
  dir_completer_ = new QCompleter(dir_completion_model_, this);
  dir_completer_->setCaseSensitivity(Qt::CaseInsensitive);
  dir_completer_->setCompletionMode(QCompleter::PopupCompletion);
  dir_path_->setCompleter(dir_completer_);
  dir_completion_timer_ = new QTimer(this);
  dir_completion_timer_->setSingleShot(true);
  dir_completion_timer_->setInterval(120);
  dir_scan_ = new QPushButton(tr("SCAN"));
  dir_scan_->setObjectName(QStringLiteral("dirScanButton"));
  dir_scan_->setCursor(Qt::PointingHandCursor);
  dir_cancel_ = new QPushButton(tr("CANCEL"));
  dir_cancel_->setObjectName(QStringLiteral("dirCancelButton"));
  dir_cancel_->setCursor(Qt::PointingHandCursor);
  dir_cancel_->setEnabled(false);
  controls->addWidget(dir_path_, 1);
  controls->addWidget(dir_scan_);
  controls->addWidget(dir_cancel_);
  dir_card_.body->addLayout(controls);

  dir_status_ = new QLabel;
  dir_status_->setObjectName(QStringLiteral("dirScanStatus"));
  dir_status_->setWordWrap(true);
  dir_card_.body->addWidget(dir_status_);

  dir_table_ = new QTableWidget;
  dir_table_->setObjectName(QStringLiteral("dirTable"));
  dir_table_->setColumnCount(3);
  dir_table_->setShowGrid(false);
  dir_table_->setHorizontalHeaderLabels(
      {tr("DIRECTORY"), tr("SIZE"), tr("FILES")});
  dir_table_->verticalHeader()->setVisible(false);
  dir_table_->setAlternatingRowColors(true);
  dir_table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  dir_table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
  dir_table_->horizontalHeader()->setSectionResizeMode(
      1, QHeaderView::ResizeToContents);
  dir_table_->horizontalHeader()->setSectionResizeMode(
      2, QHeaderView::ResizeToContents);
  dir_table_->setMinimumHeight(100);
  dir_card_.body->addWidget(dir_table_, 1);
  page->addWidget(dir_card_.widget, 2);

  connect(dir_scan_, &QPushButton::clicked, this,
          &StoragePage::ScanDirectories);
  connect(dir_cancel_, &QPushButton::clicked, this, [this] {
    scan_cancel_.store(true);
    dir_cancel_->setEnabled(false);
  });
  connect(dir_path_, &QLineEdit::textEdited, this,
          [this](const QString&) { dir_completion_timer_->start(); });
  connect(dir_completion_timer_, &QTimer::timeout, this,
          &StoragePage::UpdatePathCompletions);
  Refresh();
}

StoragePage::~StoragePage() {
  scan_cancel_.store(true);
  if (scan_thread_ != nullptr) {
    scan_thread_->wait();
    scan_thread_ = nullptr;
  }
}

void StoragePage::ScanDirectories() {
  if (scanning_) {
    return;
  }
  const QString kRoot = dir_path_->text().trimmed();
  if (kRoot.isEmpty()) {
    has_result_ = false;
    dir_status_->setText(tr("enter a folder path"));
    return;
  }
  dir_table_->setRowCount(0);
  has_result_ = false;
  scan_cancel_.store(false);
  scanning_ = true;
  dir_scan_->setEnabled(false);
  dir_cancel_->setEnabled(true);
  dir_path_->setEnabled(false);
  dir_status_->setText(tr("scanning…"));

  QThread* thread = QThread::create([this, root = kRoot.toStdString()] {
    const DirectoryScanResult kResult =
        SystemInfo::ScanLargestDirectories(root, 10, &scan_cancel_);
    QMetaObject::invokeMethod(
        this, [this, kResult] { FinishScan(kResult); }, Qt::QueuedConnection);
  });
  thread->setParent(this);
  scan_thread_ = thread;
  connect(thread, &QThread::finished, this, [this, thread] {
    if (scan_thread_ == thread) {
      scan_thread_ = nullptr;
    }
    thread->deleteLater();
  });
  thread->start();
}

void StoragePage::FinishScan(const DirectoryScanResult& result) {
  scanning_ = false;
  last_result_ = result;
  has_result_ = true;
  dir_path_->setEnabled(true);
  dir_scan_->setEnabled(true);
  dir_cancel_->setEnabled(false);
  dir_table_->setRowCount(0);
  if (!result.cancelled && result.readable) {
    const int kRows = static_cast<int>(result.directories.size());
    dir_table_->setRowCount(kRows);
    for (int row = 0; row < kRows; ++row) {
      const DirectoryUsage& entry =
          result.directories[static_cast<std::size_t>(row)];
      dir_table_->setItem(
          row, 0, new QTableWidgetItem(QString::fromStdString(entry.path)));
      dir_table_->setItem(row, 1,
                          new QTableWidgetItem(HumanBytes(entry.bytes)));
      dir_table_->setItem(row, 2,
                          new QTableWidgetItem(QString::number(
                              static_cast<qulonglong>(entry.files))));
    }
  }
  RenderScanStatus();
}

void StoragePage::UpdatePathCompletions() {
  const QString kText = dir_path_->text();
  QStringList candidates;
  if (kText.startsWith('/')) {
    const qsizetype kSlash = kText.lastIndexOf('/');
    const QString kDirPart =
        kSlash == 0 ? QStringLiteral("/") : kText.left(kSlash);
    const QString kNamePrefix = kText.mid(kSlash + 1);
    QDir::Filters filters = QDir::Dirs | QDir::NoDotAndDotDot;
    if (kNamePrefix.startsWith('.')) {
      filters |= QDir::Hidden;
    }
    const QFileInfoList kEntries =
        QDir(kDirPart).entryInfoList(filters, QDir::Name | QDir::IgnoreCase);
    const QString kBase = kDirPart.endsWith('/') ? kDirPart : kDirPart + '/';
    constexpr qsizetype kMaxSuggestions = 100;
    for (const QFileInfo& info : kEntries) {
      if (!info.isDir() ||
          !info.fileName().startsWith(kNamePrefix, Qt::CaseInsensitive)) {
        continue;
      }
      candidates.append(kBase + info.fileName() + '/');
      if (candidates.size() >= kMaxSuggestions) {
        break;
      }
    }
  }
  dir_completion_model_->setStringList(candidates);
  dir_completer_->setCompletionPrefix(QString());
  dir_completer_->setCompletionPrefix(kText);
  if (!candidates.isEmpty()) {
    dir_completer_->complete();
  }
}

void StoragePage::RenderScanStatus() {
  if (scanning_) {
    dir_status_->setText(tr("scanning…"));
    return;
  }
  if (!has_result_) {
    dir_status_->clear();
    return;
  }
  if (last_result_.cancelled) {
    dir_status_->setText(tr("scan cancelled"));
    return;
  }
  if (!last_result_.readable) {
    dir_status_->setText(QString::fromStdString(last_result_.error));
    return;
  }
  dir_status_->setText(
      tr("%1 directories · %2 files · %3 skipped")
          .arg(static_cast<qulonglong>(last_result_.directories.size()))
          .arg(static_cast<qulonglong>(last_result_.total_files))
          .arg(static_cast<qulonglong>(last_result_.skipped)));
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
  if (auto* dir_title =
          dir_card_.widget->findChild<QLabel*>(QStringLiteral("cardTitle"))) {
    dir_title->setText(tr("LARGEST DIRECTORIES").toUpper());
  }
  dir_card_.subtitle->setText(tr("folder size scanner").toUpper());
  dir_scan_->setText(tr("SCAN"));
  dir_cancel_->setText(tr("CANCEL"));
  dir_path_->setPlaceholderText(tr("folder to scan"));
  dir_table_->setHorizontalHeaderLabels(
      {tr("DIRECTORY"), tr("SIZE"), tr("FILES")});
  RenderScanStatus();
  FitColumns();
}

}  // namespace tauriel