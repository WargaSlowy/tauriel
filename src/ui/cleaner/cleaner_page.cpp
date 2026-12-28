#include "tauriel/ui/cleaner/cleaner_page.hpp"

#include <QAbstractButton>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QDialog>
#include <QDir>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMetaObject>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStringListModel>
#include <QTableView>
#include <QTableWidget>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <array>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace tauriel {

namespace {

QString HumanBytes(std::uint64_t bytes) {
  constexpr std::array<const char*, 5> kUnits = {"B", "K", "M", "G", "T"};
  if (bytes < 1024) {
    return QStringLiteral("%1 B").arg(
        QString::number(static_cast<qulonglong>(bytes)));
  }
  auto value = static_cast<double>(bytes);
  std::size_t unit = 0;
  while (value >= 1024.0 && unit + 1 < kUnits.size()) {
    value /= 1024.0;
    ++unit;
  }
  return QStringLiteral("%1 %2").arg(QString::number(value, 'f', 1),
                                     QString::fromLatin1(kUnits[unit]));
}

QString CountText(std::uint64_t count) {
  return QString::number(static_cast<qulonglong>(count));
}

QString ElideText(const QString& text, qsizetype max_chars) {
  if (text.size() <= max_chars) {
    return text;
  }
  return text.left(max_chars - 1) + QStringLiteral("…");
}

}  // namespace

CleanerPage::TableModel::TableModel(CleanerPage* page)
    : QAbstractTableModel(page), page_(page) {}

int CleanerPage::TableModel::rowCount(const QModelIndex& parent) const {
  if (parent.isValid() || page_ == nullptr) {
    return 0;
  }
  return static_cast<int>(page_->last_scan_.items.size());
}

int CleanerPage::TableModel::columnCount(const QModelIndex& parent) const {
  if (parent.isValid() || page_ == nullptr) {
    return 0;
  }
  return 4;
}

QVariant CleanerPage::TableModel::data(const QModelIndex& index,
                                       int role) const {
  if (!index.isValid() || page_ == nullptr) {
    return {};
  }
  const int kRow = index.row();
  if (kRow < 0 ||
      static_cast<std::size_t>(kRow) >= page_->last_scan_.items.size()) {
    return {};
  }
  const auto kItemIndex = static_cast<std::size_t>(kRow);
  const CleanerItem& item = page_->last_scan_.items[kItemIndex];
  if (role == Qt::DisplayRole) {
    switch (index.column()) {
      case 0:
        return CleanerPage::CategoryLabel(item.category);
      case 1:
        return QString::fromStdString(item.label);
      case 2:
        return HumanBytes(item.reclaimable_bytes);
      case 3:
        return CleanerPage::DetailText(item);
      default:
        return {};
    }
  }
  if (role == Qt::ToolTipRole && index.column() == 1) {
    return QString::fromStdString(item.label);
  }
  if (role == Qt::CheckStateRole && index.column() == 0) {
    const bool kSelected =
        kItemIndex < page_->selected_.size() && page_->selected_[kItemIndex];
    return static_cast<int>(kSelected ? Qt::Checked : Qt::Unchecked);
  }
  return {};
}

bool CleanerPage::TableModel::setData(const QModelIndex& index,
                                      const QVariant& value, int role) {
  if (!index.isValid() || page_ == nullptr || index.column() != 0 ||
      role != Qt::CheckStateRole) {
    return false;
  }
  const int kRow = index.row();
  if (kRow < 0 || static_cast<std::size_t>(kRow) >= page_->selected_.size()) {
    return false;
  }
  const auto kItemIndex = static_cast<std::size_t>(kRow);
  const bool kChecked = value.toInt() == Qt::Checked;
  if (page_->selected_[kItemIndex] == kChecked) {
    return true;
  }
  page_->selected_[kItemIndex] = kChecked;
  emit dataChanged(index, index, {Qt::CheckStateRole});
  page_->SyncSelectAllCheckBox();
  page_->UpdateControlState();
  page_->RenderStatus();
  return true;
}

QVariant CleanerPage::TableModel::headerData(int section,
                                             Qt::Orientation orientation,
                                             int role) const {
  if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
    return {};
  }
  switch (section) {
    case 0:
      return CleanerPage::tr("CATEGORY");
    case 1:
      return CleanerPage::tr("ITEM");
    case 2:
      return CleanerPage::tr("SIZE");
    case 3:
      return CleanerPage::tr("DETAIL");
    default:
      return {};
  }
}

Qt::ItemFlags CleanerPage::TableModel::flags(const QModelIndex& index) const {
  if (!index.isValid()) {
    return Qt::NoItemFlags;
  }
  Qt::ItemFlags flags = QAbstractTableModel::flags(index);
  if (index.column() == 0) {
    flags |= Qt::ItemIsUserCheckable;
  }
  return flags;
}

void CleanerPage::TableModel::Reset() {
  beginResetModel();
  endResetModel();
}

void CleanerPage::TableModel::RefreshHeaders() {
  emit headerDataChanged(Qt::Horizontal, 0, 3);
}

void CleanerPage::TableModel::RefreshSelection() {
  if (page_ == nullptr) {
    return;
  }
  const int kRows = rowCount(QModelIndex());
  if (kRows <= 0) {
    return;
  }
  emit dataChanged(index(0, 0), index(kRows - 1, 0), {Qt::CheckStateRole});
}

CleanerPage::CleanerPage(QWidget* parent) : QWidget(parent) { Build(); }

CleanerPage::~CleanerPage() {
  StopWorkIndicators();
  worker_cancel_.store(true);
  if (worker_thread_ != nullptr) {
    worker_thread_->wait();
    worker_thread_ = nullptr;
  }
}

