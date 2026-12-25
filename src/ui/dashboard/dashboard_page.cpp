#include "tauriel/ui/dashboard/dashboard_page.hpp"

#include <QComboBox>
#include <QDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <array>
#include <deque>
#include <map>
#include <vector>

#include "tauriel/applications/package_manager.hpp"
#include "tauriel/core/host_info.hpp"
#include "tauriel/hardware/disk_health.hpp"
#include "tauriel/hardware/sensors.hpp"
#include "tauriel/monitoring/cpu/cpu_monitor.hpp"
#include "tauriel/monitoring/gpu/gpu_monitor.hpp"
#include "tauriel/monitoring/memory/memory_monitor.hpp"
#include "tauriel/monitoring/network/network_monitor.hpp"
#include "tauriel/monitoring/storage/storage_monitor.hpp"
#include "tauriel/ui/widgets/card.hpp"

namespace tauriel {

namespace {

constexpr std::size_t kCpuHistory = 60;   // 5 min at the 5 s refresh cadence
constexpr std::size_t kNetHistory = 720;  // 1 h at the 5 s refresh cadence
constexpr std::size_t kHeatCols = 24;
constexpr int kHeatSampleEvery = 1;  // refreshes per column (5 s timer)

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

QLabel* AddStat(QHBoxLayout* row, const QString& key,
                QLabel** detail_out = nullptr) {
  auto* column = new QVBoxLayout;
  column->setSpacing(2);

  auto* label = new QLabel(key.toUpper());
  label->setObjectName("statKey");
  column->addWidget(label);

  auto* value = new QLabel(QStringLiteral("0%"));
  value->setObjectName("statValue");
  column->addWidget(value);

  if (detail_out != nullptr) {
    auto* detail = new QLabel;
    detail->setObjectName("statMeta");
    column->addWidget(detail);
    *detail_out = detail;
  }

  row->addLayout(column);
  return value;
}

QLabel* AddBentoTile(QGridLayout* grid, const QString& key, int r, int c,
                     int col_span, const char* value_object) {
  auto* tile = new QWidget;
  tile->setObjectName(QStringLiteral("sysBentoTile"));
  auto* column = new QVBoxLayout(tile);
  column->setContentsMargins(7, 5, 7, 6);
  column->setSpacing(2);

  auto* label = new QLabel(key.toUpper());
  label->setObjectName(QStringLiteral("sysTileKey"));
  column->addWidget(label);

  auto* value = new QLabel(QStringLiteral("n/a"));
  value->setObjectName(QString::fromLatin1(value_object));
  column->addWidget(value);

  grid->addWidget(tile, r, c, 1, col_span);
  return value;
}

QLabel* AddLegendValue(QHBoxLayout* row, const QString& name,
                       QLabel** name_out = nullptr) {
  auto* label = new QLabel(name.toUpper());
  label->setObjectName("legend");
  label->setMinimumWidth(label->fontMetrics().horizontalAdvance(name));
  row->addWidget(label);
  if (name_out != nullptr) {
    *name_out = label;
  }

  auto* value = new QLabel(QStringLiteral("0"));
  value->setObjectName("legendValue");
  row->addWidget(value);
  row->addSpacing(8);
  return value;
}

void PushClamped(std::deque<double>& history, double value, std::size_t limit) {
  history.push_back(value);
  if (history.size() > limit) {
    history.pop_front();
  }
}

std::vector<double> ToVector(const std::deque<double>& history) {
  return {history.begin(), history.end()};
}

QString FormatNetBytes(std::uint64_t bytes) {
  static constexpr std::array<const char*, 5> kUnits = {
      "B", "KB", "MB", "GB", "TB",
  };
  auto value = static_cast<double>(bytes);
  std::size_t unit = 0;
  while (value >= 1024.0 && unit + 1 < kUnits.size()) {
    value /= 1024.0;
    ++unit;
  }
  if (unit == 0) {
    return QStringLiteral("%1 B").arg(static_cast<qulonglong>(bytes));
  }
  return QStringLiteral("%1 %2")
      .arg(value, 0, 'f', 1)
      .arg(QString::fromLatin1(kUnits[unit]));
}

const NetInterfaceInfo* FindNetInterface(
    const std::vector<NetInterfaceInfo>& rows, const std::string& name) {
  for (const NetInterfaceInfo& row : rows) {
    if (row.interface == name) {
      return &row;
    }
  }
  return nullptr;
}

}  // namespace

DashboardPage::DashboardPage(QWidget* parent) : QWidget(parent) { Build(); }

void DashboardPage::Build() {
  setObjectName(QStringLiteral("dashboardPage"));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(14);
  layout->addLayout(BuildTopRow());
  layout->addLayout(BuildMiddleRow());
  layout->addLayout(BuildBottomRow());
}

void DashboardPage::Retranslate() {
  // Rebuild the content: every label re-evaluates tr() under the newly
  // installed translator. Layouts own child layouts, not widgets, so
  // drop the layout tree first, then the direct widget children. Build()
  // reassigns every member pointer before anything uses them again.
  delete layout();
  const auto kKids =
      findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly);
  for (QWidget* kid : kKids) {
    delete kid;
  }
  Build();
  SetCompact(compact_);
  Refresh();
}

