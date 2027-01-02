#include "tauriel/ui/dashboard/chart.hpp"

#include <QFont>
#include <QFontMetricsF>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace tauriel {

QString FormatChartNumber(double value) {
  const double kAbs = std::abs(value);
  int decimals = 1;
  double threshold = 0.1;
  while (decimals < 6 && kAbs > 0.0 && kAbs < threshold) {
    ++decimals;
    threshold *= 0.1;
  }
  return QString::number(value, 'f', decimals);
}

namespace {

QColor Ramp(double value) {
  // EB palette ramp: panel floor to acid-green ceiling.
  const double kT = std::clamp(value, 0.0, 1.0);
  const auto kLerp = [kT](int from, int to) {
    return static_cast<int>(from + (kT * (to - from)));
  };
  return {kLerp(0x23, 0x8c), kLerp(0x2a, 0xcf), kLerp(0x2d, 0x7e)};
}

// Smallest "nice" ceiling (1/1.5/2/3/4/5/6/8/10 ladder) at or above max, so
// the chart keeps most of its height whether the unit is percent or MB/s.
double NiceCeil(double max) {
  if (max <= 0.0) {
    return 1.0;
  }
  const double kMag = std::pow(10.0, std::floor(std::log10(max)));
  constexpr std::array kRungs = {
      1.0, 1.5, 2.0, 3.0, 4.0, 5.0, 6.0, 8.0, 10.0,
  };
  for (const double kRung : kRungs) {
    if (kMag * kRung >= max) {
      return kMag * kRung;
    }
  }
  return kMag * 10.0;
}

}  // namespace

AreaChart::AreaChart(QWidget* parent) : QWidget(parent) { SetMinHeight(150); }

void AreaChart::SetMinHeight(int px) {
  min_height_ = px;
  setMinimumHeight(px);
  updateGeometry();
}

void AreaChart::SetScaleFloor(double floor) {
  scale_floor_ = floor;
  update();
}

void AreaChart::SetBadgeSuffix(const QString& suffix) {
  badge_suffix_ = suffix;
  update();
}

QString AreaChart::BadgeText() const {
  const double kCurrent = values_.empty() ? 0.0 : values_.back();
  return QStringLiteral("%1%2")
      .arg(FormatChartNumber(kCurrent))
      .arg(badge_suffix_);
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

  const QRectF kArea = QRectF(rect()).adjusted(2, 10, -2, -4);
  if (kArea.width() <= 0.0 || kArea.height() <= 0.0) {
    event->accept();
    return;
  }

  painter.setPen(QPen(QColor("#2d3437"), 1));
  for (int i = 1; i <= 3; ++i) {
    const double kY = kArea.top() + (kArea.height() * i / 4.0);
    painter.drawLine(QPointF(kArea.left(), kY), QPointF(kArea.right(), kY));
  }

  if (values_.size() < 2) {
    return;
  }

  // The ceiling must fit BOTH series: an upload-heavy sample otherwise
  // scales the dashed upload line off the top of the widget.
  const double kMaxTx =
      secondary_.empty() ? 0.0 : *std::ranges::max_element(secondary_);
  const double kMax = std::max(*std::ranges::max_element(values_), kMaxTx);
  const double kCeiling = std::max(scale_floor_, NiceCeil(kMax));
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
  painter.setBrush(QColor(0x8c, 0xcf, 0x7e, 36));
  painter.drawPolygon(fill);

  painter.setBrush(Qt::NoBrush);
  painter.setPen(QPen(QColor("#8ccf7e"), 1.6));
  painter.drawPolyline(line);

  if (secondary_.size() >= 2) {
    QPolygonF second_line;
    second_line.reserve(static_cast<int>(secondary_.size()));
    for (std::size_t i = 0; i < secondary_.size(); ++i) {
      second_line << QPointF(kXAt(i, secondary_.size()), kYFor(secondary_[i]));
    }
    QPolygonF second_fill = second_line;
    second_fill << QPointF(second_line.last().x(), kArea.bottom())
                << QPointF(second_line.first().x(), kArea.bottom());
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0xb3, 0xb9, 0xb8, 24));
    painter.drawPolygon(second_fill);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(QColor("#b3b9b8"), 1.3, Qt::DashLine));
    painter.drawPolyline(second_line);
  }

  const double kCurrent = values_.back();
  const double kCurrentY = kYFor(kCurrent);
  painter.setPen(QPen(QColor("#404749"), 1, Qt::DashLine));
  painter.drawLine(QPointF(kArea.left(), kCurrentY),
                   QPointF(kArea.right(), kCurrentY));

  // "now" badge pinned to the right edge at the current value.
  const QString kBadgeText = BadgeText();
  const QFontMetricsF kFm(painter.font());
  const double kBadgeW =
      std::min(kFm.horizontalAdvance(kBadgeText) + 16.0, kArea.width());
  const double kBadgeH = std::min(22.0, kArea.height());
  const double kBadgeX = kArea.right() - kBadgeW;
  const double kMaxBadgeY = std::max(kArea.top(), kArea.bottom() - kBadgeH);
  const double kBadgeY =
      std::clamp(kCurrentY - kBadgeH - 6.0, kArea.top(), kMaxBadgeY);

  painter.setPen(QPen(QColor("#404749")));
  painter.setBrush(QColor("#141b1e"));
  painter.drawRect(QRectF(kBadgeX, kBadgeY, kBadgeW, kBadgeH));
  painter.setPen(QColor("#8ccf7e"));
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
  cell_ = std::max(1, cell);
  gap_ = std::max(0, gap);
  updateGeometry();
  update();
}

