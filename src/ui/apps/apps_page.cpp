#include "tauriel/ui/apps/apps_page.hpp"

#include <unistd.h>

#include <QAbstractButton>
#include <QBrush>
#include <QCheckBox>
#include <QColor>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QProcessEnvironment>
#include <QProgressBar>
#include <QPushButton>
#include <QStandardPaths>
#include <QStringList>
#include <QTextCursor>
#include <QTimer>
#include <QVBoxLayout>
#include <csignal>
#include <utility>
#include <vector>

#include "tauriel/applications/package_manager.hpp"
#include "tauriel/ui/widgets/card.hpp"

namespace tauriel {

namespace {

// Shown, not exec'd: the caller reloads straight after, and a modal that
// blocks until dismissed would wedge any scripted click on the error path.
void ShowError(QWidget* parent, const std::string& message,
               const QString& object_name) {
  auto* box = new QMessageBox(
      QMessageBox::Warning,
      QCoreApplication::translate("tauriel::AppsPage", "ERROR"),
      QString::fromUtf8(message.data(), static_cast<qsizetype>(message.size())),
      QMessageBox::Ok, parent);
  box->setObjectName(object_name);
  box->setAttribute(Qt::WA_DeleteOnClose);
  box->setWindowModality(Qt::ApplicationModal);
  // No icon: the amber Warning glyph would break the EB palette.
  box->setIcon(QMessageBox::NoIcon);
  box->show();
}

QColor HeavyProcessColor() { return {QStringLiteral("#e57474")}; }

QTableWidgetItem* ProcessItem(const QString& text, bool heavy) {
  auto* item = new QTableWidgetItem(text);
  if (heavy) {
    item->setForeground(QBrush(HeavyProcessColor()));
  }
  return item;
}

// Snapshot index stored on a row's first item so sorting cannot associate
// a clicked visual row with a different record.
QStringList ArgsToQStringList(const std::vector<std::string>& args) {
  QStringList list;
  for (const std::string& arg : args) {
    list.append(QString::fromStdString(arg));
  }
  return list;
}

int RowSnapshotIndex(const QTableWidget* table, int row) {
  if (table == nullptr || row < 0) {
    return -1;
  }
  const QTableWidgetItem* item = table->item(row, 0);
  if (item == nullptr || !item->data(Qt::UserRole).isValid()) {
    return -1;
  }
  return item->data(Qt::UserRole).toInt();
}

QString LastOutputLine(const QString& text) {
  const QStringList kLines =
      text.trimmed().split(QLatin1Char('\n'), Qt::SkipEmptyParts);
  for (qsizetype i = kLines.size(); i > 0; --i) {
    const QString kLine = kLines.at(i - 1).trimmed();
    if (!kLine.isEmpty()) {
      return kLine;
    }
  }
  return {};
}

// User-writable metadata cache for refreshes that must not touch root-owned
// package-manager state. Root apt keeps the system lists.
std::string UpdateCacheDirForTool(std::string_view tool) {
  if (tool != "apt" && tool != "zypper" && tool != "apk") {
    return {};
  }
  if (tool == "apt" && geteuid() == 0) {
    return {};
  }
  QString base =
      QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
  if (base.isEmpty()) {
    base =
        QDir::tempPath() + QStringLiteral("/tauriel-updates-%1").arg(getuid());
  }
  return (base + QStringLiteral("/updates/") +
          QString::fromLatin1(tool.data(), static_cast<qsizetype>(tool.size())))
      .toStdString();
}

void PrepareUpdateCache(std::string_view tool, const std::string& cache_dir) {
  if (cache_dir.empty()) {
    return;
  }
  const QString kDir = QString::fromStdString(cache_dir);
  QDir dir;
  if (tool == "apk") {
    // apk version opens indexes read-only and reuses an existing cached
    // index without a freshness check; clear our private cache so each
    // check fetches fresh metadata like the other backends.
    QDir(kDir).removeRecursively();
    dir.mkpath(kDir);
  } else if (tool == "apt") {
    dir.mkpath(kDir + QStringLiteral("/lists"));
    dir.mkpath(kDir + QStringLiteral("/cache"));
  } else {
    dir.mkpath(kDir);
  }
}

}  // namespace

AppsPage::AppsPage(QWidget* parent) : QWidget(parent) { Build(); }

void AppsPage::Build() {
  setObjectName(QStringLiteral("appsPage"));
  auto* row = new QGridLayout(this);
  row->setContentsMargins(0, 0, 0, 0);
  row->setHorizontalSpacing(14);
  row->setVerticalSpacing(14);
  row->setColumnStretch(0, 1);
  row->setColumnStretch(1, 1);

  auto packages = MakeCard(tr("Installed Packages"), "…", this);
  pkg_sub_ = packages.subtitle;
  update_button_ = new QPushButton;
  update_button_->setObjectName("updateAvailable");
  packages.body->addWidget(update_button_);
  connect(update_button_, &QPushButton::clicked, this, [this](bool) {
    switch (update_state_) {
      case UpdateState::kIdle:
      case UpdateState::kNoUpdates:
      case UpdateState::kFailed:
        if (!update_process_active_) {
          StartUpdateCheck(true);
        }
        ShowUpdateDialog();
        break;
      case UpdateState::kChecking:
      case UpdateState::kAvailable:
      case UpdateState::kUpdating:
        ShowUpdateDialog();
        break;
    }
  });
  pkg_filter_ = new QLineEdit;
  pkg_filter_->setObjectName("pkgFilter");
  pkg_filter_->setPlaceholderText(tr("FILTER PACKAGES…"));
  packages.body->addWidget(pkg_filter_);

  pkg_table_ = new QTableWidget;
  pkg_table_->setObjectName("pkgTable");
  pkg_table_->setColumnCount(2);
  pkg_table_->setShowGrid(false);
  pkg_table_->setHorizontalHeaderLabels({
      tr("NAME"),
      tr("VERSION"),
  });
  pkg_table_->verticalHeader()->setVisible(false);
  pkg_table_->setAlternatingRowColors(true);
  pkg_table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  pkg_table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
  pkg_table_->horizontalHeader()->setSectionResizeMode(
      1, QHeaderView::ResizeToContents);
  pkg_table_->setMinimumHeight(320);
  packages.body->addWidget(pkg_table_, 1);
  row->addWidget(packages.widget, 0, 0);

  packages_ = PackageManager::GetInstalledPackages();
  FillPackageTable(QString());
  UpdatePackagesCard();
  UpdateUpdateButton();
  connect(pkg_filter_, &QLineEdit::textChanged, this,
          [this](const QString& text) { FillPackageTable(text); });
  connect(pkg_table_, &QTableWidget::cellDoubleClicked, this,
          [this](int pkg_row, int) { ShowPackageDetail(pkg_row); });

  auto processes = MakeCard(tr("Running Processes"), tr("live"), this);
  proc_table_ = new QTableWidget;
  proc_table_->setObjectName("procTable");
  proc_table_->setColumnCount(5);
  proc_table_->setShowGrid(false);
  proc_table_->setHorizontalHeaderLabels({
      tr("PID"),
      tr("USER"),
      QStringLiteral("CPU%"),
      QStringLiteral("MEM%"),
      tr("NAME"),
  });
  proc_table_->verticalHeader()->setVisible(false);
  proc_table_->setAlternatingRowColors(true);
  proc_table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  for (int column = 0; column < 4; ++column) {
    proc_table_->horizontalHeader()->setSectionResizeMode(
        column, QHeaderView::ResizeToContents);
  }
  proc_table_->horizontalHeader()->setSectionResizeMode(4,
                                                        QHeaderView::Stretch);
  proc_table_->setMinimumHeight(320);
  processes.body->addWidget(proc_table_, 1);
  row->addWidget(processes.widget, 0, 1);

  // No prime call here: the constructor's Refresh() right after the
  // layout is built is the first sample, so the first painted frame is
  // the all-zero baseline instead of a delta over a few milliseconds.

  connect(proc_table_, &QTableWidget::cellDoubleClicked, this,
          [this](int proc_row, int) { ShowProcessDetail(proc_row); });

  startup_apps_ = StartupManager::GetStartupApps();
  auto startup = MakeCard(tr("Startup Apps"), QStringLiteral("…"), this);
  startup_sub_ = startup.subtitle;
  startup_table_ = new QTableWidget;
  startup_table_->setObjectName("startupTable");
  startup_table_->setColumnCount(4);
  startup_table_->setShowGrid(false);
  startup_table_->setHorizontalHeaderLabels({
      tr("NAME"),
      tr("COMMAND"),
      tr("ENABLED"),
      QStringLiteral(""),
  });
  startup_table_->verticalHeader()->setVisible(false);
  startup_table_->setAlternatingRowColors(true);
  startup_table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  startup_table_->horizontalHeader()->setSectionResizeMode(
      0, QHeaderView::Stretch);
  startup_table_->horizontalHeader()->setSectionResizeMode(
      1, QHeaderView::Stretch);
  startup_table_->horizontalHeader()->setSectionResizeMode(
      2, QHeaderView::ResizeToContents);
  // Fixed, not ResizeToContents: that column grows in deferred steps while
  // the button hints settle, and Qt never reflows an already-placed cell
  // widget, so the container keeps a narrower rect and DELETE renders as
  // "ELET". 120 fits EDIT(45) + gap(6) + DELETE(58) with slack; the probe
  // fails if any font pushes a button past its cell.
  startup_table_->horizontalHeader()->setSectionResizeMode(3,
                                                           QHeaderView::Fixed);
  startup_table_->setColumnWidth(3, 120);
  startup_table_->setMinimumHeight(160);
  startup.body->addWidget(startup_table_, 1);
  row->addWidget(startup.widget, 1, 0, 1, 2);
  FillStartupTable();
}

void AppsPage::ShowProcessDetail(int row) {
  const int kIndex = RowSnapshotIndex(proc_table_, row);
  if (kIndex < 0 ||
      static_cast<std::size_t>(kIndex) >= last_processes_.size()) {
    return;
  }
  const tauriel::ProcessInfo kInfo =
      last_processes_[static_cast<std::size_t>(kIndex)];
  tauriel::ProcessDetail detail = ProcessMonitor::GetProcessDetail(kInfo.pid);
  if (detail.exists && detail.start_time != kInfo.start_time) {
    // The pid now belongs to a different process instance: the row's
    // process is gone.
    detail = {};
  }
  const std::vector<tauriel::ProcessChild> kChildren =
      detail.exists ? ProcessMonitor::GetChildren(kInfo.pid)
                    : std::vector<tauriel::ProcessChild>{};

  auto* dialog = new QDialog(this);
  dialog->setObjectName(QStringLiteral("procDetail"));
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowModality(Qt::ApplicationModal);
  dialog->resize(640, 500);
  dialog->setMinimumSize(480, 320);

  auto* main_layout = new QVBoxLayout(dialog);

  auto* table = new QTableWidget(dialog);
  table->setObjectName(QStringLiteral("procDetailTable"));
  table->setColumnCount(2);
  table->setHorizontalHeaderLabels({
      tr("FIELD"),
      tr("VALUE"),
  });
  table->setShowGrid(true);
  table->verticalHeader()->setVisible(false);
  table->setAlternatingRowColors(true);
  table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  table->setWordWrap(true);
  // Values wrap, so a horizontal bar would only ever be range-0 (phantom).
  table->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  table->horizontalHeader()->setSectionResizeMode(
      0, QHeaderView::ResizeToContents);
  table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);

