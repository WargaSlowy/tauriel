#ifndef TAURIEL_APPS_PAGE_HPP
#define TAURIEL_APPS_PAGE_HPP

#include <QLabel>
#include <QLineEdit>
#include <QString>
#include <QTableWidget>
#include <QWidget>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "tauriel/applications/package_manager.hpp"
#include "tauriel/applications/startup_manager.hpp"
#include "tauriel/monitoring/process/process_monitor.hpp"

class QCheckBox;
class QDialog;
class QPlainTextEdit;
class QProcess;
class QProgressBar;
class QPushButton;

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
  enum class UpdateState : std::uint8_t {
    kIdle,
    kChecking,
    kNoUpdates,
    kAvailable,
    kUpdating,
    kFailed,
  };

  void Build();
  void ShowProcessDetail(int row);
  void ShowPackageDetail(int row);
  void FillPackageTable(const QString& filter);
  void FillStartupTable();
  void ShowStartupEdit(int row);
  void ConfirmStartupDelete(int row);
  void UpdatePackagesCard();
  void UpdateUpdateButton();
  void EnsureUpdateProcess();
  void StartUpdateCheck(bool clear_log);
  void StartUpdate();
  void HandleUpdateFinished(int exit_code, bool normal_exit);
  void AppendUpdateOutput();
  void ShowUpdateDialog();
  void EnsureUpdateDialog();
  void DestroyUpdateDialog();
  void RefreshUpdateDialog();
  void FillUpdateTable();
  void RefreshUpdateSelectionControls();
  void OnUpdateItemChanged(QTableWidgetItem* item);
  void OnUpdateSelectAllToggled(bool checked);

  QTableWidget* pkg_table_ = nullptr;
  QLineEdit* pkg_filter_ = nullptr;
  QLabel* pkg_sub_ = nullptr;
  QPushButton* update_button_ = nullptr;
  std::vector<tauriel::PackageInfo> packages_;
  QTableWidget* proc_table_ = nullptr;
  std::vector<tauriel::ProcessInfo> last_processes_;
  QTableWidget* startup_table_ = nullptr;
  QLabel* startup_sub_ = nullptr;
  std::vector<tauriel::StartupApp> startup_apps_;
  bool compact_ = false;

  UpdateState update_state_ = UpdateState::kIdle;
  std::string update_tool_;
  std::vector<tauriel::PackageUpdate> updates_;
  std::set<std::string> selected_updates_;
  QString update_log_;
  QString update_process_output_;
  QString update_error_;
  bool update_has_outcome_ = false;
  bool update_outcome_ok_ = false;
  QProcess* update_process_ = nullptr;
  bool update_process_is_upgrade_ = false;
  bool update_process_active_ = false;
  QDialog* update_dialog_ = nullptr;
  QLabel* update_status_ = nullptr;
  QProgressBar* update_progress_ = nullptr;
  QTableWidget* update_table_ = nullptr;
  QCheckBox* update_select_all_ = nullptr;
  QPlainTextEdit* update_log_view_ = nullptr;
  QPushButton* update_selected_btn_ = nullptr;
  QPushButton* update_minimize_btn_ = nullptr;
  QPushButton* update_hide_btn_ = nullptr;
  bool update_filling_ = false;
};

}  // namespace tauriel

#endif  // TAURIEL_APPS_PAGE_HPP