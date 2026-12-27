#ifndef TAURIEL_CLEANER_PAGE_HPP
#define TAURIEL_CLEANER_PAGE_HPP

#include <QAbstractTableModel>
#include <QElapsedTimer>
#include <QString>
#include <QVariant>
#include <QWidget>
#include <atomic>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "tauriel/services/cleaner.hpp"
#include "tauriel/ui/widgets/card.hpp"

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QCompleter;
class QDialog;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QStringListModel;
class QTableView;
class QThread;
class QTimer;
class QVBoxLayout;

namespace tauriel {

class CleanerPage : public QWidget {
  Q_OBJECT

 public:
  explicit CleanerPage(QWidget* parent = nullptr);
  ~CleanerPage() override;
  void Retranslate();

 private:
  class TableModel : public QAbstractTableModel {
   public:
    explicit TableModel(CleanerPage* page);
    [[nodiscard]] int rowCount(const QModelIndex& parent) const override;
    [[nodiscard]] int columnCount(const QModelIndex& parent) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index,
                                int role) const override;
    bool setData(const QModelIndex& index, const QVariant& value,
                 int role) override;
    [[nodiscard]] QVariant headerData(int section, Qt::Orientation orientation,
                                      int role) const override;
    [[nodiscard]] Qt::ItemFlags flags(const QModelIndex& index) const override;
    void Reset();
    void RefreshHeaders();
    void RefreshSelection();

   private:
    CleanerPage* page_ = nullptr;
  };

  void Build();
  void StartScan();
  void StartCleanup(const std::vector<CleanerSelection>& selections);
  void FinishScan(const CleanerScanResult& result);
  void FinishCleanup(const CleanerCleanupResult& result);
  void OpenReviewDialog();
  void ShowCleanupReport(const CleanerCleanupResult& result);
  void UpdatePathCompletions();
  void UpdateControlState();
  void RenderTable();
  void RenderStatus();
  void OnProgress(const CleanerProgress& progress);
  void RefreshProgressStatus();
  void StartWorkIndicators();
  void StopWorkIndicators();
  [[nodiscard]] QString ProgressStatusText() const;
  void ApplyFilter();
  void SyncSelectAllCheckBox();
  void SetAllSelected(bool checked);
  [[nodiscard]] bool AnySelected() const;
  [[nodiscard]] bool AllSelected() const;
  [[nodiscard]] std::vector<int> SelectedIndices() const;
  [[nodiscard]] CleanerScanOptions CurrentOptions() const;
  [[nodiscard]] static QString CategoryLabel(CleanerCategory category);
  [[nodiscard]] static QString DetailText(const CleanerItem& item);
  [[nodiscard]] static QString OutcomeLabel(CleanerOutcome outcome);
  [[nodiscard]] QString ScanStatusText() const;
  [[nodiscard]] QString CleanupStatusText() const;
  [[nodiscard]] static QString ReviewTargetDetail(const CleanerItem& item,
                                                  const CleanerTarget& target);
  static void AddReviewCategoryContent(
      QVBoxLayout* layout, const std::vector<CleanerItem>& items,
      const std::vector<int>& selected, std::uint64_t& target_count,
      std::uint64_t& reclaimable,
      std::vector<std::pair<int, QButtonGroup*>>& keep_groups);
  static void AddReviewCategorySection(
      QVBoxLayout* layout, const std::vector<CleanerItem>& items,
      CleanerCategory category, const std::vector<int>& selected,
      std::uint64_t& target_count, std::uint64_t& reclaimable,
      std::vector<std::pair<int, QButtonGroup*>>& keep_groups);
  static void AddReviewDuplicateGroup(
      QVBoxLayout* layout, const CleanerItem& item, int item_index,
      std::uint64_t& target_count, std::uint64_t& reclaimable,
      std::vector<std::pair<int, QButtonGroup*>>& keep_groups);
  static void AddReviewTargetRows(QVBoxLayout* layout, const CleanerItem& item,
                                  std::uint64_t& target_count,
                                  std::uint64_t& reclaimable);
  void AddReviewFooter(
      QVBoxLayout* outer, QDialog* dialog, const std::vector<int>& selected,
      std::uint64_t target_count, std::uint64_t reclaimable,
      const std::vector<std::pair<int, QButtonGroup*>>& keep_groups);
  [[nodiscard]] bool BuildReviewSelections(
      const std::vector<int>& selected,
      const std::vector<std::pair<int, QButtonGroup*>>& keep_groups,
      std::vector<CleanerSelection>& selections) const;

  QLabel* title_ = nullptr;
  QLabel* status_ = nullptr;
  QProgressBar* progress_ = nullptr;
  QPushButton* scan_ = nullptr;
  QPushButton* cancel_ = nullptr;
  QPushButton* review_ = nullptr;

  Card results_card_;
  QCheckBox* select_all_ = nullptr;
  QLabel* filter_label_ = nullptr;
  QComboBox* filter_ = nullptr;
  QTableView* results_table_ = nullptr;
  TableModel* table_model_ = nullptr;

  Card locations_card_;
  QCheckBox* cache_check_ = nullptr;
  QCheckBox* trash_check_ = nullptr;

  Card custom_card_;
  QCheckBox* custom_check_ = nullptr;
  QLabel* path_label_ = nullptr;
  QLineEdit* path_edit_ = nullptr;
  QCompleter* path_completer_ = nullptr;
  QStringListModel* path_completion_model_ = nullptr;
  QTimer* path_completion_timer_ = nullptr;
  QLabel* mode_label_ = nullptr;
  QComboBox* mode_ = nullptr;
  QLabel* older_label_ = nullptr;
  QSpinBox* age_spin_ = nullptr;
  QLabel* days_label_ = nullptr;

  QThread* worker_thread_ = nullptr;
  std::atomic_bool worker_cancel_{false};
  QTimer* elapsed_timer_ = nullptr;
  QElapsedTimer elapsed_;
  CleanerProgress last_progress_;
  bool working_ = false;
  bool cleaning_ = false;
  bool has_scan_ = false;
  bool updating_selection_ = false;
  CleanerScanResult last_scan_;
  std::vector<bool> selected_;
  bool has_cleanup_summary_ = false;
  CleanerCleanupResult last_cleanup_;
};

}  // namespace tauriel

#endif  // TAURIEL_CLEANER_PAGE_HPP