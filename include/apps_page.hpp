#ifndef TAURIEL_APPS_PAGE_HPP
#define TAURIEL_APPS_PAGE_HPP

#include <QLineEdit>
#include <QTableWidget>
#include <QWidget>
#include <vector>

#include "system_info.hpp"

namespace tauriel {

class AppsPage : public QWidget {
 public:
  explicit AppsPage(QWidget* parent = nullptr);
  void Refresh();

 private:
  void ShowProcessDetail(int row);
  void ShowPackageDetail(int row);
  void FillPackageTable(const QString& filter);

  QTableWidget* pkg_table_ = nullptr;
  QLineEdit* pkg_filter_ = nullptr;
  std::vector<tauriel::PackageInfo> packages_;
  QTableWidget* proc_table_ = nullptr;
  std::vector<tauriel::ProcessInfo> last_processes_;
};

}  // namespace tauriel

#endif  // TAURIEL_APPS_PAGE_HPP