  auto add_row = [table](const QString& key, const QString& value) {
    const int kRow = table->rowCount();
    table->insertRow(kRow);
    table->setItem(kRow, 0, new QTableWidgetItem(key));
    table->setItem(kRow, 1, new QTableWidgetItem(value));
  };

  add_row(tr("NAME"), QString::fromStdString(kInfo.name));
  add_row(tr("PID"), QString::number(kInfo.pid));
  add_row(tr("PPID"), QString::number(kInfo.ppid));
  add_row(tr("USER"), QString::fromStdString(kInfo.user));
  QString state_value;
  if (!detail.exists) {
    state_value = tr("(gone)");
  } else if (detail.state.empty()) {
    state_value = tr("(unreadable)");
  } else {
    state_value = QString::fromStdString(detail.state);
  }
  add_row(tr("STATE"), state_value);
  add_row(QStringLiteral("CPU%"), QString::number(kInfo.cpu_percent, 'f', 1));
  add_row(QStringLiteral("MEM%"), QString::number(kInfo.mem_percent, 'f', 1));
  QString rss_value;
  QString vsz_value;
  if (!detail.exists) {
    rss_value = tr("(gone)");
    vsz_value = tr("(gone)");
  } else if (!detail.status_readable) {
    rss_value = tr("(unreadable)");
    vsz_value = tr("(unreadable)");
  } else {
    rss_value =
        QString::fromStdString(std::to_string(detail.vm_rss_kb) + " kB");
    vsz_value =
        QString::fromStdString(std::to_string(detail.vm_size_kb) + " kB");
  }
  add_row(QStringLiteral("RSS"), rss_value);
  add_row(QStringLiteral("VSZ"), vsz_value);
  QString cmd_value;
  if (!detail.exists) {
    cmd_value = tr("(gone)");
  } else if (!detail.cmdline_readable) {
    cmd_value = tr("(unreadable)");
  } else if (detail.cmdline.empty()) {
    cmd_value = QStringLiteral("[%1]").arg(QString::fromStdString(kInfo.name));
  } else {
    cmd_value = QString::fromStdString(detail.cmdline);
  }
  add_row(tr("CMD"), cmd_value);

