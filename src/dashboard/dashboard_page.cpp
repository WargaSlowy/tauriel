#include "dashboard_page.hpp"

#include <QHBoxLayout>
#include <QVBoxLayout>
#include <deque>
#include <vector>

#include "card.hpp"

namespace tauriel {

namespace {

constexpr std::size_t kHistoryLimit = 300;  // 5 minutes at 1 s cadence
constexpr std::size_t kHeatCols = 24;
constexpr int kHeatSampleEvery = 10;  // seconds per heatmap column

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

}  // namespace

DashboardPage::DashboardPage(QWidget* parent) : QWidget(parent) {
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(14);
  layout->addLayout(BuildTopRow());
  layout->addLayout(BuildMiddleRow());
  layout->addLayout(BuildBottomRow());
}

void DashboardPage::SetCompact(bool compact) {
  const auto kSubs = findChildren<QLabel*>(QStringLiteral("cardSub"));
  for (QLabel* sub : kSubs) {
    sub->setVisible(!compact);
  }

  const auto kCards = findChildren<QWidget*>(QStringLiteral("card"));
  for (QWidget* card : kCards) {
    QLayout* body = card->layout();
    if (body == nullptr) {
      continue;
    }
    body->setContentsMargins(compact ? QMargins(10, 8, 10, 10)
                                     : QMargins(16, 14, 16, 16));
    body->setSpacing(compact ? 7 : 12);
  }
  // QLayout::setSpacing invalidates unconditionally; a no-op write here would
  // re-enter the layout activation during show and poison the cached minimum.
  const int kPageSpacing = compact ? 8 : 14;
  if (layout()->spacing() != kPageSpacing) {
    layout()->setSpacing(kPageSpacing);
  }

  cpu_chart_->SetMinHeight(compact ? 70 : 150);
  net_chart_->SetMinHeight(compact ? 70 : 150);
  disk_chart_->SetMinHeight(compact ? 70 : 150);

  core_heat_->SetCellSize(compact ? 9 : 14, compact ? 2 : 3);
  mini_heat_->SetCellSize(compact ? 9 : 14, compact ? 2 : 3);

  hair_->setFixedHeight(compact ? 40 : 64);

  donut_->SetMinSide(compact ? 84 : 120);
}

void DashboardPage::Refresh() {
  RefreshCpu();
  RefreshMemory();
  RefreshStorage();
  RefreshNetwork();
  RefreshDiskIo();

  const LoadAverage kLoad = SystemInfo::GetLoad();
  SetLegend(load1_, kLoad.m1);
  SetLegend(load5_, kLoad.m5);
  SetLegend(load15_, kLoad.m15);
}

QGridLayout* DashboardPage::BuildTopRow() {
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

QGridLayout* DashboardPage::BuildMiddleRow() {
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

QGridLayout* DashboardPage::BuildBottomRow() {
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

void DashboardPage::RefreshCpu() {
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

[[nodiscard]] std::vector<std::vector<double>> DashboardPage::BuildHeatCells(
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

void DashboardPage::RefreshMemory() {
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

void DashboardPage::RefreshStorage() {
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

void DashboardPage::RefreshNetwork() {
  const NetRate kNet = info_.GetNetworkIo();
  network_sub_->setText(QString::fromStdString(kNet.interface));
  PushClamped(net_rx_history_, kNet.rx_mb_s);
  PushClamped(net_tx_history_, kNet.tx_mb_s);
  net_chart_->SetSeries(ToVector(net_rx_history_));
  net_chart_->SetSecondarySeries(ToVector(net_tx_history_));
  rx_value_->setText(QStringLiteral("%1 MB/s").arg(kNet.rx_mb_s, 0, 'f', 1));
  tx_value_->setText(QStringLiteral("%1 MB/s").arg(kNet.tx_mb_s, 0, 'f', 1));
}

void DashboardPage::RefreshDiskIo() {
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

void DashboardPage::SetLegend(QLabel* label, double value) {
  label->setText(QString::number(value, 'f', 2));
}

}  // namespace tauriel