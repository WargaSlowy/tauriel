#include "apps_page.hpp"

#include <QAbstractButton>
#include <QDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>
#include <csignal>
#include <vector>

#include "card.hpp"
#include "system_info.hpp"

namespace tauriel {

AppsPage::AppsPage(QWidget* parent) : QWidget(parent) {
  auto* row = new QGridLayout(this);
  row->setContentsMargins(0, 0, 0, 0);
  row->setHorizontalSpacing(14);
  row->setVerticalSpacing(14);
  row->setColumnStretch(0, 1);
  row->setColumnStretch(1, 1);

  auto packages = MakeCard("Installed Packages", "…", this);
  pkg_filter_ = new QLineEdit;
  pkg_filter_->setObjectName("pkgFilter");
  pkg_filter_->setPlaceholderText(QStringLiteral("FILTER PACKAGES…"));
  packages.body->addWidget(pkg_filter_);

  pkg_table_ = new QTableWidget;
  pkg_table_->setObjectName("pkgTable");
  pkg_table_->setColumnCount(2);
  pkg_table_->setShowGrid(false);
  pkg_table_->setHorizontalHeaderLabels({
      QStringLiteral("NAME"),
      QStringLiteral("VERSION"),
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

  packages_ = SystemInfo::GetInstalledPackages();
  FillPackageTable(QString());
  if (packages_.empty()) {
    packages.subtitle->setText(QStringLiteral("no package data").toUpper());
  } else {
    const tauriel::DistroInfo kDistro = SystemInfo::GetDistro();
    packages.subtitle->setText(
        QStringLiteral("%1 packages · %2 · %3")
            .arg(packages_.size())
            .arg(QString::fromStdString(kDistro.pretty_name),
                 QString::fromStdString(kDistro.package_tool))
            .toUpper());
  }
  connect(pkg_filter_, &QLineEdit::textChanged, this,
          [this](const QString& text) { FillPackageTable(text); });
  connect(pkg_table_, &QTableWidget::cellDoubleClicked, this,
          [this](int pkg_row, int) { ShowPackageDetail(pkg_row); });

  auto processes = MakeCard("Running Processes", "live", this);
  proc_table_ = new QTableWidget;
  proc_table_->setObjectName("procTable");
  proc_table_->setColumnCount(5);
  proc_table_->setShowGrid(false);
  proc_table_->setHorizontalHeaderLabels({
      QStringLiteral("PID"),
      QStringLiteral("USER"),
      QStringLiteral("CPU%"),
      QStringLiteral("MEM%"),
      QStringLiteral("NAME"),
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
}

void AppsPage::ShowProcessDetail(int row) {
  if (row < 0 || static_cast<std::size_t>(row) >= last_processes_.size()) {
    return;
  }
  const tauriel::ProcessInfo kInfo =
      last_processes_[static_cast<std::size_t>(row)];
  const tauriel::ProcessDetail kDetail =
      SystemInfo::GetProcessDetail(kInfo.pid);
  const std::vector<tauriel::ProcessChild> kChildren =
      SystemInfo::GetChildren(kInfo.pid);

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
      QStringLiteral("FIELD"),
      QStringLiteral("VALUE"),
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

  add_row(QStringLiteral("NAME"), QString::fromStdString(kInfo.name));
  add_row(QStringLiteral("PID"), QString::number(kInfo.pid));
  add_row(QStringLiteral("PPID"), QString::number(kInfo.ppid));
  add_row(QStringLiteral("USER"), QString::fromStdString(kInfo.user));
  QString state_value;
  if (!kDetail.exists) {
    state_value = QStringLiteral("(gone)");
  } else if (kDetail.state.empty()) {
    state_value = QStringLiteral("(unreadable)");
  } else {
    state_value = QString::fromStdString(kDetail.state);
  }
  add_row(QStringLiteral("STATE"), state_value);
  add_row(QStringLiteral("CPU%"), QString::number(kInfo.cpu_percent, 'f', 1));
  add_row(QStringLiteral("MEM%"), QString::number(kInfo.mem_percent, 'f', 1));
  add_row(QStringLiteral("RSS"),
          !kDetail.exists ? QStringLiteral("(gone)")
                          : QString::fromStdString(
                                std::to_string(kDetail.vm_rss_kb) + " kB"));
  add_row(QStringLiteral("VSZ"),
          !kDetail.exists ? QStringLiteral("(gone)")
                          : QString::fromStdString(
                                std::to_string(kDetail.vm_size_kb) + " kB"));
  QString cmd_value;
  if (!kDetail.exists) {
    cmd_value = QStringLiteral("(gone)");
  } else if (!kDetail.cmdline_readable) {
    cmd_value = QStringLiteral("(unreadable)");
  } else if (kDetail.cmdline.empty()) {
    cmd_value = QStringLiteral("[%1]").arg(QString::fromStdString(kInfo.name));
  } else {
    cmd_value = QString::fromStdString(kDetail.cmdline);
  }
  add_row(QStringLiteral("CMD"), cmd_value);

  QStringList child_lines;
  for (const tauriel::ProcessChild& child : kChildren) {
    child_lines.append(QStringLiteral("%1  %2").arg(child.pid).arg(
        QString::fromStdString(child.name)));
  }
  add_row(QStringLiteral("CHILDREN"),
          child_lines.isEmpty() ? QStringLiteral("(no child processes)")
                                : child_lines.join(QLatin1Char('\n')));

  main_layout->addWidget(table, 1);

  auto* status = new QLabel;
  status->setObjectName(QStringLiteral("procDetailStatus"));
  main_layout->addWidget(status);

  auto* footer = new QHBoxLayout;
  auto* sigterm = new QPushButton(QStringLiteral("STOP IT"));
  sigterm->setObjectName(QStringLiteral("procDetailSigterm"));
  auto* sigkill = new QPushButton(QStringLiteral("FORCE KILL"));
  sigkill->setObjectName(QStringLiteral("procDetailSigkill"));
  auto* close_btn = new QPushButton(QStringLiteral("CLOSE"));
  close_btn->setObjectName(QStringLiteral("procDetailClose"));
  connect(close_btn, &QPushButton::clicked, dialog, &QDialog::close);
  footer->addWidget(sigterm);
  footer->addWidget(sigkill);
  footer->addStretch(1);
  footer->addWidget(close_btn);
  main_layout->addLayout(footer);

  const int kPid = kInfo.pid;
  const QString kName = QString::fromStdString(kInfo.name);
  auto confirm_kill = [dialog, status, kPid, kName](int sig) {
    const bool kTerm = sig == SIGTERM;
    const QString kConfirmText =
        (kTerm ? QStringLiteral("Stop %1 (pid %2) with SIGTERM?")
               : QStringLiteral("Force kill %1 (pid %2) with SIGKILL?"))
            .arg(kName)
            .arg(kPid)
            .toUpper();
    auto* box = new QMessageBox(QMessageBox::Warning,
                                QStringLiteral("ARE YOU SURE?"), kConfirmText,
                                QMessageBox::Yes | QMessageBox::No, dialog);
    box->setObjectName(QStringLiteral("procKillConfirm"));
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setWindowModality(Qt::ApplicationModal);
    // No icon: the amber Warning glyph would break the EB palette.
    box->setIcon(QMessageBox::NoIcon);
    connect(box->button(QMessageBox::Yes), &QAbstractButton::clicked, dialog,
            [dialog, status, kPid, sig] {
              const auto kError = SystemInfo::KillProcess(kPid, sig);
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
      SystemInfo::GetProcesses();
  proc_table_->setRowCount(0);
  proc_table_->setRowCount(static_cast<int>(kProcesses.size()));
  int row = 0;
  for (const auto& process : kProcesses) {
    auto* pid_item = new QTableWidgetItem(QString::number(process.pid));
    pid_item->setData(Qt::DisplayRole, process.pid);  // numeric sort key
    proc_table_->setItem(row, 0, pid_item);
    proc_table_->setItem(
        row, 1, new QTableWidgetItem(QString::fromStdString(process.user)));
    proc_table_->setItem(
        row, 2,
        new QTableWidgetItem(QString::number(process.cpu_percent, 'f', 1)));
    proc_table_->setItem(
        row, 3,
        new QTableWidgetItem(QString::number(process.mem_percent, 'f', 1)));
    proc_table_->setItem(
        row, 4, new QTableWidgetItem(QString::fromStdString(process.name)));
    ++row;
  }
  last_processes_ = kProcesses;
}

void AppsPage::FillPackageTable(const QString& filter) {
  pkg_table_->setRowCount(0);
  int row = 0;
  for (const auto& package : packages_) {
    const QString kName = QString::fromStdString(package.name);
    const QString kVersion = QString::fromStdString(package.version);
    if (!filter.isEmpty() && !kName.contains(filter, Qt::CaseInsensitive) &&
        !kVersion.contains(filter, Qt::CaseInsensitive)) {
      continue;
    }
    pkg_table_->insertRow(row);
    pkg_table_->setItem(row, 0, new QTableWidgetItem(kName));
    pkg_table_->setItem(row, 1, new QTableWidgetItem(kVersion));
    ++row;
  }
}

void AppsPage::ShowPackageDetail(int row) {
  if (row < 0 || static_cast<std::size_t>(row) >= packages_.size()) {
    return;
  }
  const tauriel::PackageInfo kPkg = packages_[static_cast<std::size_t>(row)];
  const tauriel::PackageDetail kDetail =
      SystemInfo::GetPackageDetail(kPkg.name);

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
      QStringLiteral("FIELD"),
      QStringLiteral("VALUE"),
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
  add_row(QStringLiteral("NAME"), kName);
  add_row(QStringLiteral("VERSION"), kVersion);
  add_row(QStringLiteral("DESCRIPTION"),
          QString::fromStdString(kDetail.description.empty()
                                     ? "(no description)"
                                     : kDetail.description));
  add_row(QStringLiteral("ARCHITECTURE"),
          QString::fromStdString(
              kDetail.architecture.empty() ? "n/a" : kDetail.architecture));
  add_row(QStringLiteral("INSTALLED SIZE"),
          QString::fromStdString(
              kDetail.installed_size.empty() ? "n/a" : kDetail.installed_size));
  add_row(QStringLiteral("INSTALL DATE"),
          QString::fromStdString(
              kDetail.install_date.empty() ? "n/a" : kDetail.install_date));
  add_row(QStringLiteral("LICENSE"),
          QString::fromStdString(kDetail.license.empty() ? "n/a"
                                                         : kDetail.license));

  main_layout->addWidget(table, 1);

  auto* footer = new QHBoxLayout;
  auto* close_btn = new QPushButton(QStringLiteral("CLOSE"));
  close_btn->setObjectName(QStringLiteral("pkgDetailClose"));
  connect(close_btn, &QPushButton::clicked, dialog, &QDialog::close);
  footer->addStretch(1);
  footer->addWidget(close_btn);
  main_layout->addLayout(footer);

  dialog->show();
  table->resizeRowsToContents();
}

}  // namespace tauriel