  QStringList child_lines;
  for (const tauriel::ProcessChild& child : kChildren) {
    child_lines.append(QStringLiteral("%1  %2").arg(child.pid).arg(
        QString::fromStdString(child.name)));
  }
  add_row(tr("CHILDREN"), child_lines.isEmpty()
                              ? tr("(no child processes)")
                              : child_lines.join(QLatin1Char('\n')));

  main_layout->addWidget(table, 1);

  auto* status = new QLabel;
  status->setObjectName(QStringLiteral("procDetailStatus"));
  main_layout->addWidget(status);

  auto* footer = new QHBoxLayout;
  auto* sigterm = new QPushButton(tr("STOP IT"));
  sigterm->setObjectName(QStringLiteral("procDetailSigterm"));
  auto* sigkill = new QPushButton(tr("FORCE KILL"));
  sigkill->setObjectName(QStringLiteral("procDetailSigkill"));
  auto* close_btn = new QPushButton(tr("CLOSE"));
  close_btn->setObjectName(QStringLiteral("procDetailClose"));
  connect(close_btn, &QPushButton::clicked, dialog, &QDialog::close);
  footer->addWidget(sigterm);
  footer->addWidget(sigkill);
  footer->addStretch(1);
  footer->addWidget(close_btn);
  main_layout->addLayout(footer);

  const int kPid = kInfo.pid;
  const auto kStartTime = kInfo.start_time;
  const QString kName = QString::fromStdString(kInfo.name);
  auto confirm_kill = [dialog, status, kPid, kStartTime, kName](int sig) {
    const bool kTerm = sig == SIGTERM;
    const QString kConfirmText =
        (kTerm ? tr("Stop %1 (pid %2) with SIGTERM?")
               : tr("Force kill %1 (pid %2) with SIGKILL?"))
            .arg(kName)
            .arg(kPid)
            .toUpper();
    auto* box =
        new QMessageBox(QMessageBox::Warning, tr("ARE YOU SURE?"), kConfirmText,
                        QMessageBox::Yes | QMessageBox::No, dialog);
    box->setObjectName(QStringLiteral("procKillConfirm"));
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setWindowModality(Qt::ApplicationModal);
    // No icon: the amber Warning glyph would break the EB palette.
    box->setIcon(QMessageBox::NoIcon);
    connect(box->button(QMessageBox::Yes), &QAbstractButton::clicked, dialog,
            [dialog, status, kPid, kStartTime, sig] {
              const auto kError =
                  ProcessMonitor::KillProcess(kPid, sig, kStartTime);
              if (kError.empty()) {
                dialog->close();
              } else {
                status->setText(
                    QString::fromUtf8(kError.data(),
                                      static_cast<qsizetype>(kError.size()))
                        .toUpper());
              }
            });
    box->show();
  };
  connect(sigterm, &QPushButton::clicked, dialog,
          [confirm_kill](bool) { confirm_kill(SIGTERM); });
  connect(sigkill, &QPushButton::clicked, dialog,
          [confirm_kill](bool) { confirm_kill(SIGKILL); });

  // Measure row heights only now: before show() the stretch column has no
  // final width, so wrap heights get computed against the pre-layout width
  // (a 227px CMD row that failed to paint = the empty CMD row bug).
  dialog->show();
  table->resizeRowsToContents();
}

void AppsPage::Refresh() {
  // Full rebuild: 200 rows is cheap at 1 Hz; revisit if profiling says
  // otherwise.
  const std::vector<tauriel::ProcessInfo> kProcesses =
      ProcessMonitor::GetProcesses();
  proc_table_->setRowCount(0);
  proc_table_->setRowCount(static_cast<int>(kProcesses.size()));
  int row = 0;
  for (const auto& process : kProcesses) {
    const bool kHeavy = ProcessMonitor::IsResourceHeavy(process);
    auto* pid_item = new QTableWidgetItem(QString::number(process.pid));
    pid_item->setData(Qt::DisplayRole, process.pid);  // numeric sort key
    // Sorting moves rows; keep the snapshot index on the row's own item so
    // double-click resolves the same process the row displays.
    pid_item->setData(Qt::UserRole, row);
    if (kHeavy) {
      pid_item->setForeground(QBrush(HeavyProcessColor()));
    }
    proc_table_->setItem(row, 0, pid_item);
    proc_table_->setItem(
        row, 1, ProcessItem(QString::fromStdString(process.user), kHeavy));
    proc_table_->setItem(
        row, 2,
        ProcessItem(QString::number(process.cpu_percent, 'f', 1), kHeavy));
    proc_table_->setItem(
        row, 3,
        ProcessItem(QString::number(process.mem_percent, 'f', 1), kHeavy));
    proc_table_->setItem(
        row, 4, ProcessItem(QString::fromStdString(process.name), kHeavy));
    ++row;
  }
  last_processes_ = kProcesses;
}

void AppsPage::FillPackageTable(const QString& filter) {
  pkg_table_->setRowCount(0);
  int row = 0;
  for (std::size_t i = 0; i < packages_.size(); ++i) {
    const QString kName = QString::fromStdString(packages_[i].name);
    const QString kVersion = QString::fromStdString(packages_[i].version);
    if (!filter.isEmpty() && !kName.contains(filter, Qt::CaseInsensitive) &&
        !kVersion.contains(filter, Qt::CaseInsensitive)) {
      continue;
    }
    pkg_table_->insertRow(row);
    auto* name_item = new QTableWidgetItem(kName);
    // The table is a filtered view: the real packages_ index travels with
    // the row so a double-click can never open a different package.
    name_item->setData(Qt::UserRole, static_cast<int>(i));
    pkg_table_->setItem(row, 0, name_item);
    pkg_table_->setItem(row, 1, new QTableWidgetItem(kVersion));
    ++row;
  }
}

void AppsPage::UpdatePackagesCard() {
  if (pkg_sub_ == nullptr) {
    return;
  }
  if (packages_.empty()) {
    pkg_sub_->setText(tr("no package data").toUpper());
    return;
  }
  const tauriel::DistroInfo kDistro = PackageManager::GetDistro();
  pkg_sub_->setText(tr("%1 packages · %2 · %3")
                        .arg(packages_.size())
                        .arg(QString::fromStdString(kDistro.pretty_name),
                             QString::fromStdString(kDistro.package_tool))
                        .toUpper());
}

void AppsPage::UpdateUpdateButton() {
  if (update_button_ == nullptr) {
    return;
  }
  QString text;
  switch (update_state_) {
    case UpdateState::kIdle:
      text = tr("CHECK UPDATES");
      break;
    case UpdateState::kChecking:
      text = tr("CHECKING UPDATES…");
      break;
    case UpdateState::kNoUpdates:
      text = tr("UP TO DATE");
      break;
    case UpdateState::kAvailable:
      text = tr("%1 UPDATES AVAILABLE").arg(updates_.size());
      break;
    case UpdateState::kUpdating:
      text = tr("UPDATING…");
      break;
    case UpdateState::kFailed:
      text = update_upgrade_failed_ ? tr("Update failed").toUpper()
                                    : tr("UPDATE CHECK FAILED");
      break;
  }
  update_button_->setText(text);
}

