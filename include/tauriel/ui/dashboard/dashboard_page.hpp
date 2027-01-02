#ifndef TAURIEL_DASHBOARD_PAGE_HPP
#define TAURIEL_DASHBOARD_PAGE_HPP

#include <QComboBox>
#include <QGridLayout>
#include <QLabel>
#include <QWidget>
#include <array>
#include <deque>
#include <map>
#include <vector>

#include "tauriel/monitoring/cpu/cpu_monitor.hpp"
#include "tauriel/monitoring/network/network_monitor.hpp"
#include "tauriel/ui/dashboard/chart.hpp"

namespace tauriel {

class DashboardPage : public QWidget {
  Q_OBJECT

 public:
  explicit DashboardPage(QWidget* parent = nullptr);
  void Refresh();
  void SetCompact(bool compact);
  // Rebuilds the page content so every label re-evaluates tr() under the
  // newly installed translator, then re-applies compact state and
  // re-renders values. Member state (histories, monitors) survives.
  void Retranslate();

 private:
  void Build();
  QGridLayout* BuildTopRow();
  QGridLayout* BuildMiddleRow();
  QGridLayout* BuildBottomRow();

  void RefreshCpu();
  void RefreshMemory();
  void RefreshStorage();
  void RefreshNetwork();
  void UpdateNetworkDisplay();
  void RefreshGpu();
  void RefreshPower();
  void RefreshSystem();
  void ShowCpuDetail();
  void ShowNetDetail();
  [[nodiscard]] static std::vector<std::vector<double>> BuildHeatCells(
      const std::vector<std::vector<double>>& history, std::size_t rows);
  static void SetLegend(QLabel* label, double value);

  CpuMonitor cpu_;
  NetworkMonitor network_;

  std::string net_iface_name_;  // last charted interface, feeds the dialog
  std::map<std::string, std::deque<double>> net_rx_histories_;
  std::map<std::string, std::deque<double>> net_tx_histories_;
  std::vector<NetInterfaceInfo> net_interfaces_;
  NetConnectionStatus net_route_;
  std::deque<double> cpu_history_;
  std::vector<std::vector<double>> core_history_;
  std::vector<std::vector<double>> gpu_history_;
  int heat_tick_ = 0;
  int gpu_heat_tick_ = 0;

  QLabel* cpu_value_ = nullptr;
  QLabel* cpu_meta_ = nullptr;
  QLabel* cpu_now_ = nullptr;
  QLabel* cpu_avg_ = nullptr;
  QLabel* cpu_peak_ = nullptr;
  QLabel* cpu_model_ = nullptr;
  QLabel* cpu_temp_ = nullptr;
  QLabel* cpu_throttle_ = nullptr;
  QLabel* cpu_freq_ = nullptr;
  QLabel* cpu_power_ = nullptr;
  QLabel* cpu_temp_name_ = nullptr;
  QLabel* cpu_throttle_name_ = nullptr;
  QLabel* cpu_freq_name_ = nullptr;
  QLabel* cpu_power_name_ = nullptr;
  QLabel* mem_value_ = nullptr;
  QLabel* mem_meta_ = nullptr;
  QLabel* mem_used_meta_ = nullptr;
  QLabel* mem_cached_meta_ = nullptr;
  QLabel* mem_free_meta_ = nullptr;
  QLabel* disk_value_ = nullptr;
  QLabel* disk_meta_ = nullptr;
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
  QLabel* storage_used_name_ = nullptr;
  QLabel* storage_free_name_ = nullptr;
  QLabel* storage_system_name_ = nullptr;
  QLabel* disk_total_value_ = nullptr;
  QLabel* disk_used_value_ = nullptr;
  QLabel* disk_free_value_ = nullptr;
  QLabel* disk_type_value_ = nullptr;
  QLabel* network_sub_ = nullptr;
  QLabel* net_type_ = nullptr;
  QLabel* net_state_ = nullptr;
  QLabel* net_speed_ = nullptr;
  QLabel* net_conn_ = nullptr;
  QLabel* rx_value_ = nullptr;
  QLabel* tx_value_ = nullptr;
  QLabel* rx_name_ = nullptr;
  QLabel* tx_name_ = nullptr;
  QLabel* system_sub_ = nullptr;
  QLabel* distro_value_ = nullptr;
  QLabel* packages_value_ = nullptr;
  QLabel* kernel_value_ = nullptr;
  QLabel* arch_value_ = nullptr;
  QLabel* shell_value_ = nullptr;
  QLabel* uptime_value_ = nullptr;
  QLabel* gpu_sub_ = nullptr;
  QLabel* gpu_util_ = nullptr;
  QLabel* gpu_vram_ = nullptr;
  QLabel* gpu_gtt_ = nullptr;
  QLabel* gpu_temp_ = nullptr;
  QLabel* gpu_clock_ = nullptr;
  QLabel* gpu_power_ = nullptr;
  QLabel* gpu_util_name_ = nullptr;
  QLabel* gpu_vram_name_ = nullptr;
  QLabel* gpu_gtt_name_ = nullptr;
  QLabel* gpu_temp_name_ = nullptr;
  QLabel* gpu_clock_name_ = nullptr;
  QLabel* gpu_power_name_ = nullptr;
  QLabel* power_battery_value_ = nullptr;
  QLabel* power_battery_state_ = nullptr;
  QLabel* power_battery_metrics_ = nullptr;
  QLabel* power_battery_energy_ = nullptr;
  QLabel* power_dc_state_ = nullptr;
  QLabel* power_dc_metrics_ = nullptr;

  QComboBox* net_select_ = nullptr;
  QGridLayout* top_row_ = nullptr;
  QGridLayout* middle_row_ = nullptr;
  QGridLayout* bottom_row_ = nullptr;
  QGridLayout* storage_stats_grid_ = nullptr;
  QGridLayout* net_meta_grid_ = nullptr;
  QWidget* net_meta_type_ = nullptr;
  QWidget* net_meta_state_ = nullptr;
  QWidget* net_meta_speed_ = nullptr;
  QWidget* net_meta_conn_ = nullptr;
  AreaChart* cpu_chart_ = nullptr;
  AreaChart* net_chart_ = nullptr;
  HeatmapGrid* core_heat_ = nullptr;
  HeatmapGrid* gpu_heat_ = nullptr;
  DonutChart* donut_ = nullptr;
  HairBar* hair_ = nullptr;
  bool compact_ = false;
};

}  // namespace tauriel

#endif  // TAURIEL_DASHBOARD_PAGE_HPP