void CleanerPage::Build() {
  setObjectName(QStringLiteral("cleanerPage"));
  auto* page = new QVBoxLayout(this);
  page->setContentsMargins(0, 0, 0, 0);
  page->setSpacing(12);

  auto* top = new QHBoxLayout;
  top->setSpacing(10);
  auto* top_text = new QVBoxLayout;
  top_text->setSpacing(2);
  title_ = new QLabel(tr("SYSTEM CLEANER"));
  title_->setObjectName(QStringLiteral("cleanerTitle"));
  top_text->addWidget(title_);
  status_ = new QLabel(tr("choose locations and scan"));
  status_->setObjectName(QStringLiteral("cleanerStatus"));
  status_->setWordWrap(true);
  status_->setTextFormat(Qt::PlainText);
  top_text->addWidget(status_);
  progress_ = new QProgressBar;
  progress_->setObjectName(QStringLiteral("cleanerProgress"));
  progress_->setTextVisible(false);
  progress_->setRange(0, 0);
  progress_->setVisible(false);
  top_text->addWidget(progress_);
  top->addLayout(top_text, 1);

  scan_ = new QPushButton(tr("SCAN"));
  scan_->setObjectName(QStringLiteral("cleanerScan"));
  scan_->setCursor(Qt::PointingHandCursor);
  cancel_ = new QPushButton(tr("CANCEL"));
  cancel_->setObjectName(QStringLiteral("cleanerCancel"));
  cancel_->setCursor(Qt::PointingHandCursor);
  cancel_->setEnabled(false);
  review_ = new QPushButton(tr("REVIEW & CLEAN"));
  review_->setObjectName(QStringLiteral("cleanerReview"));
  review_->setCursor(Qt::PointingHandCursor);
  review_->setEnabled(false);
  top->addWidget(scan_, 0, Qt::AlignVCenter);
  top->addWidget(cancel_, 0, Qt::AlignVCenter);
  top->addWidget(review_, 0, Qt::AlignVCenter);
  page->addLayout(top);

  auto* content = new QGridLayout;
  content->setHorizontalSpacing(14);
  content->setVerticalSpacing(14);
  content->setColumnStretch(0, 2);
  content->setColumnStretch(1, 1);
  content->setRowStretch(0, 1);

  results_card_ = MakeCard(tr("FOUND ITEMS"), tr("scan review"), this);
  auto* results_tools = new QHBoxLayout;
  results_tools->setSpacing(8);
  select_all_ = new QCheckBox(tr("select all"));
  select_all_->setObjectName(QStringLiteral("cleanerSelectAll"));
  select_all_->setTristate(true);
  results_tools->addWidget(select_all_);
  results_tools->addStretch(1);
  filter_label_ = new QLabel(tr("filter"));
  filter_label_->setObjectName(QStringLiteral("cleanerFilterLabel"));
  results_tools->addWidget(filter_label_);
  filter_ = new QComboBox;
  filter_->setObjectName(QStringLiteral("cleanerFilter"));
  filter_->addItem(tr("ALL"), -1);
  filter_->addItem(tr("CACHE"),
                   static_cast<int>(CleanerCategory::kApplicationCache));
  filter_->addItem(tr("TRASH"), static_cast<int>(CleanerCategory::kTrash));
  filter_->addItem(tr("DUPES"),
                   static_cast<int>(CleanerCategory::kDuplicateFiles));
  filter_->addItem(tr("OLD FILES"),
                   static_cast<int>(CleanerCategory::kOldFiles));
  filter_->addItem(tr("OLD FOLDERS"),
                   static_cast<int>(CleanerCategory::kOldFolders));
  results_tools->addWidget(filter_);
  results_card_.body->addLayout(results_tools);

  results_table_ = new QTableView;
  results_table_->setObjectName(QStringLiteral("cleanerTable"));
  table_model_ = new TableModel(this);
  results_table_->setModel(table_model_);
  results_table_->setShowGrid(false);
  results_table_->verticalHeader()->setVisible(false);
  results_table_->setAlternatingRowColors(true);
  results_table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  results_table_->setSelectionBehavior(QAbstractItemView::SelectRows);
  results_table_->setSortingEnabled(false);
  results_table_->horizontalHeader()->setSectionResizeMode(
      0, QHeaderView::ResizeToContents);
  results_table_->horizontalHeader()->setSectionResizeMode(
      1, QHeaderView::Stretch);
  results_table_->horizontalHeader()->setSectionResizeMode(
      2, QHeaderView::ResizeToContents);
  results_table_->horizontalHeader()->setSectionResizeMode(
      3, QHeaderView::ResizeToContents);
  results_table_->setMinimumHeight(220);
  results_card_.body->addWidget(results_table_, 1);
  content->addWidget(results_card_.widget, 0, 0);

  auto* right = new QWidget(this);
  right->setObjectName(QStringLiteral("cleanerConfigColumn"));
  auto* right_layout = new QVBoxLayout(right);
  right_layout->setContentsMargins(0, 0, 0, 0);
  right_layout->setSpacing(14);

  locations_card_ =
      MakeCard(tr("USER LOCATIONS"), tr("user-only locations"), this);
  locations_card_.body->setSpacing(8);
  cache_check_ = new QCheckBox(tr("Application caches"));
  cache_check_->setObjectName(QStringLiteral("cleanerCacheCheck"));
  cache_check_->setChecked(true);
  trash_check_ = new QCheckBox(tr("Trash"));
  trash_check_->setObjectName(QStringLiteral("cleanerTrashCheck"));
  trash_check_->setChecked(true);
  locations_card_.body->addWidget(cache_check_);
  locations_card_.body->addWidget(trash_check_);
  right_layout->addWidget(locations_card_.widget);

  custom_card_ =
      MakeCard(tr("CUSTOM FOLDER"), tr("explicit folder scan"), this);
  custom_card_.body->setSpacing(8);
  custom_check_ = new QCheckBox(tr("Scan custom folder"));
  custom_check_->setObjectName(QStringLiteral("cleanerCustomCheck"));
  custom_check_->setChecked(false);
  custom_card_.body->addWidget(custom_check_);

  auto* path_row = new QHBoxLayout;
  path_row->setSpacing(8);
  path_label_ = new QLabel(tr("path"));
  path_label_->setObjectName(QStringLiteral("cleanerPathLabel"));
  path_edit_ = new QLineEdit;
  path_edit_->setObjectName(QStringLiteral("cleanerCustomPath"));
  path_edit_->setPlaceholderText(tr("folder to scan"));
  path_completion_model_ = new QStringListModel(this);
  path_completer_ = new QCompleter(path_completion_model_, this);
  path_completer_->setCaseSensitivity(Qt::CaseInsensitive);
  path_completer_->setCompletionMode(QCompleter::PopupCompletion);
  path_edit_->setCompleter(path_completer_);
  path_completion_timer_ = new QTimer(this);
  path_completion_timer_->setSingleShot(true);
  path_completion_timer_->setInterval(120);
  path_row->addWidget(path_label_);
  path_row->addWidget(path_edit_, 1);
  custom_card_.body->addLayout(path_row);

  auto* mode_row = new QHBoxLayout;
  mode_row->setSpacing(8);
  mode_label_ = new QLabel(tr("mode"));
  mode_label_->setObjectName(QStringLiteral("cleanerModeLabel"));
  mode_ = new QComboBox;
  mode_->setObjectName(QStringLiteral("cleanerMode"));
  mode_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  mode_->addItem(tr("DUPLICATES"),
                 static_cast<int>(CleanerCustomMode::kDuplicates));
  mode_->addItem(tr("OLD FILES"),
                 static_cast<int>(CleanerCustomMode::kOldFiles));
  mode_->addItem(tr("OLD FOLDERS"),
                 static_cast<int>(CleanerCustomMode::kOldFolders));
  mode_row->addWidget(mode_label_);
  mode_row->addWidget(mode_, 1);
  custom_card_.body->addLayout(mode_row);

  auto* age_row = new QHBoxLayout;
  age_row->setSpacing(8);
  older_label_ = new QLabel(tr("older than"));
  older_label_->setObjectName(QStringLiteral("cleanerOlderLabel"));
  age_spin_ = new QSpinBox;
  age_spin_->setObjectName(QStringLiteral("cleanerAgeDays"));
  age_spin_->setRange(1, 36500);
  age_spin_->setValue(90);
  days_label_ = new QLabel(tr("days"));
  days_label_->setObjectName(QStringLiteral("cleanerDaysLabel"));
  age_row->addWidget(older_label_);
  age_row->addWidget(age_spin_);
  age_row->addWidget(days_label_);
  age_row->addStretch(1);
  custom_card_.body->addLayout(age_row);
  right_layout->addWidget(custom_card_.widget);
  right_layout->addStretch(1);
  content->addWidget(right, 0, 1);
  page->addLayout(content, 1);

  connect(scan_, &QPushButton::clicked, this, &CleanerPage::StartScan);
  connect(cancel_, &QPushButton::clicked, this, [this] {
    if (!working_) {
      return;
    }
    worker_cancel_.store(true);
    cancel_->setEnabled(false);
  });
  connect(review_, &QPushButton::clicked, this, &CleanerPage::OpenReviewDialog);
  connect(filter_, &QComboBox::currentIndexChanged, this,
          [this](int) { ApplyFilter(); });
  connect(select_all_, &QCheckBox::checkStateChanged, this,
          [this](Qt::CheckState) {
            if (updating_selection_ || !has_scan_) {
              return;
            }
            SetAllSelected(!AllSelected());
          });
  connect(custom_check_, &QCheckBox::toggled, this,
          [this](bool) { UpdateControlState(); });
  connect(mode_, &QComboBox::currentIndexChanged, this,
          [this](int) { UpdateControlState(); });
  connect(path_edit_, &QLineEdit::textEdited, this,
          [this](const QString&) { path_completion_timer_->start(); });
  connect(path_completion_timer_, &QTimer::timeout, this,
          &CleanerPage::UpdatePathCompletions);
  elapsed_timer_ = new QTimer(this);
  elapsed_timer_->setInterval(1000);
  connect(elapsed_timer_, &QTimer::timeout, this,
          &CleanerPage::RefreshProgressStatus);

  SyncSelectAllCheckBox();
  UpdateControlState();
  RenderStatus();
}