void AppsPage::EnsureUpdateProcess() {
  if (update_process_ != nullptr) {
    return;
  }
  update_process_ = new QProcess(this);
  update_process_->setProcessChannelMode(QProcess::MergedChannels);
  QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
  env.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
  update_process_->setProcessEnvironment(env);
  connect(update_process_, &QProcess::readyReadStandardOutput, this,
          [this] { AppendUpdateOutput(); });
  connect(update_process_, &QProcess::finished, this,
          [this](int exit_code, QProcess::ExitStatus exit_status) {
            if (!update_process_active_) {
              return;
            }
            AppendUpdateOutput();
            HandleUpdateFinished(exit_code,
                                 exit_status == QProcess::NormalExit);
          });
  connect(
      update_process_, &QProcess::errorOccurred, this,
      [this](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart || !update_process_active_) {
          return;
        }
        if (!update_process_is_upgrade_ && !update_check_refreshing_ &&
            !update_check_using_fallback_ &&
            PackageManager::ShouldFallbackUpdateCheck(update_tool_, -1, false,
                                                      true)) {
          update_check_using_fallback_ = true;
          update_process_output_.clear();
          update_launch_detail_.clear();
          // Restarting a QProcess synchronously from errorOccurred is
          // ignored; defer to the next event loop turn.
          QTimer::singleShot(0, this, [this] { StartUpdateCheckFallback(); });
          return;
        }
        const QString kLabel = update_process_is_upgrade_
                                   ? tr("Update failed")
                                   : tr("Update check failed");
        update_launch_detail_ = QString::fromStdString(update_command_line_) +
                                QStringLiteral(" (") +
                                update_process_->errorString() +
                                QStringLiteral(")");
        const QString kLine = kLabel + QStringLiteral(": ") +
                              update_launch_detail_ + QLatin1Char('\n');
        if (!update_log_.isEmpty() && !update_log_.endsWith('\n')) {
          update_log_ += '\n';
        }
        update_log_ += kLine;
        HandleUpdateFinished(-1, false);
      });
}

void AppsPage::AppendUpdateOutput() {
  if (update_process_ == nullptr) {
    return;
  }
  const QString kOut =
      QString::fromUtf8(update_process_->readAllStandardOutput());
  const QString kErr =
      QString::fromUtf8(update_process_->readAllStandardError());
  const QString kText = kOut + kErr;
  if (kText.isEmpty()) {
    return;
  }
  update_log_ += kText;
  update_process_output_ += kText;
  if (update_log_view_ != nullptr) {
    update_log_view_->setPlainText(update_log_);
    update_log_view_->moveCursor(QTextCursor::End);
  }
}

void AppsPage::StartUpdateCheck(bool clear_log) {
  if (update_process_active_) {
    return;
  }
  EnsureUpdateProcess();
  update_tool_ = std::string(PackageManager::GetUpdateTool());
  if (clear_log) {
    update_log_.clear();
    update_has_outcome_ = false;
    update_outcome_ok_ = false;
  }
  update_error_.clear();
  update_launch_detail_.clear();
  update_process_output_.clear();
  updates_.clear();
  selected_updates_.clear();
  update_upgrade_failed_ = false;
  update_check_refreshing_ = false;
  update_check_using_fallback_ = false;
  update_state_ = UpdateState::kChecking;
  const std::string kCache = UpdateCacheDirForTool(update_tool_);
  PrepareUpdateCache(update_tool_, kCache);
  update_check_cache_dir_ = QString::fromStdString(kCache);
  const PackageCommand kCheck =
      PackageManager::UpdateCheckCommand(update_tool_, kCache);
  if (kCheck.program.empty()) {
    update_error_ = tr("unsupported package manager").toUpper();
    update_state_ = UpdateState::kFailed;
    RefreshUpdateDialog();
    UpdateUpdateButton();
    return;
  }
  const PackageCommand kRefresh =
      PackageManager::UpdateRefreshCommand(update_tool_, kCache);
  const PackageCommand& cmd = kRefresh.program.empty() ? kCheck : kRefresh;
  update_check_refreshing_ = !kRefresh.program.empty();
  update_command_line_ = PackageManager::CommandLine(cmd);
  update_process_is_upgrade_ = false;
  update_process_active_ = true;
  update_process_->start(QString::fromStdString(cmd.program),
                         ArgsToQStringList(cmd.args));
  RefreshUpdateDialog();
  UpdateUpdateButton();
}

void AppsPage::StartUpdateCheckFallback() {
  if (update_process_ == nullptr || update_process_is_upgrade_ ||
      update_state_ != UpdateState::kChecking) {
    return;
  }
  const PackageCommand kCmd =
      PackageManager::UpdateCheckFallbackCommand(update_tool_);
  if (kCmd.program.empty()) {
    update_process_active_ = false;
    SetUpdateCheckFailed(FailureSuffix(update_process_output_, -1, false));
    return;
  }
  update_process_output_.clear();
  update_launch_detail_.clear();
  update_command_line_ = PackageManager::CommandLine(kCmd);
  update_process_active_ = true;
  update_process_->start(QString::fromStdString(kCmd.program),
                         ArgsToQStringList(kCmd.args));
  RefreshUpdateDialog();
  UpdateUpdateButton();
}

void AppsPage::StartUpdate() {
  if (update_process_active_ || update_state_ != UpdateState::kAvailable) {
    return;
  }
  std::vector<std::string> names;
  for (const tauriel::PackageUpdate& update : updates_) {
    if (selected_updates_.contains(update.name)) {
      names.push_back(update.name);
    }
  }
  if (names.empty()) {
    return;
  }
  const PackageCommand kCmd =
      PackageManager::UpdatePackagesCommand(update_tool_, names);
  if (kCmd.program.empty()) {
    update_error_ = tr("unsupported package manager").toUpper();
    update_state_ = UpdateState::kFailed;
    RefreshUpdateDialog();
    UpdateUpdateButton();
    return;
  }
  EnsureUpdateProcess();
  update_process_output_.clear();
  update_error_.clear();
  update_launch_detail_.clear();
  update_command_line_ = PackageManager::CommandLine(kCmd);
  update_log_ =
      QString::fromStdString(update_command_line_) + QLatin1Char('\n');
  update_has_outcome_ = false;
  update_outcome_ok_ = false;
  update_upgrade_failed_ = false;
  update_process_is_upgrade_ = true;
  update_process_active_ = true;
  update_state_ = UpdateState::kUpdating;
  update_process_->start(QString::fromStdString(kCmd.program),
                         ArgsToQStringList(kCmd.args));
  RefreshUpdateDialog();
  UpdateUpdateButton();
}

void AppsPage::HandleUpdateFinished(int exit_code, bool normal_exit) {
  update_process_active_ = false;
  const QString kOutput = update_process_output_;
  update_process_output_.clear();
  if (update_process_is_upgrade_) {
    HandleUpdateUpgradeFinished(exit_code, normal_exit, kOutput);
  } else {
    HandleUpdateCheckFinished(exit_code, normal_exit, kOutput);
  }
}

