#include "dashboard.hpp"

#include <QAbstractButton>
#include <QDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStyle>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>
#include <csignal>
#include <deque>
#include <vector>

#include "chart.hpp"
#include "system_info.hpp"

namespace tauriel {

namespace {

constexpr std::size_t kHistoryLimit = 300;  // 5 minutes at 1 s cadence
constexpr std::size_t kHeatCols = 24;
constexpr int kHeatSampleEvery = 10;  // seconds per heatmap column

struct Card {
  QWidget* widget = nullptr;
  QVBoxLayout* body = nullptr;
  QLabel* subtitle = nullptr;
};

Card MakeCard(const QString& title, const QString& subtitle, QWidget* parent) {
  auto* widget = new QWidget(parent);
  widget->setObjectName("card");

  auto* body = new QVBoxLayout(widget);
  body->setContentsMargins(16, 14, 16, 16);
  body->setSpacing(12);

  auto* header = new QHBoxLayout;
  auto* titles = new QVBoxLayout;
  titles->setSpacing(2);

  auto* title_label = new QLabel(title);
  title_label->setObjectName("cardTitle");
  titles->addWidget(title_label);

  auto* sub_label = new QLabel(subtitle);
  sub_label->setObjectName("cardSub");
  titles->addWidget(sub_label);

  header->addLayout(titles);
  header->addStretch(1);
  body->addLayout(header);

  return Card{.widget = widget, .body = body, .subtitle = sub_label};
}

QHBoxLayout* AddAxis(QVBoxLayout* body, const QStringList& labels) {
  auto* row = new QHBoxLayout;
  row->setSpacing(0);
  for (int i = 0; i < labels.size(); ++i) {
    auto* label = new QLabel(labels[i]);
    label->setObjectName("axis");
    row->addWidget(label);
    if (i + 1 < labels.size()) {
      row->addStretch(1);
    }
  }
  body->addLayout(row);
  return row;
}

QLabel* AddStat(QHBoxLayout* row, const QString& key) {
  auto* column = new QVBoxLayout;
  column->setSpacing(2);

  auto* label = new QLabel(key);
  label->setObjectName("statKey");
  column->addWidget(label);

  auto* value = new QLabel(QStringLiteral("0%"));
  value->setObjectName("statValue");
  column->addWidget(value);

  row->addLayout(column);
  return value;
}

QLabel* AddLegendValue(QHBoxLayout* row, const QString& name) {
  auto* label = new QLabel(name);
  label->setObjectName("legend");
  row->addWidget(label);

  auto* value = new QLabel(QStringLiteral("0"));
  value->setObjectName("legendValue");
  row->addWidget(value);
  row->addSpacing(12);
  return value;
}

void PushClamped(std::deque<double>& history, double value) {
  history.push_back(value);
  if (history.size() > kHistoryLimit) {
    history.pop_front();
  }
}

std::vector<double> ToVector(const std::deque<double>& history) {
  return {history.begin(), history.end()};
}

QPixmap BrandPixmap(int size) {
  QPixmap source(QStringLiteral(":/logo/tauriel_logo.png"));
  return source.scaled(size, size, Qt::KeepAspectRatio,
                       Qt::SmoothTransformation);
}

}  // namespace

class Dashboard : public QWidget {
 public:
  explicit Dashboard(QWidget* parent = nullptr) : QWidget(parent) {
    setWindowTitle("Tauriel");
    setWindowIcon(QIcon(BrandPixmap(256)));
    setObjectName("root");
    setMinimumSize(960, 700);
    resize(1180, 860);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(20, 16, 20, 20);
    root->setSpacing(14);

    root->addLayout(BuildHeader());

    stack_ = new QStackedWidget(this);
    auto* dash_page = new QWidget;
    auto* dash_layout = new QVBoxLayout(dash_page);
    dash_layout->setContentsMargins(0, 0, 0, 0);
    dash_layout->setSpacing(14);
    dash_layout->addLayout(BuildTopRow());
    dash_layout->addLayout(BuildMiddleRow());
    dash_layout->addLayout(BuildBottomRow());
    stack_->addWidget(dash_page);

    auto* apps_page = new QWidget;
    auto* apps_layout = BuildAppsRow();
    apps_layout->setContentsMargins(0, 0, 0, 0);
    apps_page->setLayout(apps_layout);
    stack_->addWidget(apps_page);

    root->addWidget(stack_, 1);

    auto* timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &Dashboard::Refresh);
    timer->start(1000);
    Refresh();
  }