CleanerScanOptions CleanerPage::CurrentOptions() const {
  CleanerScanOptions options;
  options.include_app_cache = cache_check_->isChecked();
  options.include_trash = trash_check_->isChecked();
  if (custom_check_->isChecked()) {
    options.custom_root = path_edit_->text().trimmed().toStdString();
    options.custom_mode =
        static_cast<CleanerCustomMode>(mode_->currentData().toInt());
    options.old_age_days = age_spin_->value();
  }
  return options;
}

void CleanerPage::StartScan() {
  if (working_) {
    return;
  }
  const bool kCustom = custom_check_->isChecked();
  if (!cache_check_->isChecked() && !trash_check_->isChecked() && !kCustom) {
    status_->setText(tr("choose at least one location"));
    return;
  }
  if (kCustom && path_edit_->text().trimmed().isEmpty()) {
    status_->setText(tr("enter a folder path"));
    return;
  }

  worker_cancel_.store(false);
  working_ = true;
  cleaning_ = false;
  last_progress_ = {};
  last_progress_.phase = CleanerPhase::kScanning;
  has_scan_ = false;
  last_scan_ = {};
  selected_.clear();
  table_model_->Reset();
  has_cleanup_summary_ = false;
  last_cleanup_ = {};
  StartWorkIndicators();
  SyncSelectAllCheckBox();
  UpdateControlState();
  RenderStatus();

  const CleanerScanOptions kOptions = CurrentOptions();
  QThread* thread = QThread::create([this, kOptions] {
    const CleanerScanResult kResult = CleanerService::Scan(
        kOptions, &worker_cancel_, [this](const CleanerProgress& progress) {
          QMetaObject::invokeMethod(
              this, [this, progress] { OnProgress(progress); },
              Qt::QueuedConnection);
        });
    QMetaObject::invokeMethod(
        this, [this, kResult] { FinishScan(kResult); }, Qt::QueuedConnection);
  });
  thread->setParent(this);
  worker_thread_ = thread;
  connect(thread, &QThread::finished, this, [this, thread] {
    if (worker_thread_ == thread) {
      worker_thread_ = nullptr;
    }
    thread->deleteLater();
  });
  thread->start();
}

void CleanerPage::FinishScan(const CleanerScanResult& result) {
  working_ = false;
  cleaning_ = false;
  StopWorkIndicators();
  last_scan_ = result;
  has_scan_ = true;
  selected_.assign(last_scan_.items.size(), true);
  RenderTable();
  SyncSelectAllCheckBox();
  UpdateControlState();
  RenderStatus();
}