QString AppsPage::FailureSuffix(const QString& output, int exit_code,
                                bool normal_exit) const {
  if (!update_launch_detail_.isEmpty()) {
    return QStringLiteral(": ") + update_launch_detail_;
  }
  const QString kDetail = LastOutputLine(output);
  if (!kDetail.isEmpty()) {
    return QStringLiteral(": ") + kDetail;
  }
  if (!normal_exit) {
    return QStringLiteral(" (crashed)");
  }
  return QStringLiteral(" (exit %1)").arg(exit_code);
}

void AppsPage::SetUpdateCheckFailed(const QString& suffix) {
  updates_.clear();
  selected_updates_.clear();
  update_error_ = tr("Update check failed") + suffix;
  update_state_ = UpdateState::kFailed;
  RefreshUpdateDialog();
  UpdateUpdateButton();
}

void AppsPage::HandleUpdateCheckFinished(int exit_code, bool normal_exit,
                                         const QString& output) {
  if (update_check_refreshing_) {
    update_check_refreshing_ = false;
    if (!normal_exit || exit_code != 0) {
      SetUpdateCheckFailed(FailureSuffix(output, exit_code, normal_exit));
      return;
    }
    const PackageCommand kCheck = PackageManager::UpdateCheckCommand(
        update_tool_, update_check_cache_dir_.toStdString());
    if (kCheck.program.empty()) {
      SetUpdateCheckFailed(FailureSuffix(output, exit_code, normal_exit));
      return;
    }
    update_process_output_.clear();
    update_launch_detail_.clear();
    update_command_line_ = PackageManager::CommandLine(kCheck);
    update_process_active_ = true;
    update_process_->start(QString::fromStdString(kCheck.program),
                           ArgsToQStringList(kCheck.args));
    RefreshUpdateDialog();
    UpdateUpdateButton();
    return;
  }
  if (!update_check_using_fallback_ &&
      PackageManager::ShouldFallbackUpdateCheck(update_tool_, exit_code,
                                                normal_exit, false)) {
    update_check_using_fallback_ = true;
    update_process_output_.clear();
    update_launch_detail_.clear();
    update_process_active_ = true;
    QTimer::singleShot(0, this, [this] { StartUpdateCheckFallback(); });
    return;
  }
  const UpdateCheckOutcome kOutcome = PackageManager::ClassifyUpdateCheck(
      update_tool_, exit_code, normal_exit, update_check_using_fallback_);
  if (kOutcome == UpdateCheckOutcome::kFailed) {
    SetUpdateCheckFailed(FailureSuffix(output, exit_code, normal_exit));
    return;
  }
  if (kOutcome == UpdateCheckOutcome::kNoUpdates) {
    updates_.clear();
    selected_updates_.clear();
    update_state_ = UpdateState::kNoUpdates;
    RefreshUpdateDialog();
    UpdateUpdateButton();
    return;
  }
  updates_ = PackageManager::ParseUpdates(update_tool_, output.toStdString());
  if (updates_.empty() && kOutcome == UpdateCheckOutcome::kUpdatesAvailable) {
    SetUpdateCheckFailed(FailureSuffix(output, exit_code, normal_exit));
    return;
  }
  selected_updates_.clear();
  for (const tauriel::PackageUpdate& update : updates_) {
    selected_updates_.insert(update.name);
  }
  update_state_ =
      updates_.empty() ? UpdateState::kNoUpdates : UpdateState::kAvailable;
  RefreshUpdateDialog();
  UpdateUpdateButton();
}

void AppsPage::HandleUpdateUpgradeFinished(int exit_code, bool normal_exit,
                                           const QString& output) {
  const bool kOk = normal_exit && exit_code == 0;
  update_has_outcome_ = true;
  update_outcome_ok_ = kOk;
  if (!kOk) {
    update_error_ =
        tr("Update failed") + FailureSuffix(output, exit_code, normal_exit);
    update_upgrade_failed_ = true;
    updates_.clear();
    selected_updates_.clear();
  }
  PackageManager::InvalidateInstalledPackages();
  packages_ = PackageManager::GetInstalledPackages();
  if (pkg_table_ != nullptr) {
    FillPackageTable(pkg_filter_ != nullptr ? pkg_filter_->text() : QString());
  }
  UpdatePackagesCard();
  if (kOk) {
    update_upgrade_failed_ = false;
    StartUpdateCheck(false);
  } else {
    update_state_ = UpdateState::kFailed;
    RefreshUpdateDialog();
    UpdateUpdateButton();
  }
}

void AppsPage::FillUpdateTable() {
  if (update_table_ == nullptr) {
    return;
  }
  const bool kWasFilling = update_filling_;
  update_filling_ = true;
  update_table_->setRowCount(0);
  for (const tauriel::PackageUpdate& update : updates_) {
    const int kRow = update_table_->rowCount();
    update_table_->insertRow(kRow);
    auto* check_item = new QTableWidgetItem;
    check_item->setFlags(check_item->flags() | Qt::ItemIsUserCheckable);
    check_item->setData(Qt::UserRole, QString::fromStdString(update.name));
    check_item->setCheckState(
        selected_updates_.contains(update.name) ? Qt::Checked : Qt::Unchecked);
    update_table_->setItem(kRow, 0, check_item);
    update_table_->setItem(
        kRow, 1, new QTableWidgetItem(QString::fromStdString(update.name)));
    update_table_->setItem(
        kRow, 2,
        new QTableWidgetItem(QString::fromStdString(update.installed_version)));
    update_table_->setItem(
        kRow, 3,
        new QTableWidgetItem(QString::fromStdString(update.available_version)));
  }
  update_filling_ = kWasFilling;
}

void AppsPage::RefreshUpdateSelectionControls() {
  if (update_select_all_ != nullptr) {
    update_filling_ = true;
    update_select_all_->setChecked(!updates_.empty() &&
                                   selected_updates_.size() == updates_.size());
    update_select_all_->setEnabled(update_state_ == UpdateState::kAvailable &&
                                   !updates_.empty());
    update_filling_ = false;
  }
  if (update_selected_btn_ != nullptr) {
    update_selected_btn_->setText(tr("UPDATE SELECTED"));
    update_selected_btn_->setEnabled(update_state_ == UpdateState::kAvailable &&
                                     !selected_updates_.empty());
  }
}

void AppsPage::OnUpdateItemChanged(QTableWidgetItem* item) {
  if (update_filling_ || item == nullptr || item->column() != 0) {
    return;
  }
  const std::string kName = item->data(Qt::UserRole).toString().toStdString();
  if (update_state_ != UpdateState::kAvailable || update_process_active_) {
    update_filling_ = true;
    item->setCheckState(selected_updates_.contains(kName) ? Qt::Checked
                                                          : Qt::Unchecked);
    update_filling_ = false;
    RefreshUpdateSelectionControls();
    return;
  }
  if (item->checkState() == Qt::Checked) {
    selected_updates_.insert(kName);
  } else {
    selected_updates_.erase(kName);
  }
  RefreshUpdateSelectionControls();
}

