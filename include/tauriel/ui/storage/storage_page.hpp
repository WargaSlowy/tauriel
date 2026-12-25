#ifndef TAURIEL_STORAGE_PAGE_HPP
#define TAURIEL_STORAGE_PAGE_HPP

#include <QString>
#include <QWidget>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "tauriel/hardware/disk_health.hpp"
#include "tauriel/hardware/disk_info.hpp"
#include "tauriel/hardware/sensors.hpp"
#include "tauriel/monitoring/storage/storage_monitor.hpp"
#include "tauriel/ui/widgets/card.hpp"

class QComboBox;
class QCompleter;
class QGridLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QStringListModel;
class QTableWidget;
class QThread;
class QTimer;

namespace tauriel {

// The STORAGE section: mounted filesystems from /proc/mounts with sizes
// from statvfs, so detection matches whatever distro runs the kernel.
class StoragePage : public QWidget {
  Q_OBJECT

 public:
  explicit StoragePage(QWidget* parent = nullptr,
                       std::vector<std::string> disks = {});
  ~StoragePage() override;
  void Refresh();
  void Retranslate();
  // Secondary health tile line: NVMe remaining life, ATA SMART marker,
  // or NOT AVAILABLE when no SMART sample could be read.
  static QString HealthDetail(const DiskHealth& health);

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  struct DiskSample {
    std::uint64_t read_sectors = 0;
    std::uint64_t written_sectors = 0;
    std::chrono::steady_clock::time_point time;
    bool primed = false;
  };

  void FitColumns();
  void ScanDirectories();
  void FinishScan(const DirectoryScanResult& result);
  void RenderScanStatus();
  void UpdatePathCompletions();
  void RenderTemperatures();
  void RenderDiskInfo();
  void SyncDiskCombo();
  void SelectDisk(int index);
  void LoadSelectedDisk();

  QTableWidget* mount_table_ = nullptr;
  Card card_;
  std::map<std::string, DiskSample> disk_samples_;
  bool fitting_ = false;

  QLineEdit* dir_path_ = nullptr;
  QCompleter* dir_completer_ = nullptr;
  QStringListModel* dir_completion_model_ = nullptr;
  QTimer* dir_completion_timer_ = nullptr;
  QPushButton* dir_scan_ = nullptr;
  QPushButton* dir_cancel_ = nullptr;
  QLabel* dir_status_ = nullptr;
  QTableWidget* dir_table_ = nullptr;
  Card dir_card_;
  QThread* scan_thread_ = nullptr;
  std::atomic_bool scan_cancel_{false};
  DirectoryScanResult last_result_;
  bool has_result_ = false;
  bool scanning_ = false;

  Card temp_card_;
  QWidget* temp_grid_ = nullptr;
  QGridLayout* temp_grid_layout_ = nullptr;
  QWidget* disk_select_row_ = nullptr;
  QLabel* disk_select_label_ = nullptr;
  QComboBox* disk_combo_ = nullptr;
  std::vector<std::string> fixed_disks_;
  std::vector<std::string> disk_names_;
  std::string selected_disk_;
  QWidget* disk_info_block_ = nullptr;
  QGridLayout* disk_info_layout_ = nullptr;
  std::vector<DiskTemperature> disk_temps_;
  DiskInfo disk_info_;
  DiskHealth disk_health_;
};

}  // namespace tauriel

#endif  // TAURIEL_STORAGE_PAGE_HPP
