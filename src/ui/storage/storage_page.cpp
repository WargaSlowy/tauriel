#include "tauriel/ui/storage/storage_page.hpp"

#include <QComboBox>
#include <QCompleter>
#include <QDir>
#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMetaObject>
#include <QPushButton>
#include <QSignalBlocker>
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

#include "tauriel/applications/package_manager.hpp"
#include "tauriel/hardware/disk_health.hpp"
#include "tauriel/hardware/disk_info.hpp"
#include "tauriel/hardware/sensors.hpp"
#include "tauriel/monitoring/storage/storage_monitor.hpp"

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

StoragePage::StoragePage(QWidget* parent, std::vector<std::string> disks)
    : QWidget(parent), fixed_disks_(std::move(disks)) {
  setObjectName(QStringLiteral("storagePage"));
  auto* page = new QGridLayout(this);
  page->setContentsMargins(0, 0, 0, 0);
  page->setHorizontalSpacing(14);
  page->setVerticalSpacing(14);
  page->setColumnStretch(0, 2);
  page->setColumnStretch(1, 1);
  page->setRowStretch(0, 3);
  page->setRowStretch(1, 2);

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
  page->addWidget(card_.widget, 0, 0, 1, 2);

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
  page->addWidget(dir_card_.widget, 1, 0);

  temp_card_ = MakeCard(tr("DISK INFO"), tr("sysfs drive details"), this);
  temp_card_.body->setSpacing(8);
  disk_select_row_ = new QWidget(temp_card_.widget);
  disk_select_row_->setObjectName(QStringLiteral("diskSelectRow"));
  auto* disk_select_layout = new QHBoxLayout(disk_select_row_);
  disk_select_layout->setContentsMargins(0, 0, 0, 0);
  disk_select_layout->setSpacing(8);
  disk_select_label_ = new QLabel(tr("DEVICE"), disk_select_row_);
  disk_select_label_->setObjectName(QStringLiteral("diskSelectLabel"));
  disk_combo_ = new QComboBox(disk_select_row_);
  disk_combo_->setObjectName(QStringLiteral("diskCombo"));
  disk_combo_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  disk_select_layout->addWidget(disk_select_label_);
  disk_select_layout->addWidget(disk_combo_, 1);
  disk_select_row_->setVisible(false);
  temp_card_.body->addWidget(disk_select_row_);
  temp_grid_ = new QWidget(temp_card_.widget);
  temp_grid_->setObjectName(QStringLiteral("diskTempGrid"));
  temp_grid_layout_ = new QGridLayout(temp_grid_);
  temp_grid_layout_->setContentsMargins(0, 0, 0, 0);
  temp_grid_layout_->setHorizontalSpacing(8);
  temp_grid_layout_->setVerticalSpacing(8);
  temp_grid_layout_->setColumnStretch(0, 1);
  temp_grid_layout_->setColumnStretch(1, 1);
  temp_grid_layout_->setAlignment(Qt::AlignTop);
  temp_card_.body->addWidget(temp_grid_);
  disk_info_block_ = new QWidget(temp_card_.widget);
  disk_info_block_->setObjectName(QStringLiteral("diskInfoBlock"));
  disk_info_layout_ = new QGridLayout(disk_info_block_);
  disk_info_layout_->setContentsMargins(0, 0, 0, 0);
  disk_info_layout_->setHorizontalSpacing(8);
  disk_info_layout_->setVerticalSpacing(3);
  disk_info_layout_->setColumnStretch(1, 1);
  temp_card_.body->addWidget(disk_info_block_);
  temp_card_.body->addStretch(1);
  page->addWidget(temp_card_.widget, 1, 1);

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
  connect(disk_combo_, &QComboBox::currentIndexChanged, this,
          &StoragePage::SelectDisk);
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
        StorageMonitor::ScanLargestDirectories(root, 10, &scan_cancel_);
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

QString StoragePage::HealthDetail(const DiskHealth& health) {
  if (!health.available) {
    return tr("NOT AVAILABLE").toUpper();
  }
  if (health.kind == "ata" && !health.wear_available) {
    return QStringLiteral("SMART");
  }
  return QStringLiteral("%1% %2")
      .arg(100 - health.percent_used)
      .arg(tr("LEFT").toUpper());
}

void StoragePage::RenderTemperatures() {
  while (QLayoutItem* item = temp_grid_layout_->takeAt(0)) {
    delete item->widget();
    delete item;
  }
  auto* health_tile = new QWidget(temp_grid_);
  health_tile->setObjectName(QStringLiteral("diskHealthTile"));
  health_tile->setAttribute(Qt::WA_StyledBackground, true);
  auto* health_layout = new QVBoxLayout(health_tile);
  health_layout->setContentsMargins(10, 8, 10, 8);
  health_layout->setSpacing(2);
  auto* health_title = new QLabel(tr("HEALTH").toUpper(), health_tile);
  health_title->setObjectName(QStringLiteral("diskHealthTitle"));
  QString health_text = QStringLiteral("n/a");
  QString health_key = QStringLiteral("na");
  if (disk_health_.available) {
    if (disk_health_.status == "GOOD") {
      health_text = tr("GOOD");
      health_key = QStringLiteral("good");
    } else if (disk_health_.status == "CAUTION") {
      health_text = tr("CAUTION");
      health_key = QStringLiteral("caution");
    } else if (disk_health_.status == "BAD") {
      health_text = tr("BAD");
      health_key = QStringLiteral("bad");
    }
  }
  auto* health_value = new QLabel(health_text, health_tile);
  health_value->setObjectName(QStringLiteral("diskHealthValue"));
  health_value->setProperty("healthStatus", health_key);
  const QString kHealthLabel = HealthDetail(disk_health_);
  auto* health_label = new QLabel(kHealthLabel, health_tile);
  health_label->setObjectName(QStringLiteral("diskHealthLabel"));
  health_layout->addWidget(health_title);
  health_layout->addWidget(health_value);
  health_layout->addWidget(health_label);
  temp_grid_layout_->addWidget(health_tile, 0, 0);

  const auto kAddTile = [this](int row, int column, int span,
                               const QString& device, const QString& value,
                               const QString& label) {
    auto* tile = new QWidget(temp_grid_);
    tile->setObjectName(QStringLiteral("diskTempTile"));
    tile->setAttribute(Qt::WA_StyledBackground, true);
    auto* layout = new QVBoxLayout(tile);
    layout->setContentsMargins(10, 8, 10, 8);
    layout->setSpacing(2);
    auto* device_label = new QLabel(device.toUpper(), tile);
    device_label->setObjectName(QStringLiteral("diskTempDevice"));
    auto* value_label = new QLabel(value, tile);
    value_label->setObjectName(QStringLiteral("diskTempValue"));
    auto* sensor_label = new QLabel(label.toUpper(), tile);
    sensor_label->setObjectName(QStringLiteral("diskTempLabel"));
    layout->addWidget(device_label);
    layout->addWidget(value_label);
    layout->addWidget(sensor_label);
    temp_grid_layout_->addWidget(tile, row, column, 1, span);
  };
  constexpr int kColumns = 2;
  if (disk_temps_.empty()) {
    kAddTile(0, 1, 1, QString(), QStringLiteral("n/a"), tr("NOT SUPPORTED"));
    return;
  }
  for (std::size_t i = 0; i < disk_temps_.size(); ++i) {
    const DiskTemperature& entry = disk_temps_[i];
    const int kIndex = static_cast<int>(i) + 1;  // health tile is first
    const int kRow = kIndex / kColumns;
    const int kColumn = kIndex % kColumns;
    kAddTile(kRow, kColumn, 1, QString::fromStdString(entry.device),
             QStringLiteral("%1°C").arg(entry.celsius, 0, 'f', 0),
             QString::fromStdString(entry.label));
  }
}

void StoragePage::SyncDiskCombo() {
  const QSignalBlocker kBlocker(disk_combo_);
  disk_combo_->clear();
  for (const std::string& disk : disk_names_) {
    const QString kName = QString::fromStdString(disk);
    disk_combo_->addItem(kName, kName);
  }
  if (std::ranges::find(disk_names_, selected_disk_) == disk_names_.end()) {
    selected_disk_ = disk_names_.empty() ? std::string() : disk_names_.front();
  }
  disk_combo_->setCurrentIndex(
      disk_combo_->findData(QString::fromStdString(selected_disk_)));
  disk_select_row_->setVisible(disk_names_.size() > 1);
}

void StoragePage::SelectDisk(int index) {
  const std::string kDisk =
      disk_combo_->itemData(index).toString().toStdString();
  if (kDisk.empty() || kDisk == selected_disk_) {
    return;
  }
  selected_disk_ = kDisk;
  LoadSelectedDisk();
}

void StoragePage::LoadSelectedDisk() {
  disk_health_ = DiskHealthReader::GetDiskHealth(selected_disk_);
  disk_info_ = DiskInfoReader::GetDiskInfo(selected_disk_);
  RenderTemperatures();
  RenderDiskInfo();
}

void StoragePage::RenderDiskInfo() {
  while (QLayoutItem* item = disk_info_layout_->takeAt(0)) {
    delete item->widget();
    delete item;
  }
  const auto kAdd = [this](int row, const QString& key, const char* object,
                           const std::string& value) {
    auto* key_label = new QLabel(key.toUpper(), disk_info_block_);
    key_label->setObjectName(QStringLiteral("diskInfoKey"));
    const QString kValue = value.empty()
                               ? QStringLiteral("n/a")
                               : QString::fromStdString(value).toUpper();
    auto* value_label = new QLabel(kValue, disk_info_block_);
    value_label->setObjectName(QString::fromLatin1(object));
    value_label->setProperty("diskInfoValue", true);
    value_label->setWordWrap(true);
    disk_info_layout_->addWidget(key_label, row, 0, Qt::AlignTop);
    disk_info_layout_->addWidget(value_label, row, 1, Qt::AlignTop);
  };
  kAdd(0, tr("DRIVER"), "diskInfoDriver", disk_info_.driver);
  kAdd(1, tr("SERIAL"), "diskInfoSerial", disk_info_.serial);
  kAdd(2, tr("FIRMWARE"), "diskInfoFirmware", disk_info_.firmware);
  kAdd(3, tr("STANDARD"), "diskInfoStandard", disk_info_.standard);
  kAdd(4, tr("FEATURES"), "diskInfoFeatures", disk_info_.features);
  kAdd(5, tr("ROTATION"), "diskInfoRotation",
       DiskInfoReader::FormatRotationRate(disk_info_.rotation_rate));
  kAdd(6, tr("NAND"), "diskInfoNand", disk_info_.nand_type);
  const std::string kWear = disk_health_.wear_available
                                ? std::to_string(disk_health_.percent_used) +
                                      "% " + tr("USED").toUtf8().toStdString()
                                : std::string();
  kAdd(7, tr("WEAR"), "diskInfoWear", kWear);
  const std::string kCrc = disk_health_.crc_available
                               ? std::to_string(disk_health_.crc_errors)
                               : std::string();
  kAdd(8, tr("CRC ERROR"), "diskInfoCrc", kCrc);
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
      StorageMonitor::ListMountedFilesystems();
  const std::map<std::string, DiskCounters> kCounters =
      StorageMonitor::ListDiskCounters();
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
  const std::vector<std::string> kDisks =
      fixed_disks_.empty() ? DiskInfoReader::ListWholeDisks() : fixed_disks_;
  if (kDisks != disk_names_) {
    disk_names_ = kDisks;
    SyncDiskCombo();
  }
  disk_temps_ = SensorReader::GetDiskTemperatures();
  LoadSelectedDisk();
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
  if (auto* temp_title =
          temp_card_.widget->findChild<QLabel*>(QStringLiteral("cardTitle"))) {
    temp_title->setText(tr("DISK INFO").toUpper());
  }
  temp_card_.subtitle->setText(tr("sysfs drive details").toUpper());
  disk_select_label_->setText(tr("DEVICE"));
  RenderTemperatures();
  RenderDiskInfo();
  RenderScanStatus();
  FitColumns();
}

}  // namespace tauriel