void AppsPage::OnUpdateSelectAllToggled(bool checked) {
  if (update_filling_ || update_table_ == nullptr) {
    return;
  }
  if (update_state_ != UpdateState::kAvailable || update_process_active_) {
    RefreshUpdateSelectionControls();
    return;
  }
  update_filling_ = true;
  for (int row = 0; row < update_table_->rowCount(); ++row) {
    QTableWidgetItem* item = update_table_->item(row, 0);
    if (item == nullptr) {
      continue;
    }
    item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
    const std::string kName = item->data(Qt::UserRole).toString().toStdString();
    if (checked) {
      selected_updates_.insert(kName);
    } else {
      selected_updates_.erase(kName);
    }
  }
  update_filling_ = false;
  RefreshUpdateSelectionControls();
}

void AppsPage::RefreshUpdateDialog() {
  if (update_dialog_ == nullptr) {
    return;
  }
  FillUpdateTable();
  RefreshUpdateSelectionControls();
  const bool kBusy = update_state_ == UpdateState::kChecking ||
                     update_state_ == UpdateState::kUpdating;
  if (update_progress_ != nullptr) {
    update_progress_->setVisible(kBusy);
  }
  if (update_status_ != nullptr) {
    QString status;
    switch (update_state_) {
      case UpdateState::kIdle:
        break;
      case UpdateState::kChecking:
        status = tr("Checking for updates…");
        break;
      case UpdateState::kNoUpdates:
        status = (update_has_outcome_ && update_outcome_ok_)
                     ? tr("Updates applied")
                     : tr("System is up to date");
        break;
      case UpdateState::kAvailable:
        status = tr("%1 updates available").arg(updates_.size());
        break;
      case UpdateState::kUpdating:
        status = tr("Updating %1 packages…").arg(selected_updates_.size());
        break;
      case UpdateState::kFailed:
        status = update_error_.isEmpty() ? tr("Update failed") : update_error_;
        break;
    }
    update_status_->setText(status);
  }
  if (update_log_view_ != nullptr) {
    update_log_view_->setPlainText(update_log_);
    update_log_view_->moveCursor(QTextCursor::End);
  }
}

void AppsPage::EnsureUpdateDialog() {
  if (update_dialog_ != nullptr) {
    return;
  }
  auto* dialog = new QDialog(this);
  dialog->setObjectName(QStringLiteral("updateDialog"));
  dialog->setWindowTitle(tr("SOFTWARE UPDATES"));
  dialog->resize(640, 480);
  dialog->setMinimumSize(480, 360);
  update_dialog_ = dialog;

  auto* main_layout = new QVBoxLayout(dialog);
  update_status_ = new QLabel(dialog);
  update_status_->setObjectName(QStringLiteral("updateStatus"));
  main_layout->addWidget(update_status_);

  update_progress_ = new QProgressBar(dialog);
  update_progress_->setObjectName(QStringLiteral("updateProgress"));
  update_progress_->setRange(0, 0);
  update_progress_->setTextVisible(false);
  main_layout->addWidget(update_progress_);

  update_select_all_ = new QCheckBox(tr("SELECT ALL"), dialog);
  update_select_all_->setObjectName(QStringLiteral("updateSelectAll"));
  main_layout->addWidget(update_select_all_);

  update_table_ = new QTableWidget(dialog);
  update_table_->setObjectName(QStringLiteral("updateTable"));
  update_table_->setColumnCount(4);
  update_table_->setHorizontalHeaderLabels(
      {QString(), tr("NAME"), tr("INSTALLED"), tr("AVAILABLE")});
  update_table_->setShowGrid(false);
  update_table_->verticalHeader()->setVisible(false);
  update_table_->setAlternatingRowColors(true);
  update_table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  update_table_->horizontalHeader()->setSectionResizeMode(
      0, QHeaderView::ResizeToContents);
  update_table_->horizontalHeader()->setSectionResizeMode(1,
                                                          QHeaderView::Stretch);
  update_table_->horizontalHeader()->setSectionResizeMode(
      2, QHeaderView::ResizeToContents);
  update_table_->horizontalHeader()->setSectionResizeMode(
      3, QHeaderView::ResizeToContents);
  main_layout->addWidget(update_table_, 1);

  update_log_view_ = new QPlainTextEdit(dialog);
  update_log_view_->setObjectName(QStringLiteral("updateLog"));
  update_log_view_->setReadOnly(true);
  main_layout->addWidget(update_log_view_, 1);

  auto* footer = new QHBoxLayout;
  update_selected_btn_ = new QPushButton(tr("UPDATE SELECTED"), dialog);
  update_selected_btn_->setObjectName(QStringLiteral("updateSelected"));
  update_minimize_btn_ = new QPushButton(tr("MINIMIZE"), dialog);
  update_minimize_btn_->setObjectName(QStringLiteral("updateMinimize"));
  update_hide_btn_ = new QPushButton(tr("HIDE"), dialog);
  update_hide_btn_->setObjectName(QStringLiteral("updateHide"));
  footer->addWidget(update_selected_btn_);
  footer->addStretch(1);
  footer->addWidget(update_minimize_btn_);
  footer->addWidget(update_hide_btn_);
  main_layout->addLayout(footer);

  connect(update_selected_btn_, &QPushButton::clicked, this,
          [this](bool) { StartUpdate(); });
  connect(update_minimize_btn_, &QPushButton::clicked, dialog,
          [dialog](bool) { dialog->showMinimized(); });
  connect(update_hide_btn_, &QPushButton::clicked, dialog,
          [dialog](bool) { dialog->hide(); });
  connect(update_table_, &QTableWidget::itemChanged, this,
          &AppsPage::OnUpdateItemChanged);
  connect(update_select_all_, &QCheckBox::toggled, this,
          &AppsPage::OnUpdateSelectAllToggled);

  RefreshUpdateDialog();
}

void AppsPage::ShowUpdateDialog() {
  EnsureUpdateDialog();
  RefreshUpdateDialog();
  if (update_dialog_->isMinimized()) {
    update_dialog_->showNormal();
  } else {
    update_dialog_->show();
  }
  update_dialog_->raise();
  update_dialog_->activateWindow();
}

void AppsPage::DestroyUpdateDialog() {
  if (update_dialog_ == nullptr) {
    return;
  }
  delete update_dialog_;
  update_dialog_ = nullptr;
  update_status_ = nullptr;
  update_progress_ = nullptr;
  update_table_ = nullptr;
  update_select_all_ = nullptr;
  update_log_view_ = nullptr;
  update_selected_btn_ = nullptr;
  update_minimize_btn_ = nullptr;
  update_hide_btn_ = nullptr;
}

