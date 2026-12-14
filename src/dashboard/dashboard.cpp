#include "dashboard.hpp"

#include <QEvent>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPainter>
#include <QPen>
#include <QPixmap>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include "apps_page.hpp"
#include "dashboard_page.hpp"
#include "system_info.hpp"

namespace tauriel {

namespace {

QPixmap BrandPixmap(int size) {
  QPixmap source(QStringLiteral(":/logo/tauriel_logo.png"));
  return source.scaled(size, size, Qt::KeepAspectRatio,
                       Qt::SmoothTransformation);
}

// 16x16 hazard tape tile: dark 45-degree bands on acid green
// (matches the reference site's .tape-stripe).
QPixmap StripePixmap() {
  QPixmap tile(16, 16);
  tile.fill(QColor(QStringLiteral("#8ccf7e")));
  QPainter painter(&tile);
  painter.setPen(QPen(QColor(QStringLiteral("#141b1e")), 6));
  painter.drawLine(0, 16, 16, 0);
  painter.drawLine(0, 32, 16, 16);  // wrap copy: caps clipped corners
  painter.drawLine(0, 0, 16, -16);  // wrap copy
  return tile;
}

}  // namespace

class Dashboard : public QWidget {
 public:
  explicit Dashboard(QWidget* parent = nullptr) : QWidget(parent) {
    setWindowTitle("Tauriel");
    setWindowIcon(QIcon(BrandPixmap(256)));
    setObjectName("root");
    setMinimumSize(800, 600);
    resize(1180, 860);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(20, 16, 20, 20);
    root->setSpacing(14);

    root->addLayout(BuildHeader());

    auto* stripe = new QWidget(this);
    stripe->setObjectName(QStringLiteral("headerStripe"));
    stripe->setFixedHeight(6);
    stripe->setAutoFillBackground(true);
    QPalette stripe_palette = stripe->palette();
    stripe_palette.setBrush(QPalette::Window, StripePixmap());
    stripe->setPalette(stripe_palette);
    root->addWidget(stripe);

    stack_ = new QStackedWidget(this);
    dash_page_ = new DashboardPage;
    stack_->addWidget(dash_page_);

    apps_page_ = new AppsPage;
    stack_->addWidget(apps_page_);

    root->addWidget(stack_, 1);

    timer_ = new QTimer(this);
    connect(timer_, &QTimer::timeout, this, &Dashboard::Refresh);
    timer_->start(5000);
    // One prime for the hidden page: the timer only runs the visible page
    // now, so this arms AppsPage's delta baseline (first frame = all-zero).
    apps_page_->Refresh();
    Refresh();
  }

 protected:
  // resize(1180, 860) in the ctor runs before either page exists and Qt
  // sends the resize event synchronously, so the guards are load-bearing.
  void resizeEvent(QResizeEvent* event) override {
    QWidget::resizeEvent(event);
    if (dash_page_ != nullptr) {
      dash_page_->SetCompact(width() < 1000 || height() < 860);
    }
    if (apps_page_ != nullptr) {
      apps_page_->SetCompact(width() < 1000 || height() < 860);
    }
  }

  // Zero load while minimized: the timer stops outright. On restore it
  // restarts and primes one Refresh() so every delta baseline re-arms and
  // the first frame after resume is 0, not a since-pause spike.
  void changeEvent(QEvent* event) override {
    QWidget::changeEvent(event);
    if (event->type() != QEvent::WindowStateChange) {
      return;
    }
    if (isMinimized()) {
      timer_->stop();
    } else {
      timer_->start(5000);
      Refresh();
    }
  }

 private:
  QHBoxLayout* BuildHeader() {
    auto* header = new QHBoxLayout;
    header->setSpacing(28);

    auto* brand = new QHBoxLayout;
    brand->setSpacing(8);
    auto* mark = new QLabel;
    mark->setObjectName("brandMark");
    mark->setPixmap(BrandPixmap(20));
    brand->addWidget(mark);
    auto* name = new QLabel(QStringLiteral("TAURIEL"));
    name->setObjectName("brand");
    brand->addWidget(name);
    header->addLayout(brand);

    auto* nav = new QHBoxLayout;
    nav->setSpacing(22);
    nav_dashboard_ = new QPushButton(QStringLiteral("DASHBOARD"));
    nav_dashboard_->setObjectName("navOn");
    nav_apps_ = new QPushButton(QStringLiteral("APPS"));
    nav_apps_->setObjectName("navOff");
    for (QPushButton* nav_button : {nav_dashboard_, nav_apps_}) {
      nav_button->setCursor(Qt::PointingHandCursor);
      nav_button->setFocusPolicy(Qt::NoFocus);
      nav->addWidget(nav_button);
    }
    connect(nav_dashboard_, &QPushButton::clicked, this,
            [this] { SwitchPage(0); });
    connect(nav_apps_, &QPushButton::clicked, this, [this] { SwitchPage(1); });
    header->addLayout(nav);
    header->addStretch(1);

    meta_ = new QLabel;
    meta_->setObjectName("meta");
    meta_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    header->addWidget(meta_);

    return header;
  }

  void SwitchPage(int index) {
    stack_->setCurrentIndex(index);
    nav_dashboard_->setObjectName(index == 0 ? "navOn" : "navOff");
    nav_apps_->setObjectName(index == 1 ? "navOn" : "navOff");
    // QSS objectName rules resolve at polish time; re-polish applies them.
    nav_dashboard_->style()->unpolish(nav_dashboard_);
    nav_dashboard_->style()->polish(nav_dashboard_);
    nav_apps_->style()->unpolish(nav_apps_);
    nav_apps_->style()->polish(nav_apps_);
  }

  void Refresh() {
    // Only the visible page samples. A hidden page would burn /proc scans
    // and table rebuilds for pixels nobody sees.
    if (stack_->currentIndex() == 0) {
      dash_page_->Refresh();
    } else {
      apps_page_->Refresh();
    }

    meta_->setText(QStringLiteral("UP %1\nkernel %2")
                       .arg(QString::fromStdString(SystemInfo::GetUptime()),
                            QString::fromStdString(SystemInfo::GetKernel()))
                       .toUpper());
  }

  QLabel* meta_ = nullptr;
  QTimer* timer_ = nullptr;

  QStackedWidget* stack_ = nullptr;
  DashboardPage* dash_page_ = nullptr;
  AppsPage* apps_page_ = nullptr;
  QPushButton* nav_dashboard_ = nullptr;
  QPushButton* nav_apps_ = nullptr;
};

QWidget* CreateDashboard(QWidget* parent) { return new Dashboard(parent); }

}  // namespace tauriel