void CleanerPage::StartCleanup(
    const std::vector<CleanerSelection>& selections) {
  if (working_ || !has_scan_ || selections.empty()) {
    return;
  }
  worker_cancel_.store(false);
  working_ = true;
  cleaning_ = true;
  last_progress_ = {};
  last_progress_.phase = CleanerPhase::kCleaning;
  StartWorkIndicators();
  UpdateControlState();
  RenderStatus();

  const CleanerScanResult kScan = last_scan_;
  QThread* thread = QThread::create([this, kScan, selections] {
    const CleanerCleanupResult kResult = CleanerService::Cleanup(
        kScan, selections, &worker_cancel_,
        [this](const CleanerProgress& progress) {
          QMetaObject::invokeMethod(
              this, [this, progress] { OnProgress(progress); },
              Qt::QueuedConnection);
        });
    QMetaObject::invokeMethod(
        this, [this, kResult] { FinishCleanup(kResult); },
        Qt::QueuedConnection);
  });
  thread->setParent(this);
  worker_thread_ = thread;
  connect(thread, &QThread::finished, this, [this, thread] {
    if (worker_thread_ == thread) {
      worker_thread_ = nullptr;
    }
    thread->deleteLater();
  });
  thread->start();
}

void CleanerPage::FinishCleanup(const CleanerCleanupResult& result) {
  working_ = false;
  cleaning_ = false;
  StopWorkIndicators();
  selected_.clear();
  last_scan_ = {};
  has_scan_ = false;
  table_model_->Reset();
  last_cleanup_ = result;
  has_cleanup_summary_ = true;
  SyncSelectAllCheckBox();
  UpdateControlState();
  RenderStatus();

  bool has_problem = false;
  for (const CleanerItemResult& item : result.items) {
    for (const CleanerTargetOutcome& target : item.targets) {
      if (target.outcome != CleanerOutcome::kDeleted) {
        has_problem = true;
      }
    }
  }
  if (has_problem) {
    ShowCleanupReport(result);
  }
}

QString CleanerPage::CategoryLabel(CleanerCategory category) {
  switch (category) {
    case CleanerCategory::kApplicationCache:
      return tr("CACHE");
    case CleanerCategory::kTrash:
      return tr("TRASH");
    case CleanerCategory::kDuplicateFiles:
      return tr("DUPES");
    case CleanerCategory::kOldFiles:
      return tr("OLD FILES");
    case CleanerCategory::kOldFolders:
      return tr("OLD FOLDERS");
  }
  return {};
}

QString CleanerPage::DetailText(const CleanerItem& item) {
  switch (item.category) {
    case CleanerCategory::kApplicationCache:
      if (item.targets.size() == 1 && item.targets[0].directory) {
        return tr("dir · %1 files").arg(CountText(item.file_count));
      }
      return tr("file");
    case CleanerCategory::kTrash:
      if (item.missing_trash_info) {
        return tr("missing trash info");
      }
      if (item.targets.size() == 1 && item.targets[0].directory) {
        return tr("%1 files").arg(CountText(item.file_count));
      }
      return tr("entry");
    case CleanerCategory::kDuplicateFiles:
      return tr("%1 copies").arg(CountText(item.copy_count));
    case CleanerCategory::kOldFiles:
      return tr("%1 days").arg(item.age_days);
    case CleanerCategory::kOldFolders:
      return tr("%1 files").arg(CountText(item.file_count));
  }
  return {};
}

QString CleanerPage::OutcomeLabel(CleanerOutcome outcome) {
  switch (outcome) {
    case CleanerOutcome::kDeleted:
      return tr("DELETED");
    case CleanerOutcome::kPartial:
      return tr("PARTIAL");
    case CleanerOutcome::kSkipped:
      return tr("SKIPPED");
    case CleanerOutcome::kFailed:
      return tr("FAILED");
  }
  return {};
}

bool CleanerPage::AnySelected() const {
  return std::ranges::any_of(selected_, [](bool value) { return value; });
}

bool CleanerPage::AllSelected() const {
  return !selected_.empty() &&
         std::ranges::all_of(selected_, [](bool value) { return value; });
}

std::vector<int> CleanerPage::SelectedIndices() const {
  std::vector<int> indices;
  for (std::size_t i = 0; i < selected_.size(); ++i) {
    if (selected_[i]) {
      indices.push_back(static_cast<int>(i));
    }
  }
  return indices;
}

void CleanerPage::RenderTable() {
  updating_selection_ = true;
  table_model_->Reset();
  updating_selection_ = false;
  ApplyFilter();
}

void CleanerPage::RenderStatus() {
  if (status_ == nullptr) {
    return;
  }
  if (working_) {
    status_->setText(ProgressStatusText());
    return;
  }
  if (has_scan_) {
    status_->setText(ScanStatusText());
    return;
  }
  if (has_cleanup_summary_) {
    status_->setText(CleanupStatusText());
    return;
  }
  status_->setText(tr("choose locations and scan"));
}

void CleanerPage::OnProgress(const CleanerProgress& progress) {
  if (!working_) {
    return;
  }
  const CleanerPhase kExpected =
      cleaning_ ? CleanerPhase::kCleaning : CleanerPhase::kScanning;
  if (progress.phase != kExpected) {
    return;
  }
  last_progress_ = progress;
  if (cleaning_) {
    const auto kIntMax =
        static_cast<std::uint64_t>(std::numeric_limits<int>::max());
    const int kMax = progress.total > kIntMax
                         ? std::numeric_limits<int>::max()
                         : static_cast<int>(progress.total);
    const std::uint64_t kDone = std::min(progress.completed, progress.total);
    const int kValue = static_cast<int>(std::min(kDone, kIntMax));
    progress_->setRange(0, kMax);
    progress_->setValue(kValue);
  } else {
    progress_->setRange(0, 0);
  }
  RefreshProgressStatus();
}

void CleanerPage::RefreshProgressStatus() {
  if (status_ == nullptr || !working_) {
    return;
  }
  status_->setText(ProgressStatusText());
}

