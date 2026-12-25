#ifndef TAURIEL_APPS_PAGE_HPP
#define TAURIEL_APPS_PAGE_HPP

#include <QLabel>
#include <QLineEdit>
#include <QTableWidget>
#include <QWidget>
#include <vector>

#include "tauriel/applications/package_manager.hpp"
#include "tauriel/applications/startup_manager.hpp"
#include "tauriel/monitoring/process/process_monitor.hpp"

namespace tauriel {

class AppsPage : public QWidget {
  Q_OBJECT

 public:
  explicit AppsPage(QWidget* parent = nullptr);
  void Refresh();
  void SetCompact(bool compact);
  // Rebuilds the page content so every label re-evaluates tr() under the
  // newly installed translator, re-applies the filter text and compact
  // state, then re-renders. Member state (packages_, tables) survives.
  void Retranslate();

 private:
  void Build();
  void ShowProcessDetail(int row);
  void ShowPackageDetail(int row);
  void FillPackageTable(const QString& filter);
  void FillStartupTable();
  void ShowStartupEdit(int row);
  void ConfirmStartupDelete(int row);

  QTableWidget* pkg_table_ = nullptr;
  QLineEdit* pkg_filter_ = nullptr;
  std::vector<tauriel::PackageInfo> packages_;
  QTableWidget* proc_table_ = nullptr;
  std::vector<tauriel::ProcessInfo> last_processes_;
  QTableWidget* startup_table_ = nullptr;
  QLabel* startup_sub_ = nullptr;
  std::vector<tauriel::StartupApp> startup_apps_;
  bool compact_ = false;
};

}  // namespace tauriel

#endif  // TAURIEL_APPS_PAGE_HPP