void DashboardPage::SetCompact(bool compact) {
  compact_ = compact;
  const auto kSubs = findChildren<QLabel*>(QStringLiteral("cardSub"));
  for (QLabel* sub : kSubs) {
    sub->setVisible(!compact);
  }
  // At the 800x600 floor the CPU and Storage cards can't fit their legend
  // names next to the DETAIL button/donut, so hide them (compact drops
  // secondary lines wholesale, same as cardSub). Values stay visible.
  const bool kHideNames = compact;
  auto set_vis = [&](QLabel* label, bool show) {
    if (label != nullptr) {
      label->setVisible(show);
    }
  };
  set_vis(cpu_temp_name_, !kHideNames);
  set_vis(cpu_throttle_name_, !kHideNames);
  set_vis(cpu_temp_, !kHideNames);
  set_vis(cpu_throttle_, !kHideNames);
  set_vis(cpu_freq_name_, !kHideNames);
  set_vis(cpu_freq_, !kHideNames);
  // Each stat keeps a value plus an optional unit/context line; the
  // three-tier key/value/meta hierarchy keeps cards from reading as empty.
  set_vis(gpu_util_name_, !kHideNames);
  set_vis(gpu_vram_name_, !kHideNames);
  set_vis(gpu_gtt_name_, !kHideNames);
  set_vis(gpu_temp_name_, !kHideNames);
  set_vis(gpu_clock_name_, !kHideNames);
  set_vis(gpu_util_, !kHideNames);
  set_vis(gpu_vram_, !kHideNames);
  set_vis(gpu_gtt_, !kHideNames);
  set_vis(gpu_temp_, !kHideNames);
  set_vis(gpu_clock_, !kHideNames);
  set_vis(rx_name_, !kHideNames);
  set_vis(tx_name_, !kHideNames);
  set_vis(storage_used_name_, !kHideNames);
  set_vis(storage_free_name_, !kHideNames);
  set_vis(storage_system_name_, !kHideNames);
  set_vis(storage_used_, !kHideNames);
  set_vis(storage_free_, !kHideNames);
  set_vis(storage_system_, !kHideNames);
  for (QLabel* meta : findChildren<QLabel*>(QStringLiteral("statMeta"))) {
    meta->setVisible(!compact);
  }
  for (QLabel* note : findChildren<QLabel*>(QStringLiteral("cardNote"))) {
    note->setVisible(!compact);
  }
  for (QWidget* strip : findChildren<QWidget*>(QStringLiteral("statStrip"))) {
    strip->setVisible(!compact);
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
  net_chart_->SetMinHeight(compact ? 70 : 110);

  core_heat_->SetCellSize(compact ? 9 : 14, compact ? 2 : 3);
  gpu_heat_->SetCellSize(compact ? 9 : 14, compact ? 2 : 3);

  hair_->setFixedHeight(compact ? 40 : 48);

  donut_->SetMinSide(compact ? 84 : 96);
}

void DashboardPage::Refresh() {
  RefreshCpu();
  RefreshMemory();
  RefreshStorage();
  RefreshNetwork();
  RefreshSystem();
  RefreshGpu();

  const LoadAverage kLoad = CpuMonitor::GetLoad();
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

  auto activity =
      MakeCard(tr("System Activity"), tr("CPU usage over time"), this);
  auto* cpu_summary = new QWidget;
  cpu_summary->setObjectName("statStrip");
  auto* summary_row = new QHBoxLayout(cpu_summary);
  summary_row->setContentsMargins(0, 0, 0, 0);
  summary_row->setSpacing(22);
  cpu_now_ = AddStat(summary_row, tr("NOW"));
  cpu_avg_ = AddStat(summary_row, tr("AVG"));
  cpu_peak_ = AddStat(summary_row, tr("PEAK"));
  cpu_now_->setObjectName("statValueSmall");
  cpu_avg_->setObjectName("statValueSmall");
  cpu_peak_->setObjectName("statValueSmall");
  activity.body->addWidget(cpu_summary);
  cpu_chart_ = new AreaChart;
  activity.body->addWidget(cpu_chart_, 1);
  AddAxis(activity.body, {"-5m", "-4m", "-3m", "-2m", "-1m", "now"});
  row->addWidget(activity.widget, 0, 0);

  auto resources = MakeCard(tr("Resources"), tr("live"), this);
  auto* stats = new QHBoxLayout;
  stats->setSpacing(22);
  cpu_value_ = AddStat(stats, tr("CPU"), &cpu_meta_);
  mem_value_ = AddStat(stats, tr("MEMORY"), &mem_meta_);
  disk_value_ = AddStat(stats, tr("DISK"), &disk_meta_);
  resources.body->addLayout(stats);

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
  row->setColumnStretch(0, 2);  // CPU card needs the width: its legend
                                // (Temp, Throttle, DETAIL) must not clip
                                // at the 800x600 floor.
  row->setColumnStretch(1, 1);
  row->setColumnStretch(2, 1);

  const tauriel::CpuStaticInfo kCpuInfo = CpuMonitor::GetCpuStaticInfo();
  QString cpu_sub;
  if (kCpuInfo.core_count > 0 && kCpuInfo.max_freq_mhz > 0) {
    cpu_sub = QStringLiteral("%1 CORE · MAX %2 MHZ")
                  .arg(kCpuInfo.core_count)
                  .arg(kCpuInfo.max_freq_mhz);
  } else if (kCpuInfo.core_count > 0) {
    cpu_sub = QStringLiteral("%1 CORE").arg(kCpuInfo.core_count);
  } else {
    cpu_sub = QStringLiteral("n/a");
  }
  auto cpu_card = MakeCard(tr("CPU"), cpu_sub, this);
  cpu_model_ =
      new QLabel(kCpuInfo.model.empty()
                     ? QStringLiteral("n/a")
                     : QString::fromStdString(kCpuInfo.model).toUpper());
  cpu_model_->setObjectName("cardNote");
  cpu_card.body->addWidget(cpu_model_);
  core_heat_ = new HeatmapGrid;
  cpu_card.body->addWidget(core_heat_);
  AddAxis(cpu_card.body, {"-2m", "-1m30s", "-1m", "-30s", "now"});
  auto* cpu_legend = new QHBoxLayout;
  cpu_legend->setSpacing(12);
  cpu_temp_ = AddLegendValue(cpu_legend, tr("Temp"), &cpu_temp_name_);
  cpu_throttle_ =
      AddLegendValue(cpu_legend, tr("Throttle"), &cpu_throttle_name_);
  cpu_freq_ = AddLegendValue(cpu_legend, tr("Freq"), &cpu_freq_name_);
  cpu_legend->addStretch(1);
  auto* cpu_detail = new QPushButton(tr("DETAIL"));
  cpu_detail->setObjectName(QStringLiteral("cpuDetailOpen"));
  cpu_detail->setCursor(Qt::PointingHandCursor);
  cpu_detail->setMinimumWidth(cpu_detail->sizeHint().width());
  connect(cpu_detail, &QPushButton::clicked, this,
          &DashboardPage::ShowCpuDetail);
  cpu_legend->addWidget(cpu_detail);
  cpu_card.body->addLayout(cpu_legend);
  row->addWidget(cpu_card.widget, 0, 0);

  auto memory = MakeCard(tr("Memory"), "", this);
  memory_sub_ = memory.subtitle;
  auto* split = new QHBoxLayout;
  split->setSpacing(14);
  mem_used_ = AddStat(split, tr("Used"), &mem_used_meta_);
  mem_cached_ = AddStat(split, tr("Cached"), &mem_cached_meta_);
  mem_free_ = AddStat(split, tr("Free"), &mem_free_meta_);
  memory.body->addLayout(split);
  hair_ = new HairBar;
  memory.body->addWidget(hair_);
  auto* memory_legend = new QHBoxLayout;
  memory_swap_ = AddLegendValue(memory_legend, tr("Swap"));
  memory_buffers_ = AddLegendValue(memory_legend, tr("Buffers"));
  memory_legend->addStretch(1);
  memory.body->addLayout(memory_legend);
  row->addWidget(memory.widget, 0, 1);

  auto storage = MakeCard(tr("Storage"), tr("/ · root filesystem"), this);
  donut_ = new DonutChart;
  donut_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  auto* donut_row = new QHBoxLayout;
  donut_row->addStretch(1);
  donut_row->addWidget(donut_);
  donut_row->addStretch(1);
  storage.body->addLayout(donut_row);
  auto* storage_stats = new QHBoxLayout;
  storage_stats->setSpacing(14);
  disk_total_value_ = AddStat(storage_stats, tr("Total GB"));
  disk_used_value_ = AddStat(storage_stats, tr("Used GB"));
  disk_free_value_ = AddStat(storage_stats, tr("Free GB"));
  disk_type_value_ = AddStat(storage_stats, tr("Type"));
  storage.body->addLayout(storage_stats);
  auto* storage_legend = new QHBoxLayout;
  storage_used_ =
      AddLegendValue(storage_legend, tr("Used"), &storage_used_name_);
  storage_free_ =
      AddLegendValue(storage_legend, tr("Free"), &storage_free_name_);
  storage_system_ =
      AddLegendValue(storage_legend, tr("System"), &storage_system_name_);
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
  row->setColumnStretch(2, 1);

  auto network = MakeCard(tr("Network I/O"), "", this);
  network_sub_ = network.subtitle;
  auto* net_pick = new QHBoxLayout;
  net_select_ = new QComboBox;
  net_select_->setObjectName(QStringLiteral("netIfaceSelect"));
  connect(net_select_, &QComboBox::currentTextChanged, this,
          [this](const QString& text) {
            const std::string kName = text.toStdString();
            if (kName == net_iface_name_) {
              return;
            }
            network_.SetNetworkInterface(kName);
            net_iface_name_ = kName;
            UpdateNetworkDisplay();
          });
  net_pick->addWidget(net_select_);
  net_pick->addStretch(1);
  network.body->addLayout(net_pick);
  net_chart_ = new AreaChart;
  net_chart_->setObjectName(QStringLiteral("netChart"));
  net_chart_->SetScaleFloor(1.0);  // rates are MB/s, not percent
  net_chart_->SetBadgeSuffix(QStringLiteral(" MB/s"));
  network.body->addWidget(net_chart_, 1);
  AddAxis(network.body, {"-1h", "-45m", "-30m", "-15m", "now"});
  auto* net_meta = new QWidget;
  net_meta->setObjectName("statStrip");
  auto* net_meta_grid = new QGridLayout(net_meta);
  net_meta_grid->setContentsMargins(0, 0, 0, 0);
  net_meta_grid->setHorizontalSpacing(20);
  net_meta_grid->setVerticalSpacing(2);
  auto add_net_meta = [&](int column, const QString& key, QLabel** out) {
    auto* key_label = new QLabel(key.toUpper());
    key_label->setObjectName("statKey");
    net_meta_grid->addWidget(key_label, 0, column);
    auto* value = new QLabel(QStringLiteral("n/a"));
    value->setObjectName("statMetaValue");
    net_meta_grid->addWidget(value, 1, column);
    *out = value;
  };
  add_net_meta(0, tr("TYPE"), &net_type_);
  add_net_meta(1, tr("OPERSTATE"), &net_state_);
  add_net_meta(2, tr("SPEED"), &net_speed_);
  add_net_meta(3, tr("CONNECTION"), &net_conn_);
  net_conn_->setObjectName(QStringLiteral("netConn"));
  network.body->addWidget(net_meta);
  auto* network_legend = new QHBoxLayout;
  rx_value_ = AddLegendValue(network_legend, tr("Download"), &rx_name_);
  tx_value_ = AddLegendValue(network_legend, tr("Upload"), &tx_name_);
  network_legend->addStretch(1);
  auto* net_detail = new QPushButton(tr("DETAIL"));
  net_detail->setObjectName(QStringLiteral("netDetailOpen"));
  net_detail->setCursor(Qt::PointingHandCursor);
  net_detail->setMinimumWidth(net_detail->sizeHint().width());
  connect(net_detail, &QPushButton::clicked, this,
          &DashboardPage::ShowNetDetail);
  network_legend->addWidget(net_detail);
  network.body->addLayout(network_legend);
  row->addWidget(network.widget, 0, 0);

  auto system = MakeCard(tr("System Info"), "", this);
  system_sub_ = system.subtitle;
  auto* system_grid = new QGridLayout;
  system_grid->setSpacing(6);
  for (int col = 0; col < 6; ++col) {
    system_grid->setColumnStretch(col, 1);
  }
  distro_value_ =
      AddBentoTile(system_grid, tr("Distro"), 0, 0, 4, "sysBentoValueHero");
  distro_value_->setWordWrap(true);
  packages_value_ =
      AddBentoTile(system_grid, tr("Packages"), 0, 4, 2, "sysBentoValueHero");
  kernel_value_ =
      AddBentoTile(system_grid, tr("Kernel"), 1, 0, 4, "sysBentoValue");
  kernel_value_->setWordWrap(true);
  uptime_value_ =
      AddBentoTile(system_grid, tr("UPTIME"), 1, 4, 2, "sysBentoValue");
  arch_value_ = AddBentoTile(system_grid, tr("Arch"), 2, 0, 3, "sysBentoValue");
  shell_value_ =
      AddBentoTile(system_grid, tr("Shell"), 2, 3, 3, "sysBentoValue");
  shell_value_->setWordWrap(true);
  system.body->addLayout(system_grid);
  row->addWidget(system.widget, 0, 1);

  auto gpu = MakeCard(tr("GPU"), "", this);
  gpu_sub_ = gpu.subtitle;
  gpu_heat_ = new HeatmapGrid;
  gpu.body->addWidget(gpu_heat_);
  AddAxis(gpu.body, {"-2m", "-1m30s", "-1m", "-30s", "now"});
  auto* gpu_legend = new QHBoxLayout;
  gpu_util_ = AddLegendValue(gpu_legend, tr("UTIL"), &gpu_util_name_);
  gpu_vram_ = AddLegendValue(gpu_legend, tr("VRAM"), &gpu_vram_name_);
  gpu_gtt_ = AddLegendValue(gpu_legend, tr("GTT"), &gpu_gtt_name_);
  gpu_temp_ = AddLegendValue(gpu_legend, tr("TEMP"), &gpu_temp_name_);
  gpu_clock_ = AddLegendValue(gpu_legend, tr("CLOCK"), &gpu_clock_name_);
  gpu_legend->addStretch(1);
  gpu.body->addLayout(gpu_legend);
  row->addWidget(gpu.widget, 0, 2);

  return row;
}

void DashboardPage::RefreshCpu() {
  const double kCpu = cpu_.GetCpuUsage();
  PushClamped(cpu_history_, kCpu, kCpuHistory);
  cpu_chart_->SetSeries(ToVector(cpu_history_));
  cpu_value_->setText(QStringLiteral("%1%").arg(kCpu, 0, 'f', 0));
  double history_sum = 0;
  double peak = 0;
  for (double sample : cpu_history_) {
    history_sum += sample;
    peak = std::max(peak, sample);
  }
  const double kAvg =
      cpu_history_.empty()
          ? 0
          : history_sum / static_cast<double>(cpu_history_.size());
  cpu_now_->setText(QStringLiteral("%1%").arg(kCpu, 0, 'f', 0));
  cpu_avg_->setText(QStringLiteral("%1%").arg(kAvg, 0, 'f', 0));
  cpu_peak_->setText(QStringLiteral("%1%").arg(peak, 0, 'f', 0));
  const CpuStaticInfo kStatic = CpuMonitor::GetCpuStaticInfo();
  cpu_meta_->setText(
      kStatic.core_count > 0
          ? QStringLiteral("%1 %2").arg(kStatic.core_count).arg(tr("CORE"))
          : QStringLiteral("n/a"));

  const std::vector<double> kCores = cpu_.GetPerCoreUsage();
  if (heat_tick_++ % kHeatSampleEvery == 0) {
    core_history_.push_back(kCores);
    if (core_history_.size() > kHeatCols) {
      core_history_.erase(core_history_.begin());
    }
  }
  core_heat_->SetCells(BuildHeatCells(core_history_, kCores.size()));

  // First sensor only, value only (space at 800x600); the dialog carries
  // every sensor with its label.
  const std::vector<tauriel::CpuTemperature> kTemps =
      SensorReader::GetCpuTemperature();
  cpu_temp_->setText(kTemps.empty() ? QStringLiteral("n/a")
                                    : QStringLiteral("%1°C").arg(
                                          kTemps[0].celsius, 0, 'f', 0));
  const tauriel::ThrottlingInfo kThrottle = CpuMonitor::GetThrottling();
  cpu_throttle_->setText(kThrottle.available ? QString::number(kThrottle.count)
                                             : QStringLiteral("n/a"));
  // Current CPU frequency: average of per-core scaling_cur_freq, "n/a" when
  // cpufreq is unavailable on any core (honest, never faked).
  const std::vector<double> kFreqs = CpuMonitor::GetPerCoreFrequency();
  if (!kFreqs.empty()) {
    double sum = 0;
    for (double f : kFreqs) {
      sum += f;
    }
    cpu_freq_->setText(QStringLiteral("%1 MHz").arg(
        sum / static_cast<double>(kFreqs.size()), 0, 'f', 0));
  } else {
    cpu_freq_->setText(QStringLiteral("n/a"));
  }
}

[[nodiscard]] std::vector<std::vector<double>> DashboardPage::BuildHeatCells(
    const std::vector<std::vector<double>>& history, std::size_t rows) {
  std::vector<std::vector<double>> cells(rows,
                                         std::vector<double>(kHeatCols, -1.0));
  const std::size_t kOffset = kHeatCols - history.size();
  for (std::size_t col = 0; col < history.size(); ++col) {
    const auto& sample = history[col];
    for (std::size_t r = 0; r < rows && r < sample.size(); ++r) {
      cells[r][kOffset + col] = sample[r] / 100.0;
    }
  }
  return cells;
}

void DashboardPage::RefreshMemory() {
  const MemoryUsage kMem = MemoryMonitor::GetMemoryUsage();
  mem_value_->setText(QStringLiteral("%1%").arg(kMem.used_percent, 0, 'f', 0));
  mem_used_->setText(QStringLiteral("%1%").arg(kMem.used_percent, 0, 'f', 0));
  mem_cached_->setText(
      QStringLiteral("%1%").arg(kMem.cached_percent, 0, 'f', 0));
  mem_free_->setText(QStringLiteral("%1%").arg(kMem.free_percent, 0, 'f', 0));
  const auto kGb = [&kMem](double percent) {
    return kMem.total_gb * percent / 100.0;
  };
  mem_used_meta_->setText(kMem.total_gb > 0
                              ? QStringLiteral("%1 / %2 GB")
                                    .arg(kGb(kMem.used_percent), 0, 'f', 1)
                                    .arg(kMem.total_gb, 0, 'f', 0)
                              : QStringLiteral("n/a"));
  mem_cached_meta_->setText(
      kMem.total_gb > 0
          ? QStringLiteral("%1 GB").arg(kGb(kMem.cached_percent), 0, 'f', 1)
          : QStringLiteral("n/a"));
  mem_free_meta_->setText(
      kMem.total_gb > 0
          ? QStringLiteral("%1 GB").arg(kGb(kMem.free_percent), 0, 'f', 1)
          : QStringLiteral("n/a"));
  memory_swap_->setText(
      QStringLiteral("%1%").arg(kMem.swap_percent, 0, 'f', 1));
  memory_buffers_->setText(
      QStringLiteral("%1%").arg(kMem.buffers_percent, 0, 'f', 1));
  memory_sub_->setText(
      QStringLiteral("%1 GB").arg(kMem.total_gb, 0, 'f', 0).toUpper());
  hair_->SetValues(kMem.used_percent / 100.0, kMem.cached_percent / 100.0,
                   kMem.free_percent / 100.0);
}

void DashboardPage::RefreshStorage() {
  const DiskUsage kDisk = StorageMonitor::GetDiskUsage();
  disk_value_->setText(
      QStringLiteral("%1%").arg(kDisk.used_percent, 0, 'f', 0));
  disk_meta_->setText(
      kDisk.total_gb > 0
          ? QStringLiteral("%1 / %2 GB")
                .arg(kDisk.used_percent * static_cast<double>(kDisk.total_gb) /
                         100.0,
                     0, 'f', 0)
                .arg(kDisk.total_gb)
          : QStringLiteral("n/a"));
  donut_->SetPercent(kDisk.used_percent);
  storage_used_->setText(
      QStringLiteral("%1%").arg(kDisk.used_percent, 0, 'f', 1));
  storage_free_->setText(
      QStringLiteral("%1%").arg(kDisk.free_percent, 0, 'f', 1));
  storage_system_->setText(
      QStringLiteral("%1%").arg(kDisk.system_percent, 0, 'f', 1));
  disk_total_value_->setText(kDisk.total_gb > 0
                                 ? QString::number(kDisk.total_gb)
                                 : QStringLiteral("n/a"));
  disk_used_value_->setText(
      kDisk.total_gb > 0 ? QStringLiteral("%1 GB").arg(
                               kDisk.used_percent *
                                   static_cast<double>(kDisk.total_gb) / 100.0,
                               0, 'f', 1)
                         : QStringLiteral("n/a"));
  disk_free_value_->setText(
      kDisk.total_gb > 0 ? QStringLiteral("%1 GB").arg(
                               kDisk.free_percent *
                                   static_cast<double>(kDisk.total_gb) / 100.0,
                               0, 'f', 1)
                         : QStringLiteral("n/a"));
  disk_type_value_->setText(QString::fromStdString(kDisk.fstype));
}

void DashboardPage::RefreshNetwork() {
  net_interfaces_ = network_.GetNetworkInterfaces();
  net_route_ = NetworkMonitor::GetNetworkRoute();
  net_iface_name_ = network_.SelectedNetworkInterface();

  const auto kPrune = [this](std::map<std::string, std::deque<double>>& map) {
    for (auto it = map.begin(); it != map.end();) {
      const bool kPresent =
          FindNetInterface(net_interfaces_, it->first) != nullptr;
      if (kPresent) {
        ++it;
      } else {
        it = map.erase(it);
      }
    }
  };
  kPrune(net_rx_histories_);
  kPrune(net_tx_histories_);
  for (const NetInterfaceInfo& row : net_interfaces_) {
    PushClamped(net_rx_histories_[row.interface], row.rx_mb_s, kNetHistory);
    PushClamped(net_tx_histories_[row.interface], row.tx_mb_s, kNetHistory);
  }

  const QSignalBlocker kBlocker(net_select_);
  net_select_->clear();
  for (const NetInterfaceInfo& row : net_interfaces_) {
    net_select_->addItem(QString::fromStdString(row.interface));
  }
  const int kSelected =
      net_select_->findText(QString::fromStdString(net_iface_name_));
  if (kSelected >= 0) {
    net_select_->setCurrentIndex(kSelected);
  }
  UpdateNetworkDisplay();
}

void DashboardPage::UpdateNetworkDisplay() {
  const auto kUpper = [](const std::string& value) {
    return value.empty() ? QStringLiteral("n/a")
                         : QString::fromStdString(value).toUpper();
  };
  const NetInterfaceInfo* net_info =
      FindNetInterface(net_interfaces_, net_iface_name_);
  if (net_info == nullptr) {
    network_sub_->setText(QStringLiteral("n/a"));
    net_type_->setText(QStringLiteral("n/a"));
    net_state_->setText(QStringLiteral("n/a"));
    net_speed_->setText(QStringLiteral("n/a"));
    net_chart_->SetSeries({});
    net_chart_->SetSecondarySeries({});
    rx_value_->setText(QStringLiteral("n/a"));
    tx_value_->setText(QStringLiteral("n/a"));
  } else {
    network_sub_->setText(
        QString::fromStdString(net_info->interface).toUpper());
    net_type_->setText(kUpper(net_info->type));
    net_state_->setText(kUpper(net_info->operstate));
    net_speed_->setText(
        net_info->speed.empty()
            ? QStringLiteral("n/a")
            : QStringLiteral("%1 MBIT/S")
                  .arg(QString::fromStdString(net_info->speed)));
    const auto kRxIt = net_rx_histories_.find(net_info->interface);
    const auto kTxIt = net_tx_histories_.find(net_info->interface);
    net_chart_->SetSeries(kRxIt == net_rx_histories_.end()
                              ? std::vector<double>{}
                              : ToVector(kRxIt->second));
    net_chart_->SetSecondarySeries(kTxIt == net_tx_histories_.end()
                                       ? std::vector<double>{}
                                       : ToVector(kTxIt->second));
    rx_value_->setText(
        QStringLiteral("%1 MB/s").arg(net_info->rx_mb_s, 0, 'f', 1));
    tx_value_->setText(
        QStringLiteral("%1 MB/s").arg(net_info->tx_mb_s, 0, 'f', 1));
  }
  if (!net_route_.available) {
    net_conn_->setText(QStringLiteral("n/a"));
  } else if (net_route_.connected) {
    net_conn_->setText(tr("CONNECTED"));
  } else {
    net_conn_->setText(tr("DISCONNECTED"));
  }
}

void DashboardPage::RefreshSystem() {
  const tauriel::DistroInfo kDistro = PackageManager::GetDistro();
  const std::vector<tauriel::PackageInfo> kPackages =
      PackageManager::GetInstalledPackages();
  const tauriel::CpuStaticInfo kCpu = CpuMonitor::GetCpuStaticInfo();
  const std::string kKernel = HostInfo::GetKernel();
  const std::string kShell = HostInfo::GetShell();
  system_sub_->setText(QStringLiteral("%1 · %2")
                           .arg(QString::fromStdString(kDistro.package_tool),
                                QString::number(kPackages.size()))
                           .toUpper());
  distro_value_->setText(QString::fromStdString(
      kDistro.pretty_name.empty() ? kDistro.id : kDistro.pretty_name));
  packages_value_->setText(QString::number(kPackages.size()));
  kernel_value_->setText(kKernel.empty() ? QStringLiteral("n/a")
                                         : QString::fromStdString(kKernel));
  arch_value_->setText(kCpu.architecture.empty()
                           ? QStringLiteral("n/a")
                           : QString::fromStdString(kCpu.architecture));
  shell_value_->setText(QString::fromStdString(kShell));
  uptime_value_->setText(QString::fromStdString(HostInfo::GetUptime()));
}

void DashboardPage::RefreshGpu() {
  const GpuInfo kGpu = GpuMonitor::GetGpuInfo();
  gpu_sub_->setText(kGpu.driver.empty()
                        ? QStringLiteral("n/a")
                        : QString::fromStdString(kGpu.driver).toUpper());
  gpu_util_->setText(
      kGpu.available ? QStringLiteral("%1%").arg(kGpu.util_percent, 0, 'f', 0)
                     : QStringLiteral("n/a"));
  gpu_vram_->setText(kGpu.vram_percent < 0 ? QStringLiteral("n/a")
                                           : QStringLiteral("%1%").arg(
                                                 kGpu.vram_percent, 0, 'f', 0));
  gpu_gtt_->setText(kGpu.gtt_percent < 0 ? QStringLiteral("n/a")
                                         : QStringLiteral("%1%").arg(
                                               kGpu.gtt_percent, 0, 'f', 0));
  gpu_temp_->setText(kGpu.temp_c < 0
                         ? QStringLiteral("n/a")
                         : QStringLiteral("%1°C").arg(kGpu.temp_c, 0, 'f', 0));
  gpu_clock_->setText(kGpu.clock_mhz < 0 ? QStringLiteral("n/a")
                                         : QStringLiteral("%1 MHz").arg(
                                               kGpu.clock_mhz, 0, 'f', 0));

  if (kGpu.available && gpu_heat_tick_++ % kHeatSampleEvery == 0) {
    // -1 rows (absent vram/gtt sensors) stay n/a cells, never zero.
    gpu_history_.push_back({
        kGpu.util_percent,
        kGpu.vram_percent,
        kGpu.gtt_percent,
    });
    if (gpu_history_.size() > kHeatCols) {
      gpu_history_.erase(gpu_history_.begin());
    }
  }
  gpu_heat_->SetCells(BuildHeatCells(gpu_history_, 3));
}

void DashboardPage::SetLegend(QLabel* label, double value) {
  label->setText(QString::number(value, 'f', 2));
}

void DashboardPage::ShowCpuDetail() {
  const tauriel::CpuStaticInfo kStatic = CpuMonitor::GetCpuStaticInfo();
  const std::vector<tauriel::CpuTemperature> kTemps =
      SensorReader::GetCpuTemperature();
  const tauriel::ThrottlingInfo kThrottle = CpuMonitor::GetThrottling();
  const LoadAverage kLoad = CpuMonitor::GetLoad();
  const std::vector<double> kFreqs = CpuMonitor::GetPerCoreFrequency();
  const std::vector<double> kCores = cpu_.GetPerCoreUsage();

  auto* dialog = new QDialog(this);
  dialog->setObjectName(QStringLiteral("cpuDetail"));
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowModality(Qt::ApplicationModal);
  dialog->resize(640, 500);
  dialog->setMinimumSize(480, 320);

  auto* main_layout = new QVBoxLayout(dialog);

  auto* table = new QTableWidget(dialog);
  table->setObjectName(QStringLiteral("cpuDetailTable"));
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

  add_row(tr("MODEL"), QString::fromStdString(kStatic.model));
  add_row(tr("VENDOR"), QString::fromStdString(kStatic.vendor));
  add_row(tr("ARCHITECTURE"), QString::fromStdString(kStatic.architecture));
  add_row(tr("MAX FREQUENCY"),
          kStatic.max_freq_mhz > 0
              ? QStringLiteral("%1 MHz").arg(kStatic.max_freq_mhz)
              : tr("(not available)"));
  QString temp_value;
  if (kTemps.empty()) {
    temp_value = tr("(not available)");
  } else {
    QStringList parts;
    for (const tauriel::CpuTemperature& t : kTemps) {
      parts.append(QStringLiteral("%1 %2°C")
                       .arg(QString::fromStdString(t.label))
                       .arg(t.celsius, 0, 'f', 1));
    }
    temp_value = parts.join(QStringLiteral(", "));
  }
  add_row(tr("TEMPERATURE"), temp_value);
  add_row(tr("THROTTLING"), kThrottle.available
                                ? QString::number(kThrottle.count)
                                : tr("(not available)"));
  add_row(tr("LOAD (1M/5M/15M)"), QStringLiteral("%1 / %2 / %3")
                                      .arg(kLoad.m1, 0, 'f', 2)
                                      .arg(kLoad.m5, 0, 'f', 2)
                                      .arg(kLoad.m15, 0, 'f', 2));
  // 2:1 lifts Temperature above the fold; Throttling/Load scroll (same UX
  // as the process dialog). Rows are tall at 45px, so every row above the
  // fold has to be earned by stretch.
  main_layout->addWidget(table, 2);

  auto* core_table = new QTableWidget(dialog);
  core_table->setObjectName(QStringLiteral("cpuCoreTable"));
  core_table->setColumnCount(3);
  core_table->setHorizontalHeaderLabels({
      tr("CORE"),
      tr("USAGE"),
      tr("FREQUENCY"),
  });
  core_table->setShowGrid(true);
  core_table->verticalHeader()->setVisible(false);
  core_table->setAlternatingRowColors(true);
  core_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  core_table->horizontalHeader()->setSectionResizeMode(
      0, QHeaderView::ResizeToContents);
  core_table->horizontalHeader()->setSectionResizeMode(
      1, QHeaderView::ResizeToContents);
  core_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
  for (std::size_t i = 0; i < kCores.size(); ++i) {
    const int kRow = core_table->rowCount();
    core_table->insertRow(kRow);
    core_table->setItem(kRow, 0, new QTableWidgetItem(tr("CORE %1").arg(i)));
    core_table->setItem(
        kRow, 1,
        new QTableWidgetItem(QStringLiteral("%1%").arg(kCores[i], 0, 'f', 1)));
    core_table->setItem(kRow, 2,
                        new QTableWidgetItem(
                            i < kFreqs.size() ? QStringLiteral("%1 MHz").arg(
                                                    static_cast<int>(kFreqs[i]))
                                              : QStringLiteral("(n/a)")));
  }
  main_layout->addWidget(core_table, 1);

  auto* footer = new QHBoxLayout;
  auto* close_btn = new QPushButton(tr("CLOSE"));
  close_btn->setObjectName(QStringLiteral("cpuDetailClose"));
  connect(close_btn, &QPushButton::clicked, dialog, &QDialog::close);
  footer->addStretch(1);
  footer->addWidget(close_btn);
  main_layout->addLayout(footer);

  // Same lesson as the process dialog: measure wraps only after show(), when
  // the stretch column has its final width.
  dialog->show();
  table->resizeRowsToContents();
  core_table->resizeRowsToContents();
}

void DashboardPage::ShowNetDetail() {
  const tauriel::NetStaticInfo kNet =
      NetworkMonitor::GetNetStaticInfo(net_iface_name_);

  auto* dialog = new QDialog(this);
  dialog->setObjectName(QStringLiteral("netDetail"));
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowModality(Qt::ApplicationModal);
  dialog->resize(860, 620);
  dialog->setMinimumSize(640, 400);

  auto* main_layout = new QVBoxLayout(dialog);

  QString status_text;
  if (!net_route_.available) {
    status_text = QStringLiteral("n/a");
  } else if (net_route_.connected) {
    status_text = tr("CONNECTED");
  } else {
    status_text = tr("DISCONNECTED");
  }
  QString summary = tr("CONNECTION") + QStringLiteral(": ") + status_text;
  if (net_route_.available && net_route_.connected) {
    if (!net_route_.interface.empty()) {
      summary +=
          QStringLiteral(" · ") + QString::fromStdString(net_route_.interface);
    }
    if (!net_route_.gateway.empty()) {
      summary +=
          QStringLiteral(" · ") + QString::fromStdString(net_route_.gateway);
    }
  }
  auto* status_label = new QLabel(summary, dialog);
  status_label->setObjectName(QStringLiteral("netConnectionStatus"));
  status_label->setWordWrap(true);
  main_layout->addWidget(status_label);

  // Absent sysfs fields stay (not available), never an empty cell.
  auto avail = [](const std::string& v) {
    return v.empty() ? tr("(not available)") : QString::fromStdString(v);
  };

  auto* ifaces_table = new QTableWidget(dialog);
  ifaces_table->setObjectName(QStringLiteral("netInterfacesTable"));
  ifaces_table->setColumnCount(7);
  ifaces_table->setHorizontalHeaderLabels({
      tr("INTERFACE"),
      tr("STATE"),
      tr("IP ADDRESS"),
      tr("Download"),
      tr("Upload"),
      tr("RX TOTAL"),
      tr("TX TOTAL"),
  });
  ifaces_table->setShowGrid(true);
  ifaces_table->verticalHeader()->setVisible(false);
  ifaces_table->setAlternatingRowColors(true);
  ifaces_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  ifaces_table->setWordWrap(true);
  ifaces_table->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  ifaces_table->horizontalHeader()->setSectionResizeMode(
      0, QHeaderView::ResizeToContents);
  ifaces_table->horizontalHeader()->setSectionResizeMode(
      1, QHeaderView::ResizeToContents);
  ifaces_table->horizontalHeader()->setSectionResizeMode(2,
                                                         QHeaderView::Stretch);
  for (int col = 3; col < 7; ++col) {
    ifaces_table->horizontalHeader()->setSectionResizeMode(
        col, QHeaderView::ResizeToContents);
  }
  for (const NetInterfaceInfo& row : net_interfaces_) {
    const int kRow = ifaces_table->rowCount();
    ifaces_table->insertRow(kRow);
    ifaces_table->setItem(
        kRow, 0, new QTableWidgetItem(QString::fromStdString(row.interface)));
    const QString kState =
        row.operstate.empty() ? tr("(not available)")
                              : QString::fromStdString(row.operstate).toUpper();
    ifaces_table->setItem(kRow, 1, new QTableWidgetItem(kState));
    QString addresses;
    for (const std::string& addr : row.addresses) {
      if (!addresses.isEmpty()) {
        addresses += QStringLiteral(", ");
      }
      addresses += QString::fromStdString(addr);
    }
    ifaces_table->setItem(
        kRow, 2,
        new QTableWidgetItem(addresses.isEmpty() ? tr("(not available)")
                                                 : addresses));
    ifaces_table->setItem(kRow, 3,
                          new QTableWidgetItem(QStringLiteral("%1 MB/s").arg(
                              row.rx_mb_s, 0, 'f', 1)));
    ifaces_table->setItem(kRow, 4,
                          new QTableWidgetItem(QStringLiteral("%1 MB/s").arg(
                              row.tx_mb_s, 0, 'f', 1)));
    ifaces_table->setItem(kRow, 5,
                          new QTableWidgetItem(FormatNetBytes(row.rx_bytes)));
    ifaces_table->setItem(kRow, 6,
                          new QTableWidgetItem(FormatNetBytes(row.tx_bytes)));
  }
  main_layout->addWidget(ifaces_table, 1);

  auto* table = new QTableWidget(dialog);
  table->setObjectName(QStringLiteral("netDetailTable"));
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

  auto add_row = [table, &avail](const QString& key, const std::string& value) {
    const int kRow = table->rowCount();
    table->insertRow(kRow);
    table->setItem(kRow, 0, new QTableWidgetItem(key));
    table->setItem(kRow, 1, new QTableWidgetItem(avail(value)));
  };

  add_row(tr("INTERFACE"), kNet.interface);
  add_row(tr("DRIVER"), kNet.driver);
  add_row(tr("TYPE"), kNet.type);
  add_row(tr("BUS"), kNet.bus);
  add_row(tr("VENDOR ID"), kNet.vendor_id);
  add_row(tr("DEVICE ID"), kNet.device_id);
  add_row(tr("MAC"), kNet.mac);
  add_row(tr("MTU"), kNet.mtu);
  add_row(tr("OPERSTATE"), kNet.operstate);
  add_row(tr("SPEED"), kNet.speed);
  add_row(tr("DUPLEX"), kNet.duplex);
  main_layout->addWidget(table, 1);

  auto* footer = new QHBoxLayout;
  auto* close_btn = new QPushButton(tr("CLOSE"));
  close_btn->setObjectName(QStringLiteral("netDetailClose"));
  connect(close_btn, &QPushButton::clicked, dialog, &QDialog::close);
  footer->addStretch(1);
  footer->addWidget(close_btn);
  main_layout->addLayout(footer);

  // Same lesson as the CPU dialog: measure wraps only after show().
  dialog->show();
  ifaces_table->resizeRowsToContents();
  table->resizeRowsToContents();
}

}  // namespace tauriel