void CleanerPage::StartWorkIndicators() {
  elapsed_.start();
  if (elapsed_timer_ != nullptr) {
    elapsed_timer_->start();
  }
  if (progress_ != nullptr) {
    progress_->setRange(0, 0);
    progress_->setValue(0);
    progress_->setVisible(true);
  }
}

void CleanerPage::StopWorkIndicators() {
  if (elapsed_timer_ != nullptr) {
    elapsed_timer_->stop();
  }
  if (progress_ != nullptr) {
    progress_->setVisible(false);
  }
}

QString CleanerPage::ProgressStatusText() const {
  QStringList parts;
  if (cleaning_) {
    parts << tr("cleaning…");
    if (last_progress_.total > 0) {
      parts << tr("%1/%2 targets")
                   .arg(CountText(last_progress_.completed),
                        CountText(last_progress_.total));
    }
  } else {
    parts << tr("scanning…");
    parts << tr("%1 entries").arg(CountText(last_progress_.completed));
  }
  const qint64 kElapsedSeconds =
      elapsed_.isValid() ? elapsed_.elapsed() / 1000 : 0;
  parts << tr("elapsed %1s").arg(QString::number(kElapsedSeconds));
  if (!last_progress_.current_path.empty()) {
    parts << ElideText(QString::fromStdString(last_progress_.current_path), 80);
  }
  return parts.join(QStringLiteral(" · "));
}

QString CleanerPage::ScanStatusText() const {
  QStringList parts;
  if (last_scan_.cancelled) {
    parts << tr("scan cancelled");
  }
  std::uint64_t total_bytes = 0;
  std::uint64_t selected_bytes = 0;
  int selected_count = 0;
  for (std::size_t i = 0; i < last_scan_.items.size(); ++i) {
    total_bytes += last_scan_.items[i].reclaimable_bytes;
    if (i < selected_.size() && selected_[i]) {
      ++selected_count;
      selected_bytes += last_scan_.items[i].reclaimable_bytes;
    }
  }
  parts << tr("%1 items").arg(CountText(last_scan_.items.size()));
  parts << tr("%1 found").arg(HumanBytes(total_bytes));
  parts << tr("%1 skipped").arg(CountText(last_scan_.skipped));
  if (selected_count == 0) {
    parts << tr("none selected");
  } else {
    parts << tr("%1 selected (%2)")
                 .arg(QString::number(selected_count),
                      HumanBytes(selected_bytes));
  }
  QString text = parts.join(QStringLiteral(" · "));
  constexpr qsizetype kMaxShownWarnings = 3;
  constexpr qsizetype kMaxWarningChars = 120;
  const auto kStoredWarnings =
      static_cast<qsizetype>(last_scan_.warnings.size());
  const qsizetype kShownWarnings = std::min(kStoredWarnings, kMaxShownWarnings);
  if (kShownWarnings > 0) {
    QStringList warnings;
    for (qsizetype i = 0; i < kShownWarnings; ++i) {
      warnings << ElideText(
          QString::fromStdString(
              last_scan_.warnings[static_cast<std::size_t>(i)]),
          kMaxWarningChars);
    }
    text += QStringLiteral("\n") +
            tr("warnings: %1").arg(warnings.join(QStringLiteral("; ")));
  }
  const std::uint64_t kHiddenWarnings =
      last_scan_.omitted_warnings +
      static_cast<std::uint64_t>(kStoredWarnings - kShownWarnings);
  if (kHiddenWarnings > 0) {
    if (kShownWarnings > 0) {
      text += QStringLiteral(" ");
    } else {
      text += QStringLiteral("\n");
    }
    text += tr("+%1 more warnings").arg(CountText(kHiddenWarnings));
  }
  return text;
}

QString CleanerPage::CleanupStatusText() const {
  QStringList parts;
  if (last_cleanup_.cancelled) {
    parts << tr("cleanup cancelled");
  }
  parts << tr("freed %1").arg(HumanBytes(last_cleanup_.freed_bytes));
  parts << tr("%1 deleted").arg(CountText(last_cleanup_.deleted_targets));
  parts << tr("%1 partial").arg(CountText(last_cleanup_.partial_targets));
  parts << tr("%1 skipped").arg(CountText(last_cleanup_.skipped_targets));
  parts << tr("%1 failed").arg(CountText(last_cleanup_.failed_targets));
  QString text = parts.join(QStringLiteral(" · "));
  if (!last_cleanup_.log_warning.empty()) {
    text += QStringLiteral("\n") +
            tr("log warning: %1")
                .arg(QString::fromStdString(last_cleanup_.log_warning));
  }
  return text;
}

void CleanerPage::ApplyFilter() {
  if (filter_ == nullptr || results_table_ == nullptr) {
    return;
  }
  const int kFilter =
      filter_->currentData().isValid() ? filter_->currentData().toInt() : -1;
  const int kRows = table_model_->rowCount(QModelIndex());
  for (int row = 0; row < kRows; ++row) {
    bool show = true;
    if (kFilter >= 0) {
      const auto kIndex = static_cast<std::size_t>(row);
      show = kIndex < last_scan_.items.size() &&
             static_cast<int>(last_scan_.items[kIndex].category) == kFilter;
    }
    results_table_->setRowHidden(row, !show);
  }
}

void CleanerPage::SyncSelectAllCheckBox() {
  if (select_all_ == nullptr) {
    return;
  }
  updating_selection_ = true;
  if (selected_.empty() || !AnySelected()) {
    select_all_->setCheckState(Qt::Unchecked);
  } else if (AllSelected()) {
    select_all_->setCheckState(Qt::Checked);
  } else {
    select_all_->setCheckState(Qt::PartiallyChecked);
  }
  updating_selection_ = false;
}

void CleanerPage::SetAllSelected(bool checked) {
  if (!has_scan_) {
    return;
  }
  selected_.assign(selected_.size(), checked);
  updating_selection_ = true;
  table_model_->RefreshSelection();
  updating_selection_ = false;
  SyncSelectAllCheckBox();
  UpdateControlState();
  RenderStatus();
}