void AppsPage::ShowPackageDetail(int row) {
  const int kIndex = RowSnapshotIndex(pkg_table_, row);
  if (kIndex < 0 || static_cast<std::size_t>(kIndex) >= packages_.size()) {
    return;
  }
  const tauriel::PackageInfo kPkg = packages_[static_cast<std::size_t>(kIndex)];
  const tauriel::PackageDetail kDetail =
      PackageManager::GetPackageDetail(kPkg.name);

  auto* dialog = new QDialog(this);
  dialog->setObjectName(QStringLiteral("pkgDetail"));
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowModality(Qt::ApplicationModal);
  dialog->resize(560, 400);
  dialog->setMinimumSize(400, 300);

  auto* main_layout = new QVBoxLayout(dialog);

  auto* table = new QTableWidget(dialog);
  table->setObjectName(QStringLiteral("pkgDetailTable"));
  table->setColumnCount(2);
  table->setHorizontalHeaderLabels({
      tr("FIELD"),
      tr("VALUE"),
  });
  table->setShowGrid(true);
  table->verticalHeader()->setVisible(false);
  table->setAlternatingRowColors(true);
  table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  table->setWordWrap(true);
  table->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  table->horizontalHeader()->setSectionResizeMode(
      0, QHeaderView::ResizeToContents);
  table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);

  auto add_row = [table](const QString& key, const QString& value) {
    const int kRow = table->rowCount();
    table->insertRow(kRow);
    table->setItem(kRow, 0, new QTableWidgetItem(key));
    table->setItem(kRow, 1, new QTableWidgetItem(value));
  };

  const QString kName = QString::fromStdString(kPkg.name);
  const QString kVersion = QString::fromStdString(kPkg.version);
  add_row(tr("NAME"), kName);
  add_row(tr("VERSION"), kVersion);
  add_row(tr("DESCRIPTION"), QString::fromStdString(kDetail.description.empty()
                                                        ? "(no description)"
                                                        : kDetail.description));
  add_row(tr("ARCHITECTURE"),
          QString::fromStdString(
              kDetail.architecture.empty() ? "n/a" : kDetail.architecture));
  add_row(tr("INSTALLED SIZE"),
          QString::fromStdString(
              kDetail.installed_size.empty() ? "n/a" : kDetail.installed_size));
  add_row(tr("INSTALL DATE"),
          QString::fromStdString(
              kDetail.install_date.empty() ? "n/a" : kDetail.install_date));
  add_row(tr("LICENSE"),
          QString::fromStdString(kDetail.license.empty() ? "n/a"
                                                         : kDetail.license));

  main_layout->addWidget(table, 1);

  auto* footer = new QHBoxLayout;
  auto* uninstall_btn = new QPushButton(tr("UNINSTALL"));
  uninstall_btn->setObjectName(QStringLiteral("pkgUninstall"));
  auto* close_btn = new QPushButton(tr("CLOSE"));
  close_btn->setObjectName(QStringLiteral("pkgDetailClose"));
  connect(close_btn, &QPushButton::clicked, dialog, &QDialog::close);
  footer->addWidget(uninstall_btn);
  footer->addStretch(1);
  footer->addWidget(close_btn);
  main_layout->addLayout(footer);

  connect(uninstall_btn, &QPushButton::clicked, dialog,
          [dialog, this, kPkg](bool) {
            const std::string kCmd =
                PackageManager::UninstallCommandLine(kPkg.name);
            if (kCmd.empty()) {
              // Unknown tool: the button errors, not a blank confirm.
              ShowError(dialog, tr("unsupported package manager").toStdString(),
                        QStringLiteral("pkgError"));
              return;
            }
            auto* box = new QMessageBox(
                QMessageBox::Warning, tr("ARE YOU SURE?"),
                tr("UNINSTALL %1?\n\n%2")
                    .arg(QString::fromStdString(kPkg.name).toUpper(),
                         QString::fromStdString(kCmd)),
                QMessageBox::Yes | QMessageBox::No, dialog);
            box->setObjectName(QStringLiteral("pkgUninstallConfirm"));
            box->setAttribute(Qt::WA_DeleteOnClose);
            box->setWindowModality(Qt::ApplicationModal);
            // No icon: the amber Warning glyph would break the EB palette.
            box->setIcon(QMessageBox::NoIcon);
            connect(box->button(QMessageBox::Yes), &QAbstractButton::clicked,
                    dialog, [dialog, this, kPkg](bool) {
                      const std::string kError =
                          PackageManager::UninstallPackage(kPkg.name);
                      if (kError.empty()) {
                        dialog->close();
                      } else {
                        ShowError(dialog, kError, QStringLiteral("pkgError"));
                      }
                      // Reload either way: the table must match disk even
                      // when the removal failed halfway.
                      packages_ = PackageManager::GetInstalledPackages();
                      FillPackageTable(pkg_filter_->text());
                    });
            box->show();
          });

  dialog->show();
  table->resizeRowsToContents();
}

void AppsPage::FillStartupTable() {
  // setRowCount(0) keeps cell widgets behind, and deleting them inline
  // would free the checkbox still inside its own toggled() handler: they
  // leave the table tree at once (no ghost rows for findChildren) and die
  // on the next event-loop turn instead.
  for (int row = 0; row < startup_table_->rowCount(); ++row) {
    for (int column : {2, 3}) {
      QWidget* cell = startup_table_->cellWidget(row, column);
      if (cell != nullptr) {
        cell->hide();
        cell->setParent(nullptr);
        cell->deleteLater();
      }
    }
  }
  startup_table_->setRowCount(0);
  int disabled = 0;
  int row = 0;
  for (const auto& app : startup_apps_) {
    if (app.hidden) {
      ++disabled;
    }
    startup_table_->insertRow(row);

    QString name = QString::fromStdString(app.name);
    if (name.isEmpty()) {
      name = tr("(not available)");
    }
    QIcon row_icon;
    if (!app.icon.empty()) {
      const QString kIcon = QString::fromStdString(app.icon);
      row_icon = QIcon::fromTheme(kIcon);
      if (row_icon.isNull()) {
        // A missing path stays null: no icon beats a fabricated one.
        row_icon = QIcon(kIcon);
      }
    }
    startup_table_->setItem(row, 0, new QTableWidgetItem(row_icon, name));
    startup_table_->setItem(
        row, 1, new QTableWidgetItem(QString::fromStdString(app.exec)));

    auto* enabled = new QCheckBox;
    enabled->setChecked(!app.hidden);
    connect(enabled, &QCheckBox::toggled, this, [this, app](bool checked) {
      const std::string kError =
          StartupManager::SetStartupEnabled(app, checked);
      if (!kError.empty()) {
        ShowError(this, kError, QStringLiteral("startupError"));
      }
      startup_apps_ = StartupManager::GetStartupApps();
      FillStartupTable();
    });
    startup_table_->setCellWidget(row, 2, enabled);

    auto* actions = new QWidget;
    auto* buttons = new QHBoxLayout(actions);
    buttons->setContentsMargins(0, 0, 0, 0);
    buttons->setSpacing(6);
    auto* edit = new QPushButton(tr("EDIT"));
    edit->setObjectName(QStringLiteral("startupEdit"));
    connect(edit, &QPushButton::clicked, this,
            [this, row](bool) { ShowStartupEdit(row); });
    buttons->addWidget(edit);
    auto* del = new QPushButton(tr("DELETE"));
    del->setObjectName(QStringLiteral("startupDelete"));
    // System files are read-only, so there is nothing this row could delete.
    del->setVisible(!app.from_system);
    connect(del, &QPushButton::clicked, this,
            [this, row](bool) { ConfirmStartupDelete(row); });
    buttons->addWidget(del);
    startup_table_->setCellWidget(row, 3, actions);
    // Qt can hand the cell widget a rect narrower than its content while
    // row and column sizes settle, and it never reflows an index widget
    // afterwards: pin the container to its hinted size so the buttons keep
    // their full width and DELETE never clips to "ELET".
    edit->ensurePolished();
    del->ensurePolished();
    actions->setMinimumSize(actions->sizeHint());

    ++row;
  }

  if (startup_apps_.empty()) {
    startup_sub_->setText(tr("no startup apps").toUpper());
  } else {
    startup_sub_->setText(tr("%1 entries · %2 disabled")
                              .arg(startup_apps_.size())
                              .arg(disabled)
                              .toUpper());
  }
}

