#include "dashboard.hpp"

#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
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

    stack_ = new QStackedWidget(this);
    dash_page_ = new DashboardPage;
    stack_->addWidget(dash_page_);

    apps_page_ = new AppsPage;
    stack_->addWidget(apps_page_);

    root->addWidget(stack_, 1);

    auto* timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &Dashboard::Refresh);
    timer->start(1000);
    Refresh();
  }

 protected:
  // resize(1180, 860) in the ctor runs before dash_page_ exists and Qt sends
  // the resize event synchronously, so the guard is load-bearing.
  void resizeEvent(QResizeEvent* event) override {
    QWidget::resizeEvent(event);
    if (dash_page_ != nullptr) {
      dash_page_->SetCompact(width() < 1000 || height() < 860);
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
    auto* name = new QLabel(QStringLiteral("Tauriel"));
    name->setObjectName("brand");
    brand->addWidget(name);
    header->addLayout(brand);

    auto* nav = new QHBoxLayout;
    nav->setSpacing(22);
    nav_dashboard_ = new QPushButton(QStringLiteral("Dashboard"));
    nav_dashboard_->setObjectName("navOn");
    nav_apps_ = new QPushButton(QStringLiteral("Apps"));
    nav_apps_->setObjectName("navOff");
    for (QPushButton* nav_button : {nav_dashboard_, nav_apps_}) {
      nav_button->setCursor(Qt::PointingHandCursor);
      nav_button->setFocusPolicy(Qt::NoFocus);
      nav->addWidget(nav_button);
    }
    connect(nav_dashboard_, &QPushButton::clicked, this,
            [this] { SwitchPage(0); });
    connect(nav_apps_, &QPushButton::clicked, this, [this] {
      SwitchPage(1);
    });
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
    apps_page_->Refresh();
    dash_page_->Refresh();

    meta_->setText(QStringLiteral("UP %1\nkernel %2")
                       .arg(QString::fromStdString(SystemInfo::GetUptime()),
                            QString::fromStdString(SystemInfo::GetKernel())));
  }

  QLabel* meta_ = nullptr;

  QStackedWidget* stack_ = nullptr;
  DashboardPage* dash_page_ = nullptr;
  AppsPage* apps_page_ = nullptr;
  QPushButton* nav_dashboard_ = nullptr;
  QPushButton* nav_apps_ = nullptr;
};

QWidget* CreateDashboard(QWidget* parent) { return new Dashboard(parent); }

}  // namespace tauriel