 private:
  QHBoxLayout* BuildHeader() {
    auto* header = new QHBoxLayout;
    header->setSpacing(28);

    auto* brand = new QHBoxLayout;
    brand->setSpacing(8);
    auto* mark = new QLabel;
    mark->setObjectName("brandMark");
    mark->setPixmap(BrandPixmap(20));
    brand->addWidget(mark);
    auto* name = new QLabel(QStringLiteral("Tauriel"));
    name->setObjectName("brand");
    brand->addWidget(name);
    header->addLayout(brand);

    auto* nav = new QHBoxLayout;
    nav->setSpacing(22);
    nav_dashboard_ = new QPushButton(QStringLiteral("Dashboard"));
    nav_dashboard_->setObjectName("navOn");
    nav_apps_ = new QPushButton(QStringLiteral("Apps"));
    nav_apps_->setObjectName("navOff");
    for (QPushButton* nav_button : {nav_dashboard_, nav_apps_}) {
      nav_button->setCursor(Qt::PointingHandCursor);
      nav_button->setFocusPolicy(Qt::NoFocus);
      nav->addWidget(nav_button);
    }
    connect(nav_dashboard_, &QPushButton::clicked, this,
            [this] { SwitchPage(0); });
    connect(nav_apps_, &QPushButton::clicked, this, [this] {
      SwitchPage(1);
    });
    header->addLayout(nav);
    header->addStretch(1);

    meta_ = new QLabel;
    meta_->setObjectName("meta");
    meta_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    header->addWidget(meta_);

    return header;
  }

  QGridLayout* BuildTopRow() {
    auto* row = new QGridLayout;
    row->setHorizontalSpacing(14);
    row->setVerticalSpacing(14);
    row->setColumnStretch(0, 2);
    row->setColumnStretch(1, 1);

    auto activity = MakeCard("System Activity", "CPU usage over time", this);
    cpu_chart_ = new AreaChart;
    activity.body->addWidget(cpu_chart_, 1);
    AddAxis(activity.body, {"-5m", "-4m", "-3m", "-2m", "-1m", "now"});
    row->addWidget(activity.widget, 0, 0);

    auto resources = MakeCard("Resources", "live", this);
    auto* stats = new QHBoxLayout;
    stats->setSpacing(22);
    cpu_value_ = AddStat(stats, "CPU");
    mem_value_ = AddStat(stats, "MEMORY");
    disk_value_ = AddStat(stats, "DISK");
    resources.body->addLayout(stats);

    auto* core_caption = new QLabel(QStringLiteral("Per-core activity"));
    core_caption->setObjectName("cardSub");
    resources.body->addWidget(core_caption);
    mini_heat_ = new HeatmapGrid;
    resources.body->addWidget(mini_heat_);

    auto* load_row = new QHBoxLayout;
    load_row->setSpacing(12);
    load1_ = AddLegendValue(load_row, "1m");
    load5_ = AddLegendValue(load_row, "5m");
    load15_ = AddLegendValue(load_row, "15m");
    load_row->addStretch(1);
    resources.body->addLayout(load_row);
    row->addWidget(resources.widget, 0, 1);

    return row;
  }

