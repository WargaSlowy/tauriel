#include "dashboard.hpp"

#include <QCoreApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QList>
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
#include "config.hpp"
#include "dashboard_page.hpp"
#include "settings_page.hpp"
#include "storage_page.hpp"
#include "system_info.hpp"

namespace tauriel {

// Nav labels through an explicit context: they are picked by index, not
// written at the call site, and the translation table keys every row by
// context plus source, so both paths share this one source.
QString NavText(int index) {
  switch (index) {
    case 0:
      return QCoreApplication::translate("tauriel::Dashboard", "DASHBOARD");
    case 1:
      return QCoreApplication::translate("tauriel::Dashboard", "APPS");
    case 2:
      return QCoreApplication::translate("tauriel::Dashboard", "STORAGE");
    default:
      return QCoreApplication::translate("tauriel::Dashboard", "SETTINGS");
  }
}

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
  Q_OBJECT
 public:
  explicit Dashboard(QWidget* parent = nullptr) : QWidget(parent) {
    // Saved language first: every tr() below (header, pages, settings)
    // must resolve under the right translator from the first widget on.
    ApplyLanguage(AppSettings().value("language", "en").toString());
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

    storage_page_ = new StoragePage;
    stack_->addWidget(storage_page_);

    settings_page_ = new SettingsPage;
    stack_->addWidget(settings_page_);
    dash_page_->SetDiskDevice(
        AppSettings().value("disk").toString().toStdString());
    connect(settings_page_, &SettingsPage::LanguageChanged, this,
            [this](const QString& code) {
              ApplyLanguage(code);
              Retranslate();
            });
    connect(settings_page_, &SettingsPage::DiskChanged, this,
            [this](const QString& device) {
              dash_page_->SetDiskDevice(device.toStdString());
            });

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
  // resize(1180, 860) in the ctor runs before the pages exist and Qt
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
    for (int i = 0; i < 4; ++i) {
      auto* nav_button = new QPushButton(NavText(i));
      nav_button->setObjectName(i == 0 ? "navOn" : "navOff");
      nav_button->setCursor(Qt::PointingHandCursor);
      nav_button->setFocusPolicy(Qt::NoFocus);
      nav->addWidget(nav_button);
      nav_buttons_.push_back(nav_button);
      connect(nav_button, &QPushButton::clicked, this,
              [this, i] { SwitchPage(i); });
    }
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
    for (int i = 0; i < nav_buttons_.size(); ++i) {
      QPushButton* nav_button = nav_buttons_.at(i);
      nav_button->setObjectName(i == index ? "navOn" : "navOff");
      // QSS objectName rules resolve at polish time; re-polish applies them.
      nav_button->style()->unpolish(nav_button);
      nav_button->style()->polish(nav_button);
    }
  }

  void Retranslate() {
    // The nav lives in the header (not a page), so re-set its texts
    // directly; meta_ re-renders with the next Refresh tick. Pages
    // rebuild their content so every label re-evaluates tr().
    for (int i = 0; i < nav_buttons_.size(); ++i) {
      nav_buttons_.at(i)->setText(NavText(i));
    }
    dash_page_->Retranslate();
    apps_page_->Retranslate();
    storage_page_->Retranslate();
  }

  void Refresh() {
    // Only the visible page samples. A hidden page would burn /proc scans
    // and table rebuilds for pixels nobody sees. Settings samples nothing,
    // hence the empty default branch.
    switch (stack_->currentIndex()) {
      case 0:
        dash_page_->Refresh();
        break;
      case 1:
        apps_page_->Refresh();
        break;
      case 2:
        storage_page_->Refresh();
        break;
      default:
        break;
    }

    meta_->setText(tr("UP %1\nkernel %2")
                       .arg(QString::fromStdString(SystemInfo::GetUptime()),
                            QString::fromStdString(SystemInfo::GetKernel()))
                       .toUpper());
  }

  QLabel* meta_ = nullptr;
  QTimer* timer_ = nullptr;

  QStackedWidget* stack_ = nullptr;
  DashboardPage* dash_page_ = nullptr;
  AppsPage* apps_page_ = nullptr;
  StoragePage* storage_page_ = nullptr;
  SettingsPage* settings_page_ = nullptr;
  QList<QPushButton*> nav_buttons_;
};

QWidget* CreateDashboard(QWidget* parent) { return new Dashboard(parent); }

}  // namespace tauriel

#include "dashboard.moc"