#ifndef TAURIEL_CHART_HPP
#define TAURIEL_CHART_HPP

#include <QWidget>
#include <vector>

namespace tauriel {

class AreaChart : public QWidget {
 public:
  explicit AreaChart(QWidget* parent = nullptr);

  void SetSeries(std::vector<double> values);
  void SetSecondarySeries(std::vector<double> values);
  void SetMinHeight(int px);
  // Lowest ceiling the Y scale may use: 10 keeps the percent chart from
  // exaggerating idle values, the network chart sets 1 for MB/s rates.
  void SetScaleFloor(double floor);
  void SetBadgeSuffix(const QString& suffix);
  [[nodiscard]] QString BadgeText() const;
  [[nodiscard]] QSize minimumSizeHint() const override;

 protected:
  void paintEvent(QPaintEvent* event) override;

 private:
  std::vector<double> values_;
  std::vector<double> secondary_;
  int min_height_ = 150;
  double scale_floor_ = 10.0;
  QString badge_suffix_ = QStringLiteral("%");
};

class HeatmapGrid : public QWidget {
 public:
  explicit HeatmapGrid(QWidget* parent = nullptr);

  // Cells hold 0..1 fractions; negative means "no sample yet".
  void SetCells(const std::vector<std::vector<double>>& cells);
  void SetCellSize(int cell, int gap);
  [[nodiscard]] QSize sizeHint() const override;

 protected:
  void paintEvent(QPaintEvent* event) override;

 private:
  std::vector<std::vector<double>> cells_;
  int cell_ = 14;
  int gap_ = 3;
};

class DonutChart : public QWidget {
 public:
  explicit DonutChart(QWidget* parent = nullptr);

  void SetPercent(double percent);
  void SetMinSide(int px);
  [[nodiscard]] QSize minimumSizeHint() const override;

 protected:
  void paintEvent(QPaintEvent* event) override;

 private:
  double percent_ = 0;
  int min_side_ = 120;
};

class HairBar : public QWidget {
 public:
  explicit HairBar(QWidget* parent = nullptr);

  void SetValues(double used, double cached, double free);

 protected:
  void paintEvent(QPaintEvent* event) override;

 private:
  double used_ = 0;
  double cached_ = 0;
  double free_ = 0;
};

}  // namespace tauriel

#endif  // TAURIEL_CHART_HPP