  QGridLayout* BuildMiddleRow() {
    auto* row = new QGridLayout;
    row->setHorizontalSpacing(14);
    row->setVerticalSpacing(14);
    for (int column = 0; column < 3; ++column) {
      row->setColumnStretch(column, 1);
    }

    auto heatmap = MakeCard("Core Heatmap", "per-core, last 4 min", this);
    core_heat_ = new HeatmapGrid;
    heatmap.body->addWidget(core_heat_);
    AddAxis(heatmap.body, {"-4m", "-3m", "-2m", "-1m", "now"});
    row->addWidget(heatmap.widget, 0, 0);

    auto memory = MakeCard("Memory", "", this);
    memory_sub_ = memory.subtitle;
    auto* split = new QHBoxLayout;
    split->setSpacing(14);
    mem_used_ = AddStat(split, "Used");
    mem_cached_ = AddStat(split, "Cached");
    mem_free_ = AddStat(split, "Free");
    memory.body->addLayout(split);
    hair_ = new HairBar;
    memory.body->addWidget(hair_);
    auto* memory_legend = new QHBoxLayout;
    memory_swap_ = AddLegendValue(memory_legend, "Swap");
    memory_buffers_ = AddLegendValue(memory_legend, "Buffers");
    memory_legend->addStretch(1);
    memory.body->addLayout(memory_legend);
    row->addWidget(memory.widget, 0, 1);

    auto storage = MakeCard("Storage", "/ · root filesystem", this);
    donut_ = new DonutChart;
    donut_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    auto* donut_row = new QHBoxLayout;
    donut_row->addStretch(1);
    donut_row->addWidget(donut_);
    donut_row->addStretch(1);
    storage.body->addLayout(donut_row);
    auto* storage_legend = new QHBoxLayout;
    storage_legend->setSpacing(12);
    storage_used_ = AddLegendValue(storage_legend, "Used");
    storage_free_ = AddLegendValue(storage_legend, "Free");
    storage_system_ = AddLegendValue(storage_legend, "System");
    storage_legend->addStretch(1);
    storage.body->addLayout(storage_legend);
    row->addWidget(storage.widget, 0, 2);

    return row;
  }

  QGridLayout* BuildBottomRow() {
    auto* row = new QGridLayout;
    row->setHorizontalSpacing(14);
    row->setVerticalSpacing(14);
    row->setColumnStretch(0, 1);
    row->setColumnStretch(1, 1);

    auto network = MakeCard("Network I/O", "", this);
    network_sub_ = network.subtitle;
    net_chart_ = new AreaChart;
    network.body->addWidget(net_chart_, 1);
    AddAxis(network.body, {"-1h", "-45m", "-30m", "-15m", "now"});
    auto* network_legend = new QHBoxLayout;
    rx_value_ = AddLegendValue(network_legend, "RX");
    tx_value_ = AddLegendValue(network_legend, "TX");
    network_legend->addStretch(1);
    network.body->addLayout(network_legend);
    row->addWidget(network.widget, 0, 0);

    auto disk = MakeCard("Disk I/O", "", this);
    disk_sub_ = disk.subtitle;
    disk_chart_ = new AreaChart;
    disk.body->addWidget(disk_chart_, 1);
    AddAxis(disk.body, {"-1h", "-45m", "-30m", "-15m", "now"});
    auto* disk_legend = new QHBoxLayout;
    read_value_ = AddLegendValue(disk_legend, "Read");
    write_value_ = AddLegendValue(disk_legend, "Write");
    util_value_ = AddLegendValue(disk_legend, "Util");
    disk_legend->addStretch(1);
    disk.body->addLayout(disk_legend);
    row->addWidget(disk.widget, 0, 1);

    return row;
  }