void CleanerPage::UpdateControlState() {
  if (scan_ == nullptr || results_table_ == nullptr) {
    return;
  }
  const bool kCanConfigure = !working_;
  const bool kHasResults = has_scan_ && !working_;
  scan_->setText(has_cleanup_summary_ && !working_ ? tr("SCAN AGAIN")
                                                   : tr("SCAN"));
  scan_->setEnabled(kCanConfigure);
  cancel_->setEnabled(working_);
  review_->setEnabled(kHasResults && AnySelected());
  results_table_->setEnabled(kHasResults);
  filter_->setEnabled(kHasResults);
  select_all_->setEnabled(kHasResults);
  cache_check_->setEnabled(kCanConfigure);
  trash_check_->setEnabled(kCanConfigure);
  custom_check_->setEnabled(kCanConfigure);
  const bool kCustom = kCanConfigure && custom_check_->isChecked();
  path_edit_->setEnabled(kCustom);
  mode_->setEnabled(kCustom);
  const bool kOldMode = mode_->currentData().toInt() !=
                        static_cast<int>(CleanerCustomMode::kDuplicates);
  age_spin_->setEnabled(kCustom && kOldMode);
}

void CleanerPage::UpdatePathCompletions() {
  const QString kText = path_edit_->text();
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
  path_completion_model_->setStringList(candidates);
  path_completer_->setCompletionPrefix(QString());
  path_completer_->setCompletionPrefix(kText);
  if (!candidates.isEmpty()) {
    path_completer_->complete();
  }
}

QString CleanerPage::ReviewTargetDetail(const CleanerItem& item,
                                        const CleanerTarget& target) {
  switch (item.category) {
    case CleanerCategory::kApplicationCache:
      return target.directory
                 ? tr("directory · %1 · %2 files")
                       .arg(HumanBytes(target.bytes), CountText(target.files))
                 : tr("file · %1").arg(HumanBytes(target.bytes));
    case CleanerCategory::kTrash: {
      QStringList parts;
      parts << tr("trash entry · %1").arg(HumanBytes(target.bytes));
      if (target.directory) {
        parts << tr("%1 files").arg(CountText(target.files));
      }
      if (target.companion_path.empty()) {
        parts << tr("missing trash info");
      } else {
        parts << tr("info: %1")
                     .arg(QString::fromStdString(target.companion_path));
      }
      return parts.join(QStringLiteral(" · "));
    }
    case CleanerCategory::kDuplicateFiles:
      return HumanBytes(target.bytes);
    case CleanerCategory::kOldFiles:
      return tr("file · %1").arg(HumanBytes(target.bytes)) +
             QStringLiteral(" · ") + tr("%1 days").arg(item.age_days);
    case CleanerCategory::kOldFolders:
      return tr("directory · %1 · %2 files")
          .arg(HumanBytes(target.bytes), CountText(target.files));
  }
  return {};
}

void CleanerPage::AddReviewDuplicateGroup(
    QVBoxLayout* layout, const CleanerItem& item, int item_index,
    std::uint64_t& target_count, std::uint64_t& reclaimable,
    std::vector<std::pair<int, QButtonGroup*>>& keep_groups) {
  target_count += item.targets.size() - 1;
  reclaimable += item.reclaimable_bytes;
  auto* group_label = new QLabel(
      tr("%1 copies · keep one · %2 reclaimable")
          .arg(CountText(item.copy_count), HumanBytes(item.reclaimable_bytes)),
      layout->parentWidget());
  group_label->setObjectName(QStringLiteral("cleanerReviewGroup"));
  group_label->setTextFormat(Qt::PlainText);
  layout->addWidget(group_label);

  std::vector<const CleanerTarget*> copies;
  copies.reserve(item.targets.size());
  for (const CleanerTarget& target : item.targets) {
    copies.push_back(&target);
  }
  std::ranges::sort(copies,
                    [](const CleanerTarget* left, const CleanerTarget* right) {
                      return left->path < right->path;
                    });
  auto* group = new QButtonGroup(layout->parentWidget());
  group->setExclusive(true);
  for (std::size_t i = 0; i < copies.size(); ++i) {
    const QString kPath = QString::fromStdString(copies[i]->path);
    auto* radio = new QRadioButton(
        QStringLiteral("%1 (%2)").arg(kPath, HumanBytes(copies[i]->bytes)),
        layout->parentWidget());
    radio->setObjectName(QStringLiteral("cleanerKeepRadio"));
    radio->setProperty("itemIndex", item_index);
    radio->setProperty("path", kPath);
    group->addButton(radio);
    layout->addWidget(radio);
    if (i == 0) {
      radio->setChecked(true);
    }
  }
  keep_groups.emplace_back(item_index, group);
}

void CleanerPage::AddReviewTargetRows(QVBoxLayout* layout,
                                      const CleanerItem& item,
                                      std::uint64_t& target_count,
                                      std::uint64_t& reclaimable) {
  for (const CleanerTarget& target : item.targets) {
    ++target_count;
    reclaimable += target.bytes;
    const QString kDetail = ReviewTargetDetail(item, target);
    auto* row_label =
        new QLabel(QStringLiteral("%1\n%2").arg(
                       QString::fromStdString(target.path), kDetail),
                   layout->parentWidget());
    row_label->setObjectName(QStringLiteral("cleanerReviewTarget"));
    row_label->setTextFormat(Qt::PlainText);
    row_label->setWordWrap(true);
    layout->addWidget(row_label);
  }
}

void CleanerPage::AddReviewCategorySection(
    QVBoxLayout* layout, const std::vector<CleanerItem>& items,
    CleanerCategory category, const std::vector<int>& selected,
    std::uint64_t& target_count, std::uint64_t& reclaimable,
    std::vector<std::pair<int, QButtonGroup*>>& keep_groups) {
  bool header_added = false;
  for (const int kIndex : selected) {
    const CleanerItem& item = items[static_cast<std::size_t>(kIndex)];
    if (item.category != category) {
      continue;
    }
    if (!header_added) {
      auto* header =
          new QLabel(CategoryLabel(category), layout->parentWidget());
      header->setObjectName(QStringLiteral("cleanerReviewCategory"));
      layout->addWidget(header);
      header_added = true;
    }
    if (item.category == CleanerCategory::kDuplicateFiles &&
        !item.targets.empty()) {
      AddReviewDuplicateGroup(layout, item, kIndex, target_count, reclaimable,
                              keep_groups);
      continue;
    }
    AddReviewTargetRows(layout, item, target_count, reclaimable);
  }
}

