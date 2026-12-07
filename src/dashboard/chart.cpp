#include "chart.hpp"

#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <algorithm>
#include <utility>

namespace tauriel {

namespace {

QColor Ramp(double value) {
  // Greyscale ramp matching the mockup: near-black floor, white ceiling.
  const int kLevel = 26 + static_cast<int>(std::clamp(value, 0.0, 1.0) * 206);
  return {kLevel, kLevel, kLevel};
}

}  // namespace

AreaChart::AreaChart(QWidget* parent) : QWidget(parent) {
  SetMinHeight(150);
}

void AreaChart::SetMinHeight(int px) {
  min_height_ = px;
  setMinimumHeight(px);
  updateGeometry();
}

void AreaChart::SetSeries(std::vector<double> values) {
  values_ = std::move(values);
  update();
}

void AreaChart::SetSecondarySeries(std::vector<double> values) {
  secondary_ = std::move(values);
  update();
}

QSize AreaChart::minimumSizeHint() const { return {160, min_height_}; }

void AreaChart::paintEvent(QPaintEvent* event) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);

  const QRectF kArea = rect().adjusted(2, 10, -2, -4);

  painter.setPen(QPen(QColor("#1e1e1e"), 1));
  for (int i = 1; i <= 3; ++i) {
    const double kY = kArea.top() + (kArea.height() * i / 4.0);
    painter.drawLine(QPointF(kArea.left(), kY), QPointF(kArea.right(), kY));
  }

  if (values_.size() < 2) {
    return;
  }

  const double kMax = *std::ranges::max_element(values_);
  const double kCeiling = std::max(10.0, std::ceil(kMax / 10.0) * 10.0);
  const auto kYFor = [&](double value) {
    return kArea.bottom() - ((value / kCeiling) * kArea.height());
  };
  const auto kXAt = [&](std::size_t i, std::size_t count) {
    return kArea.left() + (kArea.width() * static_cast<double>(i) /
                           static_cast<double>(count - 1));
  };

  QPolygonF line;
  line.reserve(static_cast<int>(values_.size()));
  for (std::size_t i = 0; i < values_.size(); ++i) {
    line << QPointF(kXAt(i, values_.size()), kYFor(values_[i]));
  }

  QPolygonF fill = line;
  fill << QPointF(line.last().x(), kArea.bottom())
       << QPointF(line.first().x(), kArea.bottom());

  painter.setPen(Qt::NoPen);
  painter.setBrush(QColor(255, 255, 255, 18));
  painter.drawPolygon(fill);

  painter.setBrush(Qt::NoBrush);
  painter.setPen(QPen(QColor("#e8e8e8"), 1.6));
  painter.drawPolyline(line);

  if (secondary_.size() >= 2) {
    QPolygonF second;
    second.reserve(static_cast<int>(secondary_.size()));
    for (std::size_t i = 0; i < secondary_.size(); ++i) {
      second << QPointF(kXAt(i, secondary_.size()), kYFor(secondary_[i]));
    }
    painter.setPen(QPen(QColor("#8a8a8a"), 1.3, Qt::DashLine));
    painter.drawPolyline(second);
  }

  const double kCurrent = values_.back();
  const double kCurrentY = kYFor(kCurrent);
  painter.setPen(QPen(QColor("#555555"), 1, Qt::DashLine));
  painter.drawLine(QPointF(kArea.left(), kCurrentY),
                   QPointF(kArea.right(), kCurrentY));

  // "now" badge pinned to the right edge at the current value.
  const QString kBadgeText = QStringLiteral("%1%").arg(kCurrent, 0, 'f', 1);
  const QFontMetricsF kFm(painter.font());
  const double kBadgeW = kFm.horizontalAdvance(kBadgeText) + 16;
  const double kBadgeH = 22;
  const double kBadgeX = kArea.right() - kBadgeW;
  const double kBadgeY = std::clamp(kCurrentY - kBadgeH - 6, kArea.top(),
                                    kArea.bottom() - kBadgeH);

  painter.setPen(QPen(QColor("#333333")));
  painter.setBrush(QColor("#1c1c1c"));
  painter.drawRoundedRect(QRectF(kBadgeX, kBadgeY, kBadgeW, kBadgeH), 5, 5);
  painter.setPen(QColor("#ededed"));
  painter.drawText(QRectF(kBadgeX, kBadgeY, kBadgeW, kBadgeH), Qt::AlignCenter,
                   kBadgeText);

  event->accept();
}

HeatmapGrid::HeatmapGrid(QWidget* parent) : QWidget(parent) {
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void HeatmapGrid::SetCells(const std::vector<std::vector<double>>& cells) {
  cells_ = cells;
  updateGeometry();
  update();
}

void HeatmapGrid::SetCellSize(int cell, int gap) {
  cell_ = cell;
  gap_ = gap;
  updateGeometry();
  update();
}

QSize HeatmapGrid::sizeHint() const {
  const int kRows = static_cast<int>(cells_.size());
  const int kCols = cells_.empty() ? 0 : static_cast<int>(cells_[0].size());
  if (kRows == 0 || kCols == 0) {
    return {200, cell_};
  }
  return {(kCols * (cell_ + gap_)) - gap_, (kRows * (cell_ + gap_)) - gap_};
}

void HeatmapGrid::paintEvent(QPaintEvent* event) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(Qt::NoPen);

  for (int row = 0; std::cmp_less(row, cells_.size()); ++row) {
    const auto& line = cells_[static_cast<std::size_t>(row)];
    for (int col = 0; std::cmp_less(col, line.size()); ++col) {
      const double kValue = line[static_cast<std::size_t>(col)];
      const QRectF kRect(col * (cell_ + gap_), row * (cell_ + gap_), cell_,
                         cell_);
      painter.setBrush(kValue < 0 ? QColor("#161616") : Ramp(kValue));
      painter.drawRoundedRect(kRect, 2, 2);
    }
  }
  event->accept();
}

DonutChart::DonutChart(QWidget* parent) : QWidget(parent) {
  SetMinSide(120);
}

void DonutChart::SetMinSide(int px) {
  min_side_ = px;
  setMinimumSize(px, px);
  updateGeometry();
}

void DonutChart::SetPercent(double percent) {
  percent_ = std::clamp(percent, 0.0, 100.0);
  update();
}

QSize DonutChart::minimumSizeHint() const { return {min_side_, min_side_}; }

void DonutChart::paintEvent(QPaintEvent* event) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);

  const double kSide = std::min(width(), height()) - 12;
  QRectF ring(0, 0, kSide, kSide);
  ring.moveCenter(QPointF(width() / 2.0, height() / 2.0));

  painter.setPen(Qt::NoPen);
  painter.setBrush(QColor("#1c1c1c"));
  painter.drawEllipse(ring);

  const double kSpan = 360.0 * 16.0 * percent_ / 100.0;
  painter.setPen(QPen(QColor("#e8e8e8"), 14, Qt::SolidLine, Qt::FlatCap));
  painter.drawArc(ring, 90 * 16, static_cast<int>(-kSpan));

  painter.setPen(QColor("#ededed"));
  QFont font = painter.font();
  font.setPointSizeF(font.pointSizeF() * 1.4);
  font.setBold(true);
  painter.setFont(font);
  painter.drawText(ring, Qt::AlignCenter,
                   QStringLiteral("%1%").arg(percent_, 0, 'f', 0));
  event->accept();
}

HairBar::HairBar(QWidget* parent) : QWidget(parent) { setFixedHeight(64); }

void HairBar::SetValues(double used, double cached, double free) {
  used_ = std::clamp(used, 0.0, 1.0);
  cached_ = std::clamp(cached, 0.0, 1.0);
  free_ = std::clamp(free, 0.0, 1.0);
  update();
}

void HairBar::paintEvent(QPaintEvent* event) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(Qt::NoPen);

  const double kWidthTotal = width();
  const double kUsedW = kWidthTotal * used_;
  const double kCachedW = kWidthTotal * cached_;

  for (int x = 0; x < width(); x += 5) {
    QColor color;
    if (x < kUsedW) {
      color = QColor("#d8d8d8");
    } else if (x < kUsedW + kCachedW) {
      color = QColor("#6a6a6a");
    } else {
      color = QColor("#2a2a2a");
    }
    painter.setBrush(color);
    painter.drawRect(QRectF(x, 0, 2, height() - 2));
  }

  painter.setBrush(QColor("#333333"));
  painter.drawRect(QRectF(0, height() - 2, kWidthTotal, 2));
  event->accept();
}

}  // namespace tauriel