void AppsPage::ShowStartupEdit(int row) {
  if (row < 0 || static_cast<std::size_t>(row) >= startup_apps_.size()) {
    return;
  }
  const tauriel::StartupApp kApp = startup_apps_[static_cast<std::size_t>(row)];

  auto* dialog = new QDialog(this);
  dialog->setObjectName(QStringLiteral("startupEdit"));
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowModality(Qt::ApplicationModal);
  dialog->resize(560, 320);

  auto* main_layout = new QVBoxLayout(dialog);
  auto* form = new QGridLayout;
  form->setHorizontalSpacing(12);
  form->setVerticalSpacing(8);

  auto add_field = [&form](const QString& label, const QString& value,
                           int grid_row) {
    auto* field_label = new QLabel(label);
    auto* edit = new QLineEdit(value);
    form->addWidget(field_label, grid_row, 0);
    form->addWidget(edit, grid_row, 1);
    return edit;
  };
  QLineEdit* name_edit =
      add_field(tr("NAME"), QString::fromStdString(kApp.name), 0);
  QLineEdit* generic_edit = add_field(
      tr("GENERIC NAME"), QString::fromStdString(kApp.generic_name), 1);
  QLineEdit* comment_edit =
      add_field(tr("COMMENT"), QString::fromStdString(kApp.comment), 2);
  QLineEdit* icon_edit =
      add_field(tr("ICON"), QString::fromStdString(kApp.icon), 3);
  QLineEdit* exec_edit =
      add_field(tr("EXEC"), QString::fromStdString(kApp.exec), 4);
  form->setColumnStretch(1, 1);
  main_layout->addLayout(form);
  main_layout->addStretch(1);

  auto* footer = new QHBoxLayout;
  auto* save_btn = new QPushButton(tr("SAVE"));
  save_btn->setObjectName(QStringLiteral("startupSave"));
  auto* cancel_btn = new QPushButton(tr("CANCEL"));
  cancel_btn->setObjectName(QStringLiteral("startupCancel"));
  connect(cancel_btn, &QPushButton::clicked, dialog, &QDialog::close);
  footer->addStretch(1);
  footer->addWidget(save_btn);
  footer->addWidget(cancel_btn);
  main_layout->addLayout(footer);

  connect(save_btn, &QPushButton::clicked, dialog,
          [this, dialog, kApp, name_edit, generic_edit, comment_edit, icon_edit,
           exec_edit](bool) {
            const std::string kError = StartupManager::SaveStartupApp(
                kApp, name_edit->text().toStdString(),
                generic_edit->text().toStdString(),
                comment_edit->text().toStdString(),
                icon_edit->text().toStdString(),
                exec_edit->text().toStdString());
            if (!kError.empty()) {
              ShowError(dialog, kError, QStringLiteral("startupError"));
              // The failed save can still have touched disk (system copy
              // before the write), so the table must resync before bailing.
              startup_apps_ = StartupManager::GetStartupApps();
              FillStartupTable();
              return;  // keep the dialog open so the values can be fixed
            }
            dialog->close();
            startup_apps_ = StartupManager::GetStartupApps();
            FillStartupTable();
          });

  dialog->show();
}

void AppsPage::ConfirmStartupDelete(int row) {
  if (row < 0 || static_cast<std::size_t>(row) >= startup_apps_.size()) {
    return;
  }
  const tauriel::StartupApp kApp = startup_apps_[static_cast<std::size_t>(row)];

  auto* box = new QMessageBox(
      QMessageBox::Warning, tr("ARE YOU SURE?"),
      tr("DELETE %1?").arg(QString::fromStdString(kApp.filename)),
      QMessageBox::Yes | QMessageBox::No, this);
  box->setObjectName(QStringLiteral("startupDeleteConfirm"));
  box->setAttribute(Qt::WA_DeleteOnClose);
  box->setWindowModality(Qt::ApplicationModal);
  // No icon: the amber Warning glyph would break the EB palette.
  box->setIcon(QMessageBox::NoIcon);
  connect(box->button(QMessageBox::Yes), &QAbstractButton::clicked, this,
          [this, kApp](bool) {
            const std::string kError = StartupManager::DeleteStartupApp(kApp);
            if (!kError.empty()) {
              ShowError(this, kError, QStringLiteral("startupError"));
            }
            startup_apps_ = StartupManager::GetStartupApps();
            FillStartupTable();
          });
  box->show();
}

void AppsPage::SetCompact(bool compact) {
  compact_ = compact;
  pkg_table_->setMinimumHeight(compact ? 150 : 320);
  proc_table_->setMinimumHeight(compact ? 150 : 320);
  startup_table_->setMinimumHeight(compact ? 120 : 160);
}

void AppsPage::Retranslate() {
  // Rebuild the content: every label re-evaluates tr() under the newly
  // installed translator. Layouts own child layouts, not widgets, so
  // drop the layout tree first, then the direct widget children.
  // Build() reassigns every member pointer before anything uses them.
  const QString kFilter = pkg_filter_->text();
  const bool kDialogOpen =
      update_dialog_ != nullptr && update_dialog_->isVisible();
  DestroyUpdateDialog();
  delete layout();
  const auto kKids =
      findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly);
  for (QWidget* kid : kKids) {
    delete kid;
  }
  Build();
  if (!kFilter.isEmpty()) {
    pkg_filter_->setText(kFilter);  // textChanged refilters
  }
  SetCompact(compact_);
  Refresh();
  if (kDialogOpen && update_state_ != UpdateState::kIdle) {
    ShowUpdateDialog();
  }
}

}  // namespace tauriel