void CleanerPage::AddReviewCategoryContent(
    QVBoxLayout* layout, const std::vector<CleanerItem>& items,
    const std::vector<int>& selected, std::uint64_t& target_count,
    std::uint64_t& reclaimable,
    std::vector<std::pair<int, QButtonGroup*>>& keep_groups) {
  constexpr std::array<CleanerCategory, 5> kCategories = {
      CleanerCategory::kApplicationCache, CleanerCategory::kTrash,
      CleanerCategory::kDuplicateFiles,   CleanerCategory::kOldFiles,
      CleanerCategory::kOldFolders,
  };
  for (const CleanerCategory kCategory : kCategories) {
    AddReviewCategorySection(layout, items, kCategory, selected, target_count,
                             reclaimable, keep_groups);
  }
}

void CleanerPage::AddReviewFooter(
    QVBoxLayout* outer, QDialog* dialog, const std::vector<int>& selected,
    std::uint64_t target_count, std::uint64_t reclaimable,
    const std::vector<std::pair<int, QButtonGroup*>>& keep_groups) {
  auto* footer = new QHBoxLayout;
  footer->setSpacing(8);
  const QString kConfirmText =
      target_count == 1
          ? tr("DELETE 1 TARGET (%1)").arg(HumanBytes(reclaimable))
          : tr("DELETE %1 TARGETS (%2)")
                .arg(CountText(target_count), HumanBytes(reclaimable));
  auto* confirm_btn = new QPushButton(kConfirmText, dialog);
  confirm_btn->setObjectName(QStringLiteral("cleanerReviewConfirm"));
  confirm_btn->setCursor(Qt::PointingHandCursor);
  confirm_btn->setAutoDefault(false);
  confirm_btn->setEnabled(target_count > 0);
  auto* cancel_btn = new QPushButton(tr("CANCEL"), dialog);
  cancel_btn->setObjectName(QStringLiteral("cleanerReviewCancel"));
  cancel_btn->setCursor(Qt::PointingHandCursor);
  cancel_btn->setDefault(true);
  footer->addStretch(1);
  footer->addWidget(confirm_btn);
  footer->addWidget(cancel_btn);
  outer->addLayout(footer);

  connect(cancel_btn, &QPushButton::clicked, dialog, &QDialog::close);
  connect(confirm_btn, &QPushButton::clicked, dialog,
          [this, dialog, selected, keep_groups] {
            std::vector<CleanerSelection> selections;
            if (!BuildReviewSelections(selected, keep_groups, selections)) {
              return;
            }
            dialog->close();
            StartCleanup(selections);
          });
}

bool CleanerPage::BuildReviewSelections(
    const std::vector<int>& selected,
    const std::vector<std::pair<int, QButtonGroup*>>& keep_groups,
    std::vector<CleanerSelection>& selections) const {
  selections.clear();
  selections.reserve(selected.size());
  for (const int kIndex : selected) {
    CleanerSelection selection;
    selection.item_index = kIndex;
    const CleanerItem& item =
        last_scan_.items[static_cast<std::size_t>(kIndex)];
    if (item.category == CleanerCategory::kDuplicateFiles) {
      QButtonGroup* group = nullptr;
      for (const auto& entry : keep_groups) {
        if (entry.first == kIndex) {
          group = entry.second;
          break;
        }
      }
      if (group == nullptr || group->checkedButton() == nullptr) {
        return false;
      }
      selection.keep_path =
          group->checkedButton()->property("path").toString().toStdString();
    }
    selections.push_back(std::move(selection));
  }
  return true;
}

void CleanerPage::OpenReviewDialog() {
  if (!has_scan_ || working_) {
    return;
  }
  const std::vector<int> kSelected = SelectedIndices();
  if (kSelected.empty()) {
    return;
  }

  auto* dialog = new QDialog(this);
  dialog->setObjectName(QStringLiteral("cleanerReview"));
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowModality(Qt::ApplicationModal);
  dialog->setWindowTitle(tr("REVIEW & CLEAN"));
  dialog->resize(720, 520);
  dialog->setMinimumSize(480, 320);

  auto* outer = new QVBoxLayout(dialog);
  auto* scroll = new QScrollArea(dialog);
  scroll->setObjectName(QStringLiteral("cleanerReviewScroll"));
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  auto* content = new QWidget(scroll);
  content->setObjectName(QStringLiteral("cleanerReviewContent"));
  content->setAttribute(Qt::WA_StyledBackground, true);
  auto* list_layout = new QVBoxLayout(content);
  list_layout->setContentsMargins(4, 4, 4, 4);
  list_layout->setSpacing(6);

  std::uint64_t target_count = 0;
  std::uint64_t reclaimable = 0;
  std::vector<std::pair<int, QButtonGroup*>> keep_groups;
  AddReviewCategoryContent(list_layout, last_scan_.items, kSelected,
                           target_count, reclaimable, keep_groups);
  list_layout->addStretch(1);
  scroll->setWidget(content);
  outer->addWidget(scroll, 1);
  AddReviewFooter(outer, dialog, kSelected, target_count, reclaimable,
                  keep_groups);
  dialog->show();
}

