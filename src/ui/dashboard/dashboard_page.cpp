#include "tauriel/ui/dashboard/dashboard_page.hpp"

#include <QBoxLayout>
#include <QComboBox>
#include <QDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStringList>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <array>
#include <cmath>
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
#include "tauriel/monitoring/power/power_monitor.hpp"
#include "tauriel/monitoring/storage/storage_monitor.hpp"
#include "tauriel/ui/widgets/card.hpp"

namespace tauriel {

namespace {

constexpr std::size_t kCpuHistory = 60;   // 5 min at the 5 s refresh cadence
constexpr std::size_t kNetHistory = 720;  // 1 h at the 5 s refresh cadence
constexpr std::size_t kHeatCols = 24;
constexpr int kHeatSampleEvery = 1;  // refreshes per column (5 s timer)

// Full-mode card chrome keeps the original spacious geometry.
constexpr int kFullCardMarginH = 16;
constexpr int kFullCardMarginTop = 14;
constexpr int kFullCardMarginBottom = 16;
constexpr int kFullCardSpacing = 12;
constexpr int kFullPageSpacing = 14;
constexpr int kFullGridSpacing = 14;
constexpr int kFullHeaderSpacing = 2;
constexpr int kFullLegendPairSpacing = 6;
constexpr int kFullLegendGridSpacing = 8;
constexpr int kFullPowerSectionMarginH = 8;
constexpr int kFullPowerSectionMarginV = 5;
constexpr int kFullPowerSectionSpacing = 2;
constexpr int kFullNetMetaSpacingH = 20;
constexpr int kFullNetMetaSpacingV = 2;
constexpr int kFullChartCpu = 150;
constexpr int kFullChartNet = 110;
constexpr int kFullHeatCell = 14;
constexpr int kFullHeatGap = 3;
constexpr int kFullHairHeight = 48;
constexpr int kFullDonutSide = 96;
constexpr int kFullStorageStatsSpacingH = 14;
constexpr int kFullStorageStatsSpacingV = 8;

// Compact keeps every label but tightens geometry to the 900x720 floor.
constexpr int kCompactCardMarginH = 8;
constexpr int kCompactCardMarginTop = 6;
constexpr int kCompactCardMarginBottom = 8;
constexpr int kCompactCardSpacing = 5;
constexpr int kCompactPageSpacing = 6;
constexpr int kCompactGridSpacing = 8;
constexpr int kCompactHeaderSpacing = 4;
constexpr int kCompactLegendPairSpacing = 1;
constexpr int kCompactLegendGridSpacing = 6;
constexpr int kCompactPowerSectionMarginH = 6;
constexpr int kCompactPowerSectionMarginV = 3;
constexpr int kCompactPowerSectionSpacing = 1;
constexpr int kCompactNetMetaSpacingH = 8;
constexpr int kCompactNetMetaSpacingV = 4;
constexpr int kCompactChartCpu = 60;
constexpr int kCompactChartNet = 60;
constexpr int kCompactHeatCell = 8;
constexpr int kCompactHeatGap = 1;
constexpr int kCompactHairHeight = 32;
constexpr int kCompactDonutSide = 74;
constexpr int kCompactStorageStatsSpacingH = 8;
constexpr int kCompactStorageStatsSpacingV = 4;
constexpr int kStatColumnSpacing = 2;
constexpr int kLegendGridVerticalSpacing = 4;
constexpr int kCompactLegendGridVerticalSpacing = 1;

void SetLayoutSpacing(QLayout* layout, int spacing) {
  if (layout != nullptr && layout->spacing() != spacing) {
    layout->setSpacing(spacing);
  }
}

void SetGridSpacing(QGridLayout* grid, int horizontal, int vertical) {
  if (grid == nullptr) {
    return;
  }
  if (grid->horizontalSpacing() != horizontal) {
    grid->setHorizontalSpacing(horizontal);
  }
  if (grid->verticalSpacing() != vertical) {
    grid->setVerticalSpacing(vertical);
  }
}

void PlaceInGrid(QGridLayout* grid, QWidget* widget, int row, int column) {
  if (grid == nullptr || widget == nullptr) {
    return;
  }
  const int kIndex = grid->indexOf(widget);
  if (kIndex >= 0) {
    int current_row = -1;
    int current_column = -1;
    int row_span = 0;
    int column_span = 0;
    grid->getItemPosition(kIndex, &current_row, &current_column, &row_span,
                          &column_span);
    if (current_row == row && current_column == column) {
      return;
    }
    grid->removeWidget(widget);
  }
  grid->addWidget(widget, row, column);
}

QGridLayout* MakeLegendGrid() {
  auto* grid = new QGridLayout;
  grid->setObjectName(QStringLiteral("legendGrid"));
  grid->setContentsMargins(0, 0, 0, 0);
  grid->setHorizontalSpacing(kFullLegendGridSpacing);
  grid->setVerticalSpacing(kLegendGridVerticalSpacing);
  return grid;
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

QLabel* AddStat(QHBoxLayout* row, const QString& key,
                QLabel** detail_out = nullptr) {
  auto* column = new QVBoxLayout;
  column->setSpacing(kStatColumnSpacing);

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

QLabel* AddGridStat(QGridLayout* grid, int column, const QString& key) {
  auto* cell = new QWidget;
  cell->setObjectName(QStringLiteral("statCell"));
  auto* column_layout = new QVBoxLayout(cell);
  column_layout->setContentsMargins(0, 0, 0, 0);
  column_layout->setSpacing(kStatColumnSpacing);

  auto* label = new QLabel(key.toUpper());
  label->setObjectName("statKey");
  column_layout->addWidget(label);

  auto* value = new QLabel(QStringLiteral("0%"));
  value->setObjectName("statValue");
  column_layout->addWidget(value);

  grid->addWidget(cell, 0, column);
  return value;
}

QWidget* AddNetMetaEntry(QGridLayout* grid, int row, int column,
                         const QString& key, QLabel** out) {
  auto* entry = new QWidget;
  entry->setObjectName(QStringLiteral("netMetaEntry"));
  auto* column_layout = new QVBoxLayout(entry);
  column_layout->setContentsMargins(0, 0, 0, 0);
  column_layout->setSpacing(kStatColumnSpacing);

  auto* key_label = new QLabel(key.toUpper());
  key_label->setObjectName("statKey");
  column_layout->addWidget(key_label);

  auto* value = new QLabel(QStringLiteral("n/a"));
  value->setObjectName("statMetaValue");
  column_layout->addWidget(value);

  grid->addWidget(entry, row, column);
  *out = value;
  return entry;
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

QLabel* AddLegendPair(QGridLayout* grid, int column, const QString& name,
                      QLabel** name_out = nullptr) {
  auto* pair = new QWidget;
  pair->setObjectName(QStringLiteral("legendPair"));
  auto* pair_layout = new QBoxLayout(QBoxLayout::LeftToRight, pair);
  pair_layout->setContentsMargins(0, 0, 0, 0);
  pair_layout->setSpacing(kFullLegendPairSpacing);

  auto* label = new QLabel(name.toUpper());
  label->setObjectName("legend");
  label->setMinimumWidth(label->fontMetrics().horizontalAdvance(name));
  pair_layout->addWidget(label);
  if (name_out != nullptr) {
    *name_out = label;
  }

  auto* value = new QLabel(QStringLiteral("0"));
  value->setObjectName("legendValue");
  pair_layout->addWidget(value);
  grid->addWidget(pair, 0, column);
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

QString FormatNetRate(double mb_s) {
  return FormatChartNumber(mb_s) + QStringLiteral(" MB/s");
}

using MetricFormatter = std::string (*)(double);

[[nodiscard]] bool HasMetric(double value) {
  return std::isfinite(value) && value >= 0.0;
}

void AppendMetric(QStringList* parts, double value, MetricFormatter format) {
  if (!HasMetric(value)) {
    return;
  }
  parts->append(QString::fromStdString(format(value)));
}

[[nodiscard]] QString JoinMetrics(const QStringList& parts) {
  return parts.isEmpty() ? QStringLiteral("n/a")
                         : parts.join(QStringLiteral(" · "));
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
  layout->setSpacing(kFullPageSpacing);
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

static void ApplyCardCompactChrome(QWidget* card, const QMargins& card_margins,
                                   int card_spacing,
                                   QBoxLayout::Direction title_direction,
                                   int header_spacing) {
  QLayout* body = card->layout();
  if (body == nullptr) {
    return;
  }
  if (body->contentsMargins() != card_margins) {
    body->setContentsMargins(card_margins);
  }
  SetLayoutSpacing(body, card_spacing);

  QLayoutItem* header_item = body->itemAt(0);
  auto* header = header_item == nullptr
                     ? nullptr
                     : qobject_cast<QBoxLayout*>(header_item->layout());
  QLayoutItem* titles_item = header == nullptr ? nullptr : header->itemAt(0);
  auto* titles = titles_item == nullptr
                     ? nullptr
                     : qobject_cast<QBoxLayout*>(titles_item->layout());
  if (titles == nullptr) {
    return;
  }
  if (titles->direction() != title_direction) {
    titles->setDirection(title_direction);
  }
  SetLayoutSpacing(titles, header_spacing);
}

// NOLINTNEXTLINE(readability-function-cognitive-complexity)
void DashboardPage::SetCompact(bool compact) {
  compact_ = compact;

  // Compact tightens geometry only: every label stays visible and complete.
  const QMargins kCardMargins =
      compact ? QMargins(kCompactCardMarginH, kCompactCardMarginTop,
                         kCompactCardMarginH, kCompactCardMarginBottom)
              : QMargins(kFullCardMarginH, kFullCardMarginTop, kFullCardMarginH,
                         kFullCardMarginBottom);
  const int kCardSpacing = compact ? kCompactCardSpacing : kFullCardSpacing;
  const auto kTitleDirection =
      compact ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom;
  const int kHeaderSpacing =
      compact ? kCompactHeaderSpacing : kFullHeaderSpacing;
  const int kGridSpacing = compact ? kCompactGridSpacing : kFullGridSpacing;
  const int kLegendPairSpacing =
      compact ? kCompactLegendPairSpacing : kFullLegendPairSpacing;
  const int kLegendGridSpacing =
      compact ? kCompactLegendGridSpacing : kFullLegendGridSpacing;
  const int kLegendGridVSpacing =
      compact ? kCompactLegendGridVerticalSpacing : kLegendGridVerticalSpacing;
  const QMargins kSectionMargins =
      compact
          ? QMargins(kCompactPowerSectionMarginH, kCompactPowerSectionMarginV,
                     kCompactPowerSectionMarginH, kCompactPowerSectionMarginV)
          : QMargins(kFullPowerSectionMarginH, kFullPowerSectionMarginV,
                     kFullPowerSectionMarginH, kFullPowerSectionMarginV);
  const int kPowerSectionSpacing =
      compact ? kCompactPowerSectionSpacing : kFullPowerSectionSpacing;

  for (QWidget* card : findChildren<QWidget*>(QStringLiteral("card"))) {
    ApplyCardCompactChrome(card, kCardMargins, kCardSpacing, kTitleDirection,
                           kHeaderSpacing);
  }

  for (QLabel* sub : findChildren<QLabel*>(QStringLiteral("cardSub"))) {
    if (sub->wordWrap() != compact) {
      sub->setWordWrap(compact);
    }
  }

  SetLayoutSpacing(layout(), compact ? kCompactPageSpacing : kFullPageSpacing);
  SetGridSpacing(top_row_, kGridSpacing, kGridSpacing);
  SetGridSpacing(middle_row_, kGridSpacing, kGridSpacing);
  SetGridSpacing(bottom_row_, kGridSpacing, kGridSpacing);
  SetGridSpacing(
      storage_stats_grid_,
      compact ? kCompactStorageStatsSpacingH : kFullStorageStatsSpacingH,
      compact ? kCompactStorageStatsSpacingV : kFullStorageStatsSpacingV);
  SetGridSpacing(net_meta_grid_,
                 compact ? kCompactNetMetaSpacingH : kFullNetMetaSpacingH,
                 compact ? kCompactNetMetaSpacingV : kFullNetMetaSpacingV);

  for (QWidget* pair : findChildren<QWidget*>(QStringLiteral("legendPair"))) {
    auto* pair_layout = qobject_cast<QBoxLayout*>(pair->layout());
    if (pair_layout == nullptr) {
      continue;
    }
    const auto kDirection =
        compact ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight;
    if (pair_layout->direction() != kDirection) {
      pair_layout->setDirection(kDirection);
    }
    SetLayoutSpacing(pair_layout, kLegendPairSpacing);
  }
  for (QGridLayout* legend :
       findChildren<QGridLayout*>(QStringLiteral("legendGrid"))) {
    SetGridSpacing(legend, kLegendGridSpacing, kLegendGridVSpacing);
  }

  const auto kPowerSections =
      findChildren<QWidget*>(QStringLiteral("powerBatterySection")) +
      findChildren<QWidget*>(QStringLiteral("powerDcInSection"));
  for (QWidget* section : kPowerSections) {
    QLayout* section_layout = section->layout();
    if (section_layout == nullptr) {
      continue;
    }
    if (section_layout->contentsMargins() != kSectionMargins) {
      section_layout->setContentsMargins(kSectionMargins);
    }
    SetLayoutSpacing(section_layout, kPowerSectionSpacing);
  }

  const int kNetMetaRowSpeed = compact ? 1 : 0;
  const int kNetMetaColSpeed = compact ? 0 : 2;
  const int kNetMetaRowConn = compact ? 1 : 0;
  const int kNetMetaColConn = compact ? 1 : 3;
  PlaceInGrid(net_meta_grid_, net_meta_type_, 0, 0);
  PlaceInGrid(net_meta_grid_, net_meta_state_, 0, 1);
  PlaceInGrid(net_meta_grid_, net_meta_speed_, kNetMetaRowSpeed,
              kNetMetaColSpeed);
  PlaceInGrid(net_meta_grid_, net_meta_conn_, kNetMetaRowConn, kNetMetaColConn);

  cpu_chart_->SetMinHeight(compact ? kCompactChartCpu : kFullChartCpu);
  net_chart_->SetMinHeight(compact ? kCompactChartNet : kFullChartNet);
  core_heat_->SetCellSize(compact ? kCompactHeatCell : kFullHeatCell,
                          compact ? kCompactHeatGap : kFullHeatGap);
  gpu_heat_->SetCellSize(compact ? kCompactHeatCell : kFullHeatCell,
                         compact ? kCompactHeatGap : kFullHeatGap);

  const int kHairHeight = compact ? kCompactHairHeight : kFullHairHeight;
  if (hair_->minimumHeight() != kHairHeight ||
      hair_->maximumHeight() != kHairHeight) {
    hair_->setFixedHeight(kHairHeight);
  }
  donut_->SetMinSide(compact ? kCompactDonutSide : kFullDonutSide);
}

void DashboardPage::Refresh() {
  RefreshCpu();
  RefreshMemory();
  RefreshStorage();
  RefreshNetwork();
  RefreshSystem();
  RefreshGpu();
  RefreshPower();

  const LoadAverage kLoad = CpuMonitor::GetLoad();
  SetLegend(load1_, kLoad.m1);
  SetLegend(load5_, kLoad.m5);
  SetLegend(load15_, kLoad.m15);
}

QGridLayout* DashboardPage::BuildTopRow() {
  auto* row = new QGridLayout;
  top_row_ = row;
  row->setHorizontalSpacing(kFullGridSpacing);
  row->setVerticalSpacing(kFullGridSpacing);
  row->setColumnStretch(0, 1);
  row->setColumnStretch(1, 1);
  row->setColumnStretch(2, 1);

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

  auto* load_grid = MakeLegendGrid();
  load1_ = AddLegendPair(load_grid, 0, QStringLiteral("1m"));
  load5_ = AddLegendPair(load_grid, 1, QStringLiteral("5m"));
  load15_ = AddLegendPair(load_grid, 2, QStringLiteral("15m"));
  load_grid->setColumnStretch(3, 1);
  resources.body->addLayout(load_grid);
  row->addWidget(resources.widget, 0, 1);

  auto power = MakeCard(tr("Power"), tr("battery & dc in"), this);

  auto* battery_section = new QWidget;
  battery_section->setObjectName(QStringLiteral("powerBatterySection"));
  battery_section->setAttribute(Qt::WA_StyledBackground, true);
  auto* battery_layout = new QVBoxLayout(battery_section);
  battery_layout->setContentsMargins(
      kFullPowerSectionMarginH, kFullPowerSectionMarginV,
      kFullPowerSectionMarginH, kFullPowerSectionMarginV);
  battery_layout->setSpacing(kFullPowerSectionSpacing);

  // Keep the title and state on one line so the three top-row cards stay
  // within the dashboard's minimum-height budget at full and compact sizes.
  auto* battery_header = new QHBoxLayout;
  battery_header->setSpacing(6);
  auto* battery_title = new QLabel(tr("Battery").toUpper());
  battery_title->setObjectName(QStringLiteral("powerSectionTitle"));
  battery_header->addWidget(battery_title);
  battery_header->addStretch(1);
  power_battery_state_ = new QLabel(QStringLiteral("n/a"));
  power_battery_state_->setObjectName(QStringLiteral("powerBatteryState"));
  power_battery_state_->setWordWrap(true);
  battery_header->addWidget(power_battery_state_);
  battery_layout->addLayout(battery_header);

  power_battery_value_ = new QLabel(QStringLiteral("n/a"));
  power_battery_value_->setObjectName(QStringLiteral("powerBatteryValue"));
  battery_layout->addWidget(power_battery_value_);

  auto* battery_metrics_row = new QHBoxLayout;
  battery_metrics_row->setSpacing(8);
  power_battery_metrics_ = new QLabel(QStringLiteral("n/a"));
  power_battery_metrics_->setObjectName(QStringLiteral("powerBatteryMetrics"));
  power_battery_metrics_->setWordWrap(true);
  battery_metrics_row->addWidget(power_battery_metrics_, 1);
  power_battery_energy_ = new QLabel(QStringLiteral("n/a"));
  power_battery_energy_->setObjectName(QStringLiteral("powerBatteryEnergy"));
  power_battery_energy_->setWordWrap(true);
  battery_metrics_row->addWidget(power_battery_energy_);
  battery_layout->addLayout(battery_metrics_row);

  auto* dc_section = new QWidget;
  dc_section->setObjectName(QStringLiteral("powerDcInSection"));
  dc_section->setAttribute(Qt::WA_StyledBackground, true);
  auto* dc_layout = new QVBoxLayout(dc_section);
  dc_layout->setContentsMargins(
      kFullPowerSectionMarginH, kFullPowerSectionMarginV,
      kFullPowerSectionMarginH, kFullPowerSectionMarginV);
  dc_layout->setSpacing(kFullPowerSectionSpacing);

  auto* dc_header = new QHBoxLayout;
  dc_header->setSpacing(6);
  auto* dc_title = new QLabel(tr("DC IN").toUpper());
  dc_title->setObjectName(QStringLiteral("powerSectionTitle"));
  dc_header->addWidget(dc_title);
  dc_header->addStretch(1);
  power_dc_state_ = new QLabel(QStringLiteral("n/a"));
  power_dc_state_->setObjectName(QStringLiteral("powerDcState"));
  power_dc_state_->setWordWrap(true);
  dc_header->addWidget(power_dc_state_);
  dc_layout->addLayout(dc_header);

  power_dc_metrics_ = new QLabel(QStringLiteral("n/a"));
  power_dc_metrics_->setObjectName(QStringLiteral("powerDcMetrics"));
  power_dc_metrics_->setWordWrap(true);
  dc_layout->addWidget(power_dc_metrics_);

  power.body->addWidget(battery_section);
  power.body->addWidget(dc_section);
  power.body->addStretch(1);
  row->addWidget(power.widget, 0, 2);

  return row;
}

QGridLayout* DashboardPage::BuildMiddleRow() {
  auto* row = new QGridLayout;
  middle_row_ = row;
  row->setHorizontalSpacing(kFullGridSpacing);
  row->setVerticalSpacing(kFullGridSpacing);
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
  auto* cpu_legend = MakeLegendGrid();
  cpu_temp_ = AddLegendPair(cpu_legend, 0, tr("Temp"), &cpu_temp_name_);
  cpu_throttle_ =
      AddLegendPair(cpu_legend, 1, tr("Throttle"), &cpu_throttle_name_);
  cpu_freq_ = AddLegendPair(cpu_legend, 2, tr("Freq"), &cpu_freq_name_);
  cpu_power_ = AddLegendPair(cpu_legend, 3, tr("Power"), &cpu_power_name_);
  cpu_legend->setColumnStretch(4, 1);
  auto* cpu_detail = new QPushButton(tr("DETAIL"));
  cpu_detail->setObjectName(QStringLiteral("cpuDetailOpen"));
  cpu_detail->setCursor(Qt::PointingHandCursor);
  cpu_detail->setMinimumWidth(cpu_detail->sizeHint().width());
  connect(cpu_detail, &QPushButton::clicked, this,
          &DashboardPage::ShowCpuDetail);
  cpu_legend->addWidget(cpu_detail, 0, 5);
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
  auto* memory_legend = MakeLegendGrid();
  memory_swap_ = AddLegendPair(memory_legend, 0, tr("Swap"));
  memory_buffers_ = AddLegendPair(memory_legend, 1, tr("Buffers"));
  memory_legend->setColumnStretch(2, 1);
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
  storage_stats_grid_ = new QGridLayout;
  storage_stats_grid_->setContentsMargins(0, 0, 0, 0);
  storage_stats_grid_->setHorizontalSpacing(kFullStorageStatsSpacingH);
  storage_stats_grid_->setVerticalSpacing(kFullStorageStatsSpacingV);
  disk_total_value_ = AddGridStat(storage_stats_grid_, 0, tr("Total GB"));
  disk_used_value_ = AddGridStat(storage_stats_grid_, 1, tr("Used GB"));
  disk_free_value_ = AddGridStat(storage_stats_grid_, 2, tr("Free GB"));
  disk_type_value_ = AddGridStat(storage_stats_grid_, 3, tr("Type"));
  storage.body->addLayout(storage_stats_grid_);
  auto* storage_legend = MakeLegendGrid();
  storage_used_ =
      AddLegendPair(storage_legend, 0, tr("Used"), &storage_used_name_);
  storage_free_ =
      AddLegendPair(storage_legend, 1, tr("Free"), &storage_free_name_);
  storage_system_ =
      AddLegendPair(storage_legend, 2, tr("System"), &storage_system_name_);
  storage_legend->setColumnStretch(3, 1);
  storage.body->addLayout(storage_legend);
  row->addWidget(storage.widget, 0, 2);

  return row;
}

QGridLayout* DashboardPage::BuildBottomRow() {
  auto* row = new QGridLayout;
  bottom_row_ = row;
  row->setHorizontalSpacing(kFullGridSpacing);
  row->setVerticalSpacing(kFullGridSpacing);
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
  net_meta_grid_ = new QGridLayout(net_meta);
  net_meta_grid_->setContentsMargins(0, 0, 0, 0);
  net_meta_grid_->setHorizontalSpacing(kFullNetMetaSpacingH);
  net_meta_grid_->setVerticalSpacing(kFullNetMetaSpacingV);
  net_meta_type_ =
      AddNetMetaEntry(net_meta_grid_, 0, 0, tr("TYPE"), &net_type_);
  net_meta_state_ =
      AddNetMetaEntry(net_meta_grid_, 0, 1, tr("OPERSTATE"), &net_state_);
  net_meta_speed_ =
      AddNetMetaEntry(net_meta_grid_, 0, 2, tr("SPEED"), &net_speed_);
  net_meta_conn_ =
      AddNetMetaEntry(net_meta_grid_, 0, 3, tr("CONNECTION"), &net_conn_);
  net_speed_->setObjectName(QStringLiteral("netSpeed"));
  net_conn_->setObjectName(QStringLiteral("netConn"));
  network.body->addWidget(net_meta);
  auto* network_legend = MakeLegendGrid();
  rx_value_ = AddLegendPair(network_legend, 0, tr("Download"), &rx_name_);
  tx_value_ = AddLegendPair(network_legend, 1, tr("Upload"), &tx_name_);
  network_legend->setColumnStretch(2, 1);
  auto* net_detail = new QPushButton(tr("DETAIL"));
  net_detail->setObjectName(QStringLiteral("netDetailOpen"));
  net_detail->setCursor(Qt::PointingHandCursor);
  net_detail->setMinimumWidth(net_detail->sizeHint().width());
  connect(net_detail, &QPushButton::clicked, this,
          &DashboardPage::ShowNetDetail);
  network_legend->addWidget(net_detail, 0, 3);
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
  auto* gpu_legend = MakeLegendGrid();
  gpu_util_ = AddLegendPair(gpu_legend, 0, tr("UTIL"), &gpu_util_name_);
  gpu_vram_ = AddLegendPair(gpu_legend, 1, tr("VRAM"), &gpu_vram_name_);
  gpu_gtt_ = AddLegendPair(gpu_legend, 2, tr("GTT"), &gpu_gtt_name_);
  gpu_temp_ = AddLegendPair(gpu_legend, 3, tr("TEMP"), &gpu_temp_name_);
  gpu_clock_ = AddLegendPair(gpu_legend, 4, tr("CLOCK"), &gpu_clock_name_);
  gpu_power_ = AddLegendPair(gpu_legend, 5, tr("POWER"), &gpu_power_name_);
  gpu_legend->setColumnStretch(6, 1);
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
  const double kCpuPowerW = cpu_.GetPackagePowerWatts();
  cpu_power_->setText(kCpuPowerW >= 0.0
                          ? QString::fromStdString(PowerMonitor::FormatWatts(kCpuPowerW))
                          : QStringLiteral("n/a"));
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
    rx_value_->setText(FormatNetRate(net_info->rx_mb_s));
    tx_value_->setText(FormatNetRate(net_info->tx_mb_s));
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
  const QString kRawName = !kGpu.model.empty()
                               ? QString::fromStdString(kGpu.model)
                               : QString::fromStdString(kGpu.driver);
  const QString kFullName =
      kRawName.isEmpty() ? QStringLiteral("n/a") : kRawName.toUpper();
  QString display_name = kFullName;
  if (display_name.size() > 48) {
    display_name = display_name.left(47) + QStringLiteral("…");
  }
  gpu_sub_->setToolTip(kRawName.isEmpty() ? QString() : kFullName);
  gpu_sub_->setText(display_name);
  gpu_util_->setText(kGpu.util_percent < 0 ? QStringLiteral("n/a")
                                           : QStringLiteral("%1%").arg(
                                                 kGpu.util_percent, 0, 'f', 0));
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
  gpu_power_->setText(kGpu.power_w >= 0.0
                          ? QString::fromStdString(PowerMonitor::FormatWatts(kGpu.power_w))
                          : QStringLiteral("n/a"));

  const bool kHasHeat =
      kGpu.util_percent >= 0 || kGpu.vram_percent >= 0 || kGpu.gtt_percent >= 0;
  if (kHasHeat && gpu_heat_tick_++ % kHeatSampleEvery == 0) {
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

void DashboardPage::RefreshPower() {
  const PowerSnapshot kPower = PowerMonitor::GetPowerInfo();
  const auto kStatusLabel = [](PowerStatus status) -> QString {
    switch (status) {
      case PowerStatus::kCharging:
        return tr("Charging");
      case PowerStatus::kDischarging:
        return tr("Discharging");
      case PowerStatus::kFull:
        return tr("Full");
      case PowerStatus::kNotCharging:
        return tr("Not charging");
      default:
        return tr("Unknown");
    }
  };

  if (!kPower.battery_available) {
    power_battery_value_->setText(QStringLiteral("n/a"));
    power_battery_state_->setText(tr("No battery detected"));
    power_battery_metrics_->setText(QStringLiteral("n/a"));
    power_battery_energy_->setText(QStringLiteral("n/a"));
  } else {
    power_battery_value_->setText(
        kPower.battery_percent < 0
            ? QStringLiteral("n/a")
            : QStringLiteral("%1%").arg(kPower.battery_percent, 0, 'f', 0));
    power_battery_state_->setText(kStatusLabel(kPower.battery_status));

    QStringList battery_metrics;
    AppendMetric(&battery_metrics, kPower.battery_power_w,
                 PowerMonitor::FormatWatts);
    AppendMetric(&battery_metrics, kPower.battery_voltage_v,
                 PowerMonitor::FormatVolts);
    AppendMetric(&battery_metrics, kPower.battery_current_a,
                 PowerMonitor::FormatAmps);
    power_battery_metrics_->setText(JoinMetrics(battery_metrics));

    QStringList battery_energy;
    AppendMetric(&battery_energy, kPower.battery_energy_now_wh,
                 PowerMonitor::FormatWattHours);
    AppendMetric(&battery_energy, kPower.battery_time_remaining_hours,
                 PowerMonitor::FormatRemainingHours);
    power_battery_energy_->setText(JoinMetrics(battery_energy));
  }

  if (kPower.dc_input.available) {
    power_dc_state_->setText(kPower.dc_input.online ? tr("Online")
                                                    : tr("Offline"));
    QStringList dc_metrics;
    AppendMetric(&dc_metrics, kPower.dc_input.voltage_v,
                 PowerMonitor::FormatVolts);
    AppendMetric(&dc_metrics, kPower.dc_input.current_a,
                 PowerMonitor::FormatAmps);
    AppendMetric(&dc_metrics, kPower.dc_input.power_w,
                 PowerMonitor::FormatWatts);
    power_dc_metrics_->setText(JoinMetrics(dc_metrics));
  } else {
    power_dc_state_->setText(tr("No DC input detected"));
    power_dc_metrics_->setText(QStringLiteral("n/a"));
  }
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
                          new QTableWidgetItem(FormatNetRate(row.rx_mb_s)));
    ifaces_table->setItem(kRow, 4,
                          new QTableWidgetItem(FormatNetRate(row.tx_mb_s)));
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
  add_row(tr("SPEED"),
          kNet.speed.empty() ? kNet.speed : kNet.speed + " MBIT/S");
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