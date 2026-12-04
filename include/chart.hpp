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
  [[nodiscard]] QSize minimumSizeHint() const override;

 protected:
  void paintEvent(QPaintEvent* event) override;

 private:
  std::vector<double> values_;
  std::vector<double> secondary_;
};

class HeatmapGrid : public QWidget {
 public:
  explicit HeatmapGrid(QWidget* parent = nullptr);

  // Cells hold 0..1 fractions; negative means "no sample yet".
  void SetCells(const std::vector<std::vector<double>>& cells);
  [[nodiscard]] QSize sizeHint() const override;

 protected:
  void paintEvent(QPaintEvent* event) override;

 private:
  std::vector<std::vector<double>> cells_;
};

class DonutChart : public QWidget {
 public:
  explicit DonutChart(QWidget* parent = nullptr);

  void SetPercent(double percent);
  [[nodiscard]] QSize minimumSizeHint() const override;

 protected:
  void paintEvent(QPaintEvent* event) override;

 private:
  double percent_ = 0;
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
