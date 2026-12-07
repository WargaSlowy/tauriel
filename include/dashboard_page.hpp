#ifndef TAURIEL_DASHBOARD_PAGE_HPP
#define TAURIEL_DASHBOARD_PAGE_HPP

#include <QGridLayout>
#include <QLabel>
#include <QWidget>
#include <deque>
#include <vector>

#include "chart.hpp"
#include "system_info.hpp"

namespace tauriel {

class DashboardPage : public QWidget {
 public:
  explicit DashboardPage(QWidget* parent = nullptr);
  void Refresh();
  void SetCompact(bool compact);

 private:
  QGridLayout* BuildTopRow();
  QGridLayout* BuildMiddleRow();
  QGridLayout* BuildBottomRow();

  void RefreshCpu();
  void RefreshMemory();
  void RefreshStorage();
  void RefreshNetwork();
  void RefreshDiskIo();
  void ShowCpuDetail();
  [[nodiscard]] std::vector<std::vector<double>> BuildHeatCells(
      std::size_t rows) const;
  static void SetLegend(QLabel* label, double value);

  SystemInfo info_;

  std::deque<double> cpu_history_;
  std::deque<double> net_rx_history_;
  std::deque<double> net_tx_history_;
  std::deque<double> disk_read_history_;
  std::deque<double> disk_write_history_;
  std::vector<std::vector<double>> core_history_;
  int heat_tick_ = 0;

  QLabel* cpu_value_ = nullptr;
  QLabel* cpu_temp_ = nullptr;
  QLabel* cpu_throttle_ = nullptr;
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

  AreaChart* cpu_chart_ = nullptr;
  AreaChart* net_chart_ = nullptr;
  AreaChart* disk_chart_ = nullptr;
  HeatmapGrid* core_heat_ = nullptr;
  DonutChart* donut_ = nullptr;
  HairBar* hair_ = nullptr;
};

}  // namespace tauriel

#endif  // TAURIEL_DASHBOARD_PAGE_HPP