  QGridLayout* BuildAppsRow() {
    auto* row = new QGridLayout;
    row->setHorizontalSpacing(14);
    row->setVerticalSpacing(14);
    row->setColumnStretch(0, 1);
    row->setColumnStretch(1, 1);

    auto packages = MakeCard("Installed Packages", "…", this);
    pkg_filter_ = new QLineEdit;
    pkg_filter_->setObjectName("pkgFilter");
    pkg_filter_->setPlaceholderText(QStringLiteral("filter packages…"));
    packages.body->addWidget(pkg_filter_);

    pkg_table_ = new QTableWidget;
    pkg_table_->setObjectName("pkgTable");
    pkg_table_->setColumnCount(2);
    pkg_table_->setShowGrid(false);
    pkg_table_->setHorizontalHeaderLabels({QStringLiteral("Name"),
                                           QStringLiteral("Version"),});
    pkg_table_->verticalHeader()->setVisible(false);
    pkg_table_->setAlternatingRowColors(true);
    pkg_table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    pkg_table_->horizontalHeader()->setSectionResizeMode(
        0, QHeaderView::Stretch);
    pkg_table_->horizontalHeader()->setSectionResizeMode(
        1, QHeaderView::ResizeToContents);
    pkg_table_->setMinimumHeight(320);
    packages.body->addWidget(pkg_table_, 1);
    row->addWidget(packages.widget, 0, 0);

    packages_ = SystemInfo::GetInstalledPackages();
    FillPackageTable(QString());
    if (packages_.empty()) {
      packages.subtitle->setText(QStringLiteral("no package data"));
    } else {
      const tauriel::DistroInfo kDistro = SystemInfo::GetDistro();
      packages.subtitle->setText(
          QStringLiteral("%1 packages · %2 · %3")
              .arg(packages_.size())
              .arg(QString::fromStdString(kDistro.pretty_name),
                   QString::fromStdString(kDistro.package_tool)));
    }
    connect(pkg_filter_, &QLineEdit::textChanged, this,
            [this](const QString& text) { FillPackageTable(text); });

    auto processes = MakeCard("Running Processes", "live", this);
    proc_table_ = new QTableWidget;
    proc_table_->setObjectName("procTable");
    proc_table_->setColumnCount(5);
    proc_table_->setShowGrid(false);
    proc_table_->setHorizontalHeaderLabels(
        {QStringLiteral("PID"), QStringLiteral("USER"),
         QStringLiteral("CPU%"), QStringLiteral("MEM%"),
         QStringLiteral("NAME"),});
    proc_table_->verticalHeader()->setVisible(false);
    proc_table_->setAlternatingRowColors(true);
    proc_table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    for (int column = 0; column < 4; ++column) {
      proc_table_->horizontalHeader()->setSectionResizeMode(
          column, QHeaderView::ResizeToContents);
    }
    proc_table_->horizontalHeader()->setSectionResizeMode(
        4, QHeaderView::Stretch);
    proc_table_->setMinimumHeight(320);
    processes.body->addWidget(proc_table_, 1);
    row->addWidget(processes.widget, 0, 1);

    // No prime call here: the constructor's Refresh() right after the
    // layout is built is the first sample, so the first painted frame is
    // the all-zero baseline instead of a delta over a few milliseconds.

    connect(proc_table_, &QTableWidget::cellDoubleClicked, this,
            [this](int proc_row, int) { ShowProcessDetail(proc_row); });

    return row;
  }

