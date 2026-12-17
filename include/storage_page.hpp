#ifndef TAURIEL_STORAGE_PAGE_HPP
#define TAURIEL_STORAGE_PAGE_HPP

#include <QWidget>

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

 private:
  QTableWidget* mount_table_ = nullptr;
  Card card_;
};

}  // namespace tauriel

#endif  // TAURIEL_STORAGE_PAGE_HPP