void CleanerPage::ShowCleanupReport(const CleanerCleanupResult& result) {
  auto* dialog = new QDialog(this);
  dialog->setObjectName(QStringLiteral("cleanerReport"));
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowModality(Qt::ApplicationModal);
  dialog->setWindowTitle(tr("CLEANUP REPORT"));
  dialog->resize(760, 440);
  dialog->setMinimumSize(480, 260);

  auto* layout = new QVBoxLayout(dialog);
  QString summary = tr("Some targets were not fully deleted.");
  if (!result.log_warning.empty()) {
    summary +=
        QStringLiteral("\n") +
        tr("log warning: %1").arg(QString::fromStdString(result.log_warning));
  }
  auto* summary_label = new QLabel(summary, dialog);
  summary_label->setObjectName(QStringLiteral("cleanerReportSummary"));
  summary_label->setTextFormat(Qt::PlainText);
  summary_label->setWordWrap(true);
  layout->addWidget(summary_label);

  auto* table = new QTableWidget(dialog);
  table->setObjectName(QStringLiteral("cleanerReportTable"));
  table->setColumnCount(4);
  table->setHorizontalHeaderLabels(
      {tr("TARGET"), tr("OUTCOME"), tr("FREED"), tr("REASON")});
  table->verticalHeader()->setVisible(false);
  table->setShowGrid(true);
  table->setAlternatingRowColors(true);
  table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  table->setSelectionBehavior(QAbstractItemView::SelectRows);
  table->setWordWrap(true);
  table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
  table->horizontalHeader()->setSectionResizeMode(
      1, QHeaderView::ResizeToContents);
  table->horizontalHeader()->setSectionResizeMode(
      2, QHeaderView::ResizeToContents);
  table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);

  for (const CleanerItemResult& item : result.items) {
    for (const CleanerTargetOutcome& target : item.targets) {
      if (target.outcome == CleanerOutcome::kDeleted) {
        continue;
      }
      const int kRow = table->rowCount();
      table->insertRow(kRow);
      auto* path = new QTableWidgetItem(QString::fromStdString(target.path));
      path->setToolTip(QString::fromStdString(target.path));
      table->setItem(kRow, 0, path);
      table->setItem(kRow, 1,
                     new QTableWidgetItem(OutcomeLabel(target.outcome)));
      table->setItem(kRow, 2,
                     new QTableWidgetItem(HumanBytes(target.bytes_freed)));
      auto* reason =
          new QTableWidgetItem(QString::fromStdString(target.reason));
      reason->setToolTip(QString::fromStdString(target.reason));
      table->setItem(kRow, 3, reason);
    }
  }
  layout->addWidget(table, 1);

  auto* footer = new QHBoxLayout;
  auto* scan_again_btn = new QPushButton(tr("SCAN AGAIN"), dialog);
  scan_again_btn->setObjectName(QStringLiteral("cleanerReportScanAgain"));
  scan_again_btn->setCursor(Qt::PointingHandCursor);
  auto* close_btn = new QPushButton(tr("CLOSE"), dialog);
  close_btn->setObjectName(QStringLiteral("cleanerReportClose"));
  close_btn->setCursor(Qt::PointingHandCursor);
  footer->addStretch(1);
  footer->addWidget(scan_again_btn);
  footer->addWidget(close_btn);
  layout->addLayout(footer);
  connect(scan_again_btn, &QPushButton::clicked, dialog, [this, dialog] {
    dialog->close();
    StartScan();
  });
  connect(close_btn, &QPushButton::clicked, dialog, &QDialog::close);
  dialog->show();
}

void CleanerPage::Retranslate() {
  title_->setText(tr("SYSTEM CLEANER"));
  cancel_->setText(tr("CANCEL"));
  review_->setText(tr("REVIEW & CLEAN"));
  status_->setTextFormat(Qt::PlainText);

  if (auto* title = results_card_.widget->findChild<QLabel*>(
          QStringLiteral("cardTitle"))) {
    title->setText(tr("FOUND ITEMS").toUpper());
  }
  results_card_.subtitle->setText(tr("scan review").toUpper());
  select_all_->setText(tr("select all"));
  filter_label_->setText(tr("filter"));
  const QVariant kFilterData = filter_->currentData();
  {
    const QSignalBlocker kBlocker(filter_);
    filter_->clear();
    filter_->addItem(tr("ALL"), -1);
    filter_->addItem(tr("CACHE"),
                     static_cast<int>(CleanerCategory::kApplicationCache));
    filter_->addItem(tr("TRASH"), static_cast<int>(CleanerCategory::kTrash));
    filter_->addItem(tr("DUPES"),
                     static_cast<int>(CleanerCategory::kDuplicateFiles));
    filter_->addItem(tr("OLD FILES"),
                     static_cast<int>(CleanerCategory::kOldFiles));
    filter_->addItem(tr("OLD FOLDERS"),
                     static_cast<int>(CleanerCategory::kOldFolders));
    const int kIndex =
        kFilterData.isValid() ? filter_->findData(kFilterData) : 0;
    filter_->setCurrentIndex(kIndex >= 0 ? kIndex : 0);
  }
  table_model_->RefreshHeaders();

  if (auto* title = locations_card_.widget->findChild<QLabel*>(
          QStringLiteral("cardTitle"))) {
    title->setText(tr("USER LOCATIONS").toUpper());
  }
  locations_card_.subtitle->setText(tr("user-only locations").toUpper());
  cache_check_->setText(tr("Application caches"));
  trash_check_->setText(tr("Trash"));

  if (auto* title = custom_card_.widget->findChild<QLabel*>(
          QStringLiteral("cardTitle"))) {
    title->setText(tr("CUSTOM FOLDER").toUpper());
  }
  custom_card_.subtitle->setText(tr("explicit folder scan").toUpper());
  custom_check_->setText(tr("Scan custom folder"));
  path_label_->setText(tr("path"));
  path_edit_->setPlaceholderText(tr("folder to scan"));
  mode_label_->setText(tr("mode"));
  const QVariant kModeData = mode_->currentData();
  {
    const QSignalBlocker kBlocker(mode_);
    mode_->clear();
    mode_->addItem(tr("DUPLICATES"),
                   static_cast<int>(CleanerCustomMode::kDuplicates));
    mode_->addItem(tr("OLD FILES"),
                   static_cast<int>(CleanerCustomMode::kOldFiles));
    mode_->addItem(tr("OLD FOLDERS"),
                   static_cast<int>(CleanerCustomMode::kOldFolders));
    const int kIndex = kModeData.isValid() ? mode_->findData(kModeData) : 0;
    mode_->setCurrentIndex(kIndex >= 0 ? kIndex : 0);
  }
  older_label_->setText(tr("older than"));
  days_label_->setText(tr("days"));

  if (has_scan_) {
    RenderTable();
  } else {
    table_model_->Reset();
  }
  SyncSelectAllCheckBox();
  UpdateControlState();
  RenderStatus();
}

}  // namespace tauriel