  void ShowProcessDetail(int row) {
    if (row < 0 ||
        static_cast<std::size_t>(row) >= last_processes_.size()) {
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
    auto* scroll = new QScrollArea(dialog);
    scroll->setObjectName(QStringLiteral("procDetailScroll"));
    scroll->setWidgetResizable(true);
    // The vertical bar makes Qt paint a range-0 horizontal bar too; with
    // word-wrapped values nothing ever overflows horizontally.
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* body = new QWidget;
    body->setObjectName(QStringLiteral("procDetailBody"));
    auto* layout = new QVBoxLayout(body);
    auto add_row = [layout](const QString& key, const QString& value) {
      auto* row_layout = new QHBoxLayout;
      auto* key_label = new QLabel(key);
      key_label->setObjectName(QStringLiteral("statKey"));
      key_label->setFixedWidth(100);
      auto* value_label = new QLabel(value);
      value_label->setObjectName(QStringLiteral("statValue"));
      value_label->setWordWrap(true);
      row_layout->addWidget(key_label);
      row_layout->addWidget(value_label, 1);
      layout->addLayout(row_layout);
      return value_label;
    };

    add_row(QStringLiteral("Name"), QString::fromStdString(kInfo.name));
    add_row(QStringLiteral("PID"), QString::number(kInfo.pid));
    add_row(QStringLiteral("PPID"), QString::number(kInfo.ppid));
    add_row(QStringLiteral("User"), QString::fromStdString(kInfo.user));
    QString state_value;
    if (!kDetail.exists) {
      state_value = QStringLiteral("(gone)");
    } else if (kDetail.state.empty()) {
      state_value = QStringLiteral("(unreadable)");
    } else {
      state_value = QString::fromStdString(kDetail.state);
    }
    add_row(QStringLiteral("State"), state_value);
    add_row(QStringLiteral("CPU%"),
            QString::number(kInfo.cpu_percent, 'f', 1));
    add_row(QStringLiteral("MEM%"),
            QString::number(kInfo.mem_percent, 'f', 1));
    add_row(QStringLiteral("RSS"),
            !kDetail.exists
                ? QStringLiteral("(gone)")
                : QString::fromStdString(std::to_string(kDetail.vm_rss_kb) +
                                         " kB"));
    add_row(QStringLiteral("VSZ"),
            !kDetail.exists
                ? QStringLiteral("(gone)")
                : QString::fromStdString(std::to_string(kDetail.vm_size_kb) +
                                         " kB"));
    QString cmd_value;
    if (!kDetail.exists) {
      cmd_value = QStringLiteral("(gone)");
    } else if (!kDetail.cmdline_readable) {
      cmd_value = QStringLiteral("(unreadable)");
    } else if (kDetail.cmdline.empty()) {
      cmd_value =
          QStringLiteral("[%1]").arg(QString::fromStdString(kInfo.name));
    } else {
      cmd_value = QString::fromStdString(kDetail.cmdline);
    }
    add_row(QStringLiteral("CMD"), cmd_value);

    QStringList child_lines;
    for (const tauriel::ProcessChild& child : kChildren) {
      child_lines.append(
          QStringLiteral("%1  %2").arg(child.pid)
              .arg(QString::fromStdString(child.name)));
    }
    QLabel* children_label =
        add_row(QStringLiteral("CHILDREN"),
                child_lines.isEmpty() ? QStringLiteral("(no child processes)")
                                      : child_lines.join(QLatin1Char('\n')));
    children_label->setObjectName(QStringLiteral("procDetailChildren"));

    scroll->setWidget(body);
    main_layout->addWidget(scroll, 1);

    auto* status = new QLabel;
    status->setObjectName(QStringLiteral("procDetailStatus"));
    main_layout->addWidget(status);

    auto* footer = new QHBoxLayout;
    auto* sigterm = new QPushButton(QStringLiteral("Kill SIGTERM"));
    sigterm->setObjectName(QStringLiteral("procDetailSigterm"));
    auto* sigkill = new QPushButton(QStringLiteral("Kill SIGKILL"));
    sigkill->setObjectName(QStringLiteral("procDetailSigkill"));
    auto* close_btn = new QPushButton(QStringLiteral("Close"));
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
      auto* box = new QMessageBox(
          QMessageBox::Warning, QStringLiteral("Confirm kill"),
          QStringLiteral("Kill %1 (pid %2) with %3?")
              .arg(kName)
              .arg(kPid)
              .arg(kTerm ? QStringLiteral("SIGTERM") : QStringLiteral("SIGKILL")),
          QMessageBox::Yes | QMessageBox::No, dialog);
      box->setObjectName(QStringLiteral("procKillConfirm"));
      box->setAttribute(Qt::WA_DeleteOnClose);
      box->setWindowModality(Qt::ApplicationModal);
      // The Warning icon is amber, the only non-monochrome pixel allowed.
      box->setIcon(QMessageBox::NoIcon);
      connect(box->button(QMessageBox::Yes), &QAbstractButton::clicked, dialog,
              [dialog, status, kPid, sig] {
                const auto kError = SystemInfo::KillProcess(kPid, sig);
                if (kError.empty()) {
                  dialog->close();
                } else {
                  status->setText(QString::fromUtf8(
                      kError.data(),
                      static_cast<qsizetype>(kError.size())));
                }
              });
      box->show();
    };
    connect(sigterm, &QPushButton::clicked, dialog,
            [confirm_kill](bool) { confirm_kill(SIGTERM); });
    connect(sigkill, &QPushButton::clicked, dialog,
            [confirm_kill](bool) { confirm_kill(SIGKILL); });

    dialog->show();
  }

  void RefreshProcesses() {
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
          row, 1,
          new QTableWidgetItem(QString::fromStdString(process.user)));
      proc_table_->setItem(
          row, 2,
          new QTableWidgetItem(
              QString::number(process.cpu_percent, 'f', 1)));
      proc_table_->setItem(
          row, 3,
          new QTableWidgetItem(
              QString::number(process.mem_percent, 'f', 1)));
      proc_table_->setItem(
          row, 4,
          new QTableWidgetItem(QString::fromStdString(process.name)));
      ++row;
    }
    last_processes_ = kProcesses;
  }

  void FillPackageTable(const QString& filter) {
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

  void SwitchPage(int index) {
    stack_->setCurrentIndex(index);
    nav_dashboard_->setObjectName(index == 0 ? "navOn" : "navOff");
    nav_apps_->setObjectName(index == 1 ? "navOn" : "navOff");
    // QSS objectName rules resolve at polish time; re-polish applies them.
    nav_dashboard_->style()->unpolish(nav_dashboard_);
    nav_dashboard_->style()->polish(nav_dashboard_);
    nav_apps_->style()->unpolish(nav_apps_);
    nav_apps_->style()->polish(nav_apps_);
  }

  void Refresh() {
    RefreshProcesses();
    RefreshCpu();
    RefreshMemory();
    RefreshStorage();
    RefreshNetwork();
    RefreshDiskIo();

    const LoadAverage kLoad = SystemInfo::GetLoad();
    SetLegend(load1_, kLoad.m1);
    SetLegend(load5_, kLoad.m5);
    SetLegend(load15_, kLoad.m15);

    meta_->setText(QStringLiteral("UP %1\nkernel %2")
                       .arg(QString::fromStdString(SystemInfo::GetUptime()),
                            QString::fromStdString(SystemInfo::GetKernel())));
  }

  void RefreshCpu() {
    const double kCpu = info_.GetCpuUsage();
    PushClamped(cpu_history_, kCpu);
    cpu_chart_->SetSeries(ToVector(cpu_history_));
    cpu_value_->setText(QStringLiteral("%1%").arg(kCpu, 0, 'f', 0));

    const std::vector<double> kCores = info_.GetPerCoreUsage();
    if (heat_tick_++ % kHeatSampleEvery == 0) {
      core_history_.push_back(kCores);
      if (core_history_.size() > kHeatCols) {
        core_history_.erase(core_history_.begin());
      }
    }
    const auto kCells = BuildHeatCells(kCores.size());
    mini_heat_->SetCells(kCells);
    core_heat_->SetCells(kCells);
  }

  [[nodiscard]] std::vector<std::vector<double>> BuildHeatCells(
      std::size_t rows) const {
    std::vector<std::vector<double>> cells(
        rows, std::vector<double>(kHeatCols, -1.0));
    const std::size_t kOffset = kHeatCols - core_history_.size();
    for (std::size_t col = 0; col < core_history_.size(); ++col) {
      const auto& sample = core_history_[col];
      for (std::size_t r = 0; r < rows && r < sample.size(); ++r) {
        cells[r][kOffset + col] = sample[r] / 100.0;
      }
    }
    return cells;
  }

  void RefreshMemory() {
    const MemoryUsage kMem = SystemInfo::GetMemoryUsage();
    mem_value_->setText(
        QStringLiteral("%1%").arg(kMem.used_percent, 0, 'f', 0));
    mem_used_->setText(QStringLiteral("%1%").arg(kMem.used_percent, 0, 'f', 0));
    mem_cached_->setText(
        QStringLiteral("%1%").arg(kMem.cached_percent, 0, 'f', 0));
    mem_free_->setText(QStringLiteral("%1%").arg(kMem.free_percent, 0, 'f', 0));
    memory_swap_->setText(
        QStringLiteral("%1%").arg(kMem.swap_percent, 0, 'f', 1));
    memory_buffers_->setText(
        QStringLiteral("%1%").arg(kMem.buffers_percent, 0, 'f', 1));
    memory_sub_->setText(QStringLiteral("%1 GB").arg(kMem.total_gb, 0, 'f', 0));
    hair_->SetValues(kMem.used_percent / 100.0, kMem.cached_percent / 100.0,
                     kMem.free_percent / 100.0);
  }

  void RefreshStorage() {
    const DiskUsage kDisk = SystemInfo::GetDiskUsage();
    disk_value_->setText(
        QStringLiteral("%1%").arg(kDisk.used_percent, 0, 'f', 0));
    donut_->SetPercent(kDisk.used_percent);
    storage_used_->setText(
        QStringLiteral("%1%").arg(kDisk.used_percent, 0, 'f', 1));
    storage_free_->setText(
        QStringLiteral("%1%").arg(kDisk.free_percent, 0, 'f', 1));
    storage_system_->setText(
        QStringLiteral("%1%").arg(kDisk.system_percent, 0, 'f', 1));
  }

  void RefreshNetwork() {
    const NetRate kNet = info_.GetNetworkIo();
    network_sub_->setText(QString::fromStdString(kNet.interface));
    PushClamped(net_rx_history_, kNet.rx_mb_s);
    PushClamped(net_tx_history_, kNet.tx_mb_s);
    net_chart_->SetSeries(ToVector(net_rx_history_));
    net_chart_->SetSecondarySeries(ToVector(net_tx_history_));
    rx_value_->setText(QStringLiteral("%1 MB/s").arg(kNet.rx_mb_s, 0, 'f', 1));
    tx_value_->setText(QStringLiteral("%1 MB/s").arg(kNet.tx_mb_s, 0, 'f', 1));
  }

  void RefreshDiskIo() {
    const IoRate kIo = info_.GetDiskIo();
    disk_sub_->setText(QString::fromStdString(kIo.device));
    PushClamped(disk_read_history_, kIo.read_mb_s);
    PushClamped(disk_write_history_, kIo.write_mb_s);
    disk_chart_->SetSeries(ToVector(disk_read_history_));
    disk_chart_->SetSecondarySeries(ToVector(disk_write_history_));
    read_value_->setText(
        QStringLiteral("%1 MB/s").arg(kIo.read_mb_s, 0, 'f', 1));
    write_value_->setText(
        QStringLiteral("%1 MB/s").arg(kIo.write_mb_s, 0, 'f', 1));
    util_value_->setText(
        QStringLiteral("%1%").arg(kIo.util_percent, 0, 'f', 0));
  }

  static void SetLegend(QLabel* label, double value) {
    label->setText(QString::number(value, 'f', 2));
  }

  SystemInfo info_;

  std::deque<double> cpu_history_;
  std::deque<double> net_rx_history_;
  std::deque<double> net_tx_history_;
  std::deque<double> disk_read_history_;
  std::deque<double> disk_write_history_;
  std::vector<std::vector<double>> core_history_;
  int heat_tick_ = 0;

  QLabel* meta_ = nullptr;
  QLabel* cpu_value_ = nullptr;
  QLabel* mem_value_ = nullptr;
  QLabel* disk_value_ = nullptr;
  QLabel* load1_ = nullptr;
  QLabel* load5_ = nullptr;
  QLabel* load15_ = nullptr;
  QLabel* memory_sub_ = nullptr;
  QLabel* mem_used_ = nullptr;
  QLabel* mem_cached_ = nullptr;
  QLabel* mem_free_ = nullptr;
  QLabel* memory_swap_ = nullptr;
  QLabel* memory_buffers_ = nullptr;
  QLabel* storage_used_ = nullptr;
  QLabel* storage_free_ = nullptr;
  QLabel* storage_system_ = nullptr;
  QLabel* network_sub_ = nullptr;
  QLabel* rx_value_ = nullptr;
  QLabel* tx_value_ = nullptr;
  QLabel* disk_sub_ = nullptr;
  QLabel* read_value_ = nullptr;
  QLabel* write_value_ = nullptr;
  QLabel* util_value_ = nullptr;

  QTableWidget* pkg_table_ = nullptr;
  QLineEdit* pkg_filter_ = nullptr;
  std::vector<tauriel::PackageInfo> packages_;
  QTableWidget* proc_table_ = nullptr;
  std::vector<tauriel::ProcessInfo> last_processes_;
  QStackedWidget* stack_ = nullptr;
  QPushButton* nav_dashboard_ = nullptr;
  QPushButton* nav_apps_ = nullptr;

  AreaChart* cpu_chart_ = nullptr;
  AreaChart* net_chart_ = nullptr;
  AreaChart* disk_chart_ = nullptr;
  HeatmapGrid* mini_heat_ = nullptr;
  HeatmapGrid* core_heat_ = nullptr;
  DonutChart* donut_ = nullptr;
  HairBar* hair_ = nullptr;
};

QWidget* CreateDashboard(QWidget* parent) { return new Dashboard(parent); }

}  // namespace tauriel