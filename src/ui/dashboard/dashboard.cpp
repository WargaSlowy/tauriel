#include "tauriel/ui/dashboard/dashboard.hpp"

#include <QCoreApplication>
#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QList>
#include <QPixmap>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QStackedLayout>
#include <QStackedWidget>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include "tauriel/core/host_info.hpp"
#include "tauriel/ui/apps/apps_page.hpp"
#include "tauriel/ui/cleaner/cleaner_page.hpp"
#include "tauriel/ui/dashboard/dashboard_page.hpp"
#include "tauriel/ui/settings/config.hpp"
#include "tauriel/ui/settings/settings_page.hpp"
#include "tauriel/ui/storage/storage_page.hpp"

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
    case 3:
      return QCoreApplication::translate("tauriel::Dashboard", "CLEANER");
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

constexpr int kCompactMinWidth = 900;
constexpr int kCompactMinHeight = 720;
constexpr int kFullMinWidth = 1159;
constexpr int kFullMinHeight = 864;

constexpr int kCompactMarginHorizontal = 10;
constexpr int kCompactMarginTop = 8;
constexpr int kCompactMarginBottom = 10;
constexpr int kCompactSpacing = 8;
constexpr int kFullMarginHorizontal = 20;
constexpr int kFullMarginTop = 16;
constexpr int kFullMarginBottom = 20;
constexpr int kFullSpacing = 14;
constexpr int kCompactHeaderSpacing = 16;
constexpr int kFullHeaderSpacing = 28;
constexpr int kCompactNavSpacing = 14;
constexpr int kFullNavSpacing = 22;

// QStackedWidget reports the largest minimum size across every page, even
// hidden ones, and its minimum width would force horizontal scrolling at the
// compact floor. The shell scrolls only vertically: width follows the
// viewport, height follows whichever page is currently visible.
class PageStack : public QStackedWidget {
 public:
  explicit PageStack(QWidget* parent = nullptr) : QStackedWidget(parent) {}

  [[nodiscard]] QSize minimumSizeHint() const override {
    return CurrentPageSizeHint(&QWidget::minimumSizeHint);
  }

  [[nodiscard]] QSize sizeHint() const override {
    return CurrentPageSizeHint(&QWidget::sizeHint);
  }

 private:
  [[nodiscard]] QSize CurrentPageSizeHint(QSize (QWidget::*hint)()
                                              const) const {
    const QWidget* current = currentWidget();
    if (current == nullptr) {
      return {0, 0};
    }
    const QSize kPageHint = (current->*hint)();
    return {0, kPageHint.height()};
  }
};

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
    setAttribute(Qt::WA_StyledBackground, true);
    setMinimumSize(320, 240);
    resize(1180, 864);

    shell_ = new QStackedLayout(this);
    shell_->setContentsMargins(0, 0, 0, 0);
    auto* content = new QWidget(this);
    root_layout_ = new QVBoxLayout(content);
    root_layout_->setContentsMargins(kFullMarginHorizontal, kFullMarginTop,
                                     kFullMarginHorizontal, kFullMarginBottom);
    root_layout_->setSpacing(kFullSpacing);

    root_layout_->addLayout(BuildHeader());

    auto* page_scroll = new QScrollArea(content);
    page_scroll->setObjectName(QStringLiteral("dashboardScroll"));
    page_scroll->setFrameShape(QFrame::NoFrame);
    page_scroll->setWidgetResizable(true);
    page_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    page_scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    page_scroll->setAutoFillBackground(false);
    page_scroll->viewport()->setAutoFillBackground(false);

    stack_ = new PageStack(content);
    dash_page_ = new DashboardPage;
    stack_->addWidget(dash_page_);

    apps_page_ = new AppsPage;
    stack_->addWidget(apps_page_);

    storage_page_ = new StoragePage;
    stack_->addWidget(storage_page_);

    cleaner_page_ = new CleanerPage;
    stack_->addWidget(cleaner_page_);

    settings_page_ = new SettingsPage;
    stack_->addWidget(settings_page_);
    connect(settings_page_, &SettingsPage::LanguageChanged, this,
            [this](const QString& code) {
              ApplyLanguage(code);
              Retranslate();
            });

    page_scroll->setWidget(stack_);
    root_layout_->addWidget(page_scroll, 1);

    too_small_ = new QLabel(tr("WINDOW TOO SMALL"), this);
    too_small_->setObjectName(QStringLiteral("tooSmallText"));
    too_small_->setAlignment(Qt::AlignCenter);

    shell_->addWidget(content);
    shell_->addWidget(too_small_);

    timer_ = new QTimer(this);
    connect(timer_, &QTimer::timeout, this, &Dashboard::Refresh);
    timer_->start(5000);
    // One prime for the hidden page: the timer only runs the visible page
    // now, so this arms AppsPage's delta baseline (first frame = all-zero).
    apps_page_->Refresh();
    Refresh();
    UpdateSizeMode();
  }

 protected:
  // resize(1180, 864) in the ctor runs before the pages exist and Qt
  // sends the resize event synchronously, so the guards are load-bearing.
  void resizeEvent(QResizeEvent* event) override {
    QWidget::resizeEvent(event);
    UpdateSizeMode();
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
  void UpdateSizeMode() {
    if (shell_ == nullptr || too_small_ == nullptr || dash_page_ == nullptr ||
        apps_page_ == nullptr) {
      return;
    }
    const bool kTooSmall =
        width() < kCompactMinWidth || height() < kCompactMinHeight;
    shell_->setCurrentWidget(kTooSmall ? too_small_ : shell_->widget(0));
    if (kTooSmall) {
      return;
    }
    const bool kCompact = width() < kFullMinWidth || height() < kFullMinHeight;
    ApplyChrome(kCompact);
    dash_page_->SetCompact(kCompact);
    apps_page_->SetCompact(kCompact);
  }

  void ApplyChrome(bool compact) {
    if (root_layout_ == nullptr || header_layout_ == nullptr ||
        nav_layout_ == nullptr) {
      return;
    }
    const QMargins kMargins(
        compact ? kCompactMarginHorizontal : kFullMarginHorizontal,
        compact ? kCompactMarginTop : kFullMarginTop,
        compact ? kCompactMarginHorizontal : kFullMarginHorizontal,
        compact ? kCompactMarginBottom : kFullMarginBottom);
    const int kRootSpacing = compact ? kCompactSpacing : kFullSpacing;
    const int kHeaderSpacing =
        compact ? kCompactHeaderSpacing : kFullHeaderSpacing;
    const int kNavSpacing = compact ? kCompactNavSpacing : kFullNavSpacing;
    if (root_layout_->contentsMargins() != kMargins) {
      root_layout_->setContentsMargins(kMargins);
    }
    if (root_layout_->spacing() != kRootSpacing) {
      root_layout_->setSpacing(kRootSpacing);
    }
    if (header_layout_->spacing() != kHeaderSpacing) {
      header_layout_->setSpacing(kHeaderSpacing);
    }
    if (nav_layout_->spacing() != kNavSpacing) {
      nav_layout_->setSpacing(kNavSpacing);
    }
  }

  QHBoxLayout* BuildHeader() {
    header_layout_ = new QHBoxLayout;
    auto* header = header_layout_;
    header->setSpacing(kFullHeaderSpacing);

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

    nav_layout_ = new QHBoxLayout;
    auto* nav = nav_layout_;
    nav->setSpacing(kFullNavSpacing);
    for (int i = 0; i < 5; ++i) {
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
    stack_->updateGeometry();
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
    cleaner_page_->Retranslate();
    too_small_->setText(tr("WINDOW TOO SMALL"));
  }

  void Refresh() {
    // Only the visible page samples. A hidden page would burn /proc scans
    // and table rebuilds for pixels nobody sees. Cleaner and Settings sample
    // nothing, hence the empty default branch.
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
      case 3:
      default:
        break;
    }

    meta_->setText(tr("UP %1\nkernel %2")
                       .arg(QString::fromStdString(HostInfo::GetUptime()),
                            QString::fromStdString(HostInfo::GetKernel()))
                       .toUpper());
  }

  QLabel* too_small_ = nullptr;
  QStackedLayout* shell_ = nullptr;
  QVBoxLayout* root_layout_ = nullptr;
  QHBoxLayout* header_layout_ = nullptr;
  QHBoxLayout* nav_layout_ = nullptr;
  QLabel* meta_ = nullptr;
  QTimer* timer_ = nullptr;

  QStackedWidget* stack_ = nullptr;
  DashboardPage* dash_page_ = nullptr;
  AppsPage* apps_page_ = nullptr;
  StoragePage* storage_page_ = nullptr;
  CleanerPage* cleaner_page_ = nullptr;
  SettingsPage* settings_page_ = nullptr;
  QList<QPushButton*> nav_buttons_;
};

QWidget* CreateDashboard(QWidget* parent) { return new Dashboard(parent); }

}  // namespace tauriel

#include "dashboard.moc"
