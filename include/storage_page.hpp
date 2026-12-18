#ifndef TAURIEL_STORAGE_PAGE_HPP
#define TAURIEL_STORAGE_PAGE_HPP

#include <QWidget>
#include <chrono>
#include <cstdint>
#include <map>
#include <string>

#include "card.hpp"

class QTableWidget;

namespace tauriel {

// The STORAGE section: mounted filesystems from /proc/mounts with sizes
// from statvfs, so detection matches whatever distro runs the kernel.
class StoragePage : public QWidget {
  Q_OBJECT

 public:
  explicit StoragePage(QWidget* parent = nullptr);
  void Refresh();
  void Retranslate();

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

  QTableWidget* mount_table_ = nullptr;
  Card card_;
  std::map<std::string, DiskSample> disk_samples_;
  bool fitting_ = false;
};

}  // namespace tauriel

#endif  // TAURIEL_STORAGE_PAGE_HPP