QSize HeatmapGrid::sizeHint() const {
  const int kRows = static_cast<int>(cells_.size());
  int cols = 0;
  for (const auto& line : cells_) {
    cols = std::max(cols, static_cast<int>(line.size()));
  }
  if (kRows == 0 || cols == 0) {
    return {200, cell_};
  }
  return {(cols * (cell_ + gap_)) - gap_, (kRows * (cell_ + gap_)) - gap_};
}

void HeatmapGrid::paintEvent(QPaintEvent* event) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(Qt::NoPen);

  int cols = 0;
  for (const auto& line : cells_) {
    cols = std::max(cols, static_cast<int>(line.size()));
  }
  const int kCols = cols;
  const int kRows = static_cast<int>(cells_.size());
  if (kRows == 0 || kCols == 0 || width() <= 0 || height() <= 0) {
    event->accept();
    return;
  }
  // Scale cells to fill the whole widget so the last column always reaches the
  // right edge (aligned with the axis "now" tick) instead of being clipped
  // when the card is narrower than sizeHint.
  const double kCellW = width() / static_cast<double>(kCols);
  const double kCellH = height() / static_cast<double>(kRows);
  for (int row = 0; row < kRows; ++row) {
    const auto& line = cells_[static_cast<std::size_t>(row)];
    for (int col = 0; col < kCols; ++col) {
      const double kValue = std::cmp_less(col, line.size())
                                ? line[static_cast<std::size_t>(col)]
                                : -1.0;
      const QRectF kRect(col * kCellW, row * kCellH, kCellW, kCellH);
      painter.setBrush(kValue < 0 ? QColor("#141b1e") : Ramp(kValue));
      painter.drawRect(kRect);
    }
  }
  event->accept();
}

DonutChart::DonutChart(QWidget* parent) : QWidget(parent) { SetMinSide(120); }

void DonutChart::SetMinSide(int px) {
  min_side_ = std::max(1, px);
  setMinimumSize(min_side_, min_side_);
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

  constexpr double kRingInset = 7.0;
  constexpr double kRingWidth = 14.0;
  const double kSide = std::min(width(), height()) - (2.0 * kRingInset);
  if (kSide <= 0.0) {
    event->accept();
    return;
  }
  QRectF ring(0, 0, kSide, kSide);
  ring.moveCenter(QPointF(width() / 2.0, height() / 2.0));

  painter.setPen(Qt::NoPen);
  painter.setBrush(QColor("#141b1e"));
  painter.drawEllipse(ring);

  const double kSpan = 360.0 * 16.0 * percent_ / 100.0;
  painter.setPen(
      QPen(QColor("#8ccf7e"), kRingWidth, Qt::SolidLine, Qt::FlatCap));
  painter.drawArc(ring, 90 * 16, static_cast<int>(-kSpan));

  painter.setPen(QColor("#dadada"));
  const QString kText = QStringLiteral("%1%").arg(percent_, 0, 'f', 0);
  QFont font = painter.font();
  if (font.pixelSize() > 0) {
    font.setPixelSize(
        std::max(1, static_cast<int>(std::lround(font.pixelSize() * 1.4))));
  } else if (font.pointSizeF() > 0.0) {
    font.setPointSizeF(font.pointSizeF() * 1.4);
  }
  font.setBold(true);
  const double kTextLimit = std::max(0.0, kSide - kRingWidth - 4.0);
  if (kTextLimit > 0.0) {
    for (int i = 0; i < 8; ++i) {
      const QFontMetricsF kMetrics(font);
      if (std::max(kMetrics.horizontalAdvance(kText), kMetrics.height()) <=
          kTextLimit) {
        break;
      }
      if (font.pixelSize() > 1) {
        font.setPixelSize(font.pixelSize() - 1);
      } else if (font.pointSizeF() > 1.0) {
        font.setPointSizeF(font.pointSizeF() - 0.5);
      } else {
        break;
      }
    }
  }
  painter.setFont(font);
  painter.drawText(ring, Qt::AlignCenter, kText);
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
  if (width() <= 0 || height() <= 0) {
    event->accept();
    return;
  }
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(Qt::NoPen);

  const double kWidthTotal = width();
  const double kHeightTotal = height();
  const double kUsedW = kWidthTotal * used_;
  const double kCachedW = kWidthTotal * cached_;
  const double kBarHeight = std::max(1.0, kHeightTotal - 2.0);

  for (int x = 0; x < width(); x += 5) {
    QColor color;
    if (x < kUsedW) {
      color = QColor("#8ccf7e");
    } else if (x < kUsedW + kCachedW) {
      color = QColor("#b3b9b8");
    } else {
      color = QColor("#2d3437");
    }
    painter.setBrush(color);
    painter.drawRect(QRectF(
        x, 0, std::min(2.0, kWidthTotal - static_cast<double>(x)), kBarHeight));
  }

  painter.setBrush(QColor("#141b1e"));
  painter.drawRect(QRectF(0, std::max(0.0, kHeightTotal - 2.0), kWidthTotal,
                          std::min(2.0, kHeightTotal)));
  event->accept();
}

}  // namespace tauriel