#include <sys/wait.h>
#include <unistd.h>

#include <QAbstractItemModel>
#include <QApplication>
#include <QBrush>
#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QCompleter>
#include <QCoreApplication>
#include <QDialog>
#include <QFile>
#include <QFontDatabase>
#include <QImage>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QSettings>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStringList>
#include <QTableView>
#include <QTableWidget>
#include <QThread>
#include <QTimer>
#include <array>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "tauriel/applications/package_manager.hpp"
#include "tauriel/applications/startup_manager.hpp"
#include "tauriel/core/host_info.hpp"
#include "tauriel/hardware/disk_health.hpp"
#include "tauriel/hardware/disk_info.hpp"
#include "tauriel/hardware/sensors.hpp"
#include "tauriel/monitoring/cpu/cpu_monitor.hpp"
#include "tauriel/monitoring/gpu/gpu_monitor.hpp"
#include "tauriel/monitoring/network/network_monitor.hpp"
#include "tauriel/monitoring/power/power_monitor.hpp"
#include "tauriel/monitoring/process/process_monitor.hpp"
#include "tauriel/monitoring/storage/storage_monitor.hpp"
#include "tauriel/ui/apps/apps_page.hpp"
#include "tauriel/ui/dashboard/chart.hpp"
#include "tauriel/ui/dashboard/dashboard.hpp"
#include "tauriel/ui/i18n/i18n_table.hpp"
#include "tauriel/ui/settings/config.hpp"
#include "tauriel/ui/storage/storage_page.hpp"

#define CHECK(cond)                                                      \
  do {                                                                   \
    if (!(cond)) {                                                       \
      (void)std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, \
                         #cond);                                         \
      return 1;                                                          \
    }                                                                    \
  } while (0)

namespace {

// Mirror main.cpp so the probe screenshot matches the real app.
void InstallThemeAndFont(QApplication& app) {
  const QStringList kFaces = {
      QStringLiteral(":/fonts/JetBrainsMono-Regular.ttf"),
      QStringLiteral(":/fonts/JetBrainsMono-SemiBold.ttf"),
      QStringLiteral(":/fonts/JetBrainsMono-Bold.ttf"),
  };
  int regular = -1;
  for (const QString& face : kFaces) {
    const int kId = QFontDatabase::addApplicationFont(face);
    if (regular < 0) {
      regular = kId;
    }
  }
  if (regular >= 0) {
    const QStringList kFamilies =
        QFontDatabase::applicationFontFamilies(regular);
    if (!kFamilies.isEmpty()) {
      QApplication::setFont(QFont(kFamilies.constFirst()));
    }
  }

  QFile theme(QStringLiteral(":/theme.qss"));
  if (theme.open(QIODevice::ReadOnly | QIODevice::Text)) {
    app.setStyleSheet(QString::fromUtf8(theme.readAll()));
  }
}

bool WriteBytes(const std::filesystem::path& path, int size, char value) {
  QFile file(QString::fromStdString(path.string()));
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    return false;
  }
  return file.write(QByteArray(size, value)) == size;
}

bool WriteTextFile(const std::filesystem::path& path, const std::string& body) {
  QFile file(QString::fromStdString(path.string()));
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    return false;
  }
  return file.write(body.data(), static_cast<qint64>(body.size())) ==
         static_cast<qint64>(body.size());
}

bool WritePowerBatteryFixture(const std::filesystem::path& root) {
  const std::filesystem::path kDir = root / "BAT0";
  std::error_code ec;
  std::filesystem::create_directories(kDir, ec);
  if (ec) {
    return false;
  }
  return WriteTextFile(kDir / "type", "Battery\n") &&
         WriteTextFile(kDir / "present", "1\n") &&
         WriteTextFile(kDir / "capacity", "82\n") &&
         WriteTextFile(kDir / "status", "Charging\n") &&
         WriteTextFile(kDir / "power_now", "10000000\n") &&
         WriteTextFile(kDir / "voltage_now", "15800000\n") &&
         WriteTextFile(kDir / "current_now", "780000\n") &&
         WriteTextFile(kDir / "energy_now", "20000000\n") &&
         WriteTextFile(kDir / "energy_full", "50000000\n");
}

bool WritePowerAcFixture(const std::filesystem::path& root) {
  const std::filesystem::path kDir = root / "AC";
  std::error_code ec;
  std::filesystem::create_directories(kDir, ec);
  if (ec) {
    return false;
  }
  return WriteTextFile(kDir / "type", "Mains\n") &&
         WriteTextFile(kDir / "online", "1\n") &&
         WriteTextFile(kDir / "voltage_now", "20000000\n") &&
         WriteTextFile(kDir / "current_now", "3250000\n") &&
         WriteTextFile(kDir / "power_now", "65000000\n");
}

bool WritePowerHostLikeFixture(const std::filesystem::path& root) {
  std::error_code ec;
  std::filesystem::remove_all(root, ec);
  if (ec) {
    return false;
  }
  const std::filesystem::path kBatteryDir = root / "BAT0";
  const std::filesystem::path kDcDir = root / "ADP1";
  std::filesystem::create_directories(kBatteryDir, ec);
  if (ec) {
    return false;
  }
  std::filesystem::create_directories(kDcDir, ec);
  if (ec) {
    return false;
  }
  // Host-like HP battery: Full with voltage/energy only, no power_now or
  // current_now. ADP1 carries only online=1, so its metrics stay unavailable
  // and missing battery fields are omitted rather than fabricated as zero.
  return WriteTextFile(kBatteryDir / "type", "Battery\n") &&
         WriteTextFile(kBatteryDir / "present", "1\n") &&
         WriteTextFile(kBatteryDir / "capacity", "100\n") &&
         WriteTextFile(kBatteryDir / "status", "Full\n") &&
         WriteTextFile(kBatteryDir / "voltage_now", "16227000\n") &&
         WriteTextFile(kBatteryDir / "energy_now", "70070000\n") &&
         WriteTextFile(kBatteryDir / "energy_full", "70070000\n") &&
         WriteTextFile(kDcDir / "type", "Mains\n") &&
         WriteTextFile(kDcDir / "online", "1\n");
}

bool RestorePowerFixtures(const std::filesystem::path& root) {
  std::error_code ec;
  std::filesystem::remove_all(root, ec);
  if (ec) {
    return false;
  }
  return WritePowerBatteryFixture(root) && WritePowerAcFixture(root);
}

QWidget* FindCardByTitle(QWidget* root, const QString& title) {
  if (root == nullptr) {
    return nullptr;
  }
  for (QWidget* card : root->findChildren<QWidget*>(QStringLiteral("card"))) {
    auto* label = card->findChild<QLabel*>(QStringLiteral("cardTitle"));
    if (label != nullptr && label->text() == title) {
      return card;
    }
  }
  return nullptr;
}

bool LabelFits(const QLabel* label) {
  if (label == nullptr || !label->isVisible()) {
    return false;
  }
  return label->wordWrap() ||
         label->width() >=
             label->fontMetrics().horizontalAdvance(label->text());
}

bool WaitFor(const std::function<bool()>& predicate, int timeout_ms = 5000) {
  const auto kDeadline =
      std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  while (std::chrono::steady_clock::now() < kDeadline) {
    QCoreApplication::processEvents();
    if (predicate()) {
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  QCoreApplication::processEvents();
  return predicate();
}

bool SetFileAgeDays(const std::filesystem::path& path, int days) {
  std::error_code ec;
  std::filesystem::last_write_time(
      path,
      std::filesystem::file_time_type::clock::now() -
          std::chrono::hours(24 * days),
      ec);
  return !ec;
}

bool CleanerLayoutFits(QWidget* page, bool expect_progress = false) {
  if (page == nullptr) {
    return false;
  }
  const QRect kPageRect(QPoint(0, 0), page->size());
  for (const char* name :
       {"cleanerTitle", "cleanerStatus", "cleanerScan", "cleanerCancel",
        "cleanerReview", "cleanerSelectAll", "cleanerFilter", "cleanerTable",
        "cleanerCustomPath", "cleanerMode", "cleanerAgeDays"}) {
    auto* widget = page->findChild<QWidget*>(QString::fromLatin1(name));
    if (widget == nullptr || !widget->isVisible()) {
      return false;
    }
    const QRect kRect(widget->mapTo(page, QPoint(0, 0)), widget->size());
    if (!kPageRect.contains(kRect)) {
      return false;
    }
  }
  auto* progress =
      page->findChild<QProgressBar*>(QStringLiteral("cleanerProgress"));
  if (progress == nullptr || progress->isVisible() != expect_progress) {
    return false;
  }
  if (expect_progress) {
    const QRect kProgressRect(progress->mapTo(page, QPoint(0, 0)),
                              progress->size());
    if (!kPageRect.contains(kProgressRect) || kProgressRect.height() < 4) {
      return false;
    }
    auto* status = page->findChild<QWidget*>(QStringLiteral("cleanerStatus"));
    if (status == nullptr) {
      return false;
    }
    const QRect kStatusRect(status->mapTo(page, QPoint(0, 0)), status->size());
    if (kStatusRect.intersects(kProgressRect)) {
      return false;
    }
    for (const char* name : {"cleanerScan", "cleanerCancel", "cleanerReview"}) {
      auto* button = page->findChild<QWidget*>(QString::fromLatin1(name));
      if (button == nullptr || !button->isVisible()) {
        return false;
      }
      const QRect kButtonRect(button->mapTo(page, QPoint(0, 0)),
                              button->size());
      if (kButtonRect.intersects(kProgressRect)) {
        return false;
      }
    }
  }
  for (const char* name : {"cleanerScan", "cleanerCancel", "cleanerReview"}) {
    auto* button = page->findChild<QPushButton*>(QString::fromLatin1(name));
    if (button == nullptr || !button->isVisible() ||
        button->width() < button->sizeHint().width()) {
      return false;
    }
  }
  for (QLabel* label : page->findChildren<QLabel*>()) {
    if (!label->isVisible() || label->wordWrap()) {
      continue;
    }
    if (label->width() <
        label->fontMetrics().horizontalAdvance(label->text())) {
      return false;
    }
  }
  const auto kCards = page->findChildren<QWidget*>(QStringLiteral("card"));
  for (int i = 0; i < kCards.size(); ++i) {
    QWidget* first = kCards.at(i);
    if (!first->isVisible()) {
      continue;
    }
    const QRect kFirst(first->mapTo(page, QPoint(0, 0)), first->size());
    if (!kPageRect.contains(kFirst)) {
      return false;
    }
    for (int j = i + 1; j < kCards.size(); ++j) {
      QWidget* second = kCards.at(j);
      if (!second->isVisible()) {
        continue;
      }
      const QRect kSecond(second->mapTo(page, QPoint(0, 0)), second->size());
      if (kFirst.intersects(kSecond)) {
        return false;
      }
    }
    const auto kChildren = first->findChildren<QWidget*>();
    for (QWidget* a : kChildren) {
      for (QWidget* b : kChildren) {
        if (a == b || a->isAncestorOf(b) || b->isAncestorOf(a) ||
            !a->isVisible() || !b->isVisible()) {
          continue;
        }
        const QRect kRa(a->mapToGlobal(QPoint(0, 0)), a->size());
        const QRect kRb(b->mapToGlobal(QPoint(0, 0)), b->size());
        if (kRa.intersects(kRb)) {
          return false;
        }
      }
    }
  }
  return true;
}

bool ValidNetSpeedText(const QString& text) {
  const QString kSuffix = QStringLiteral(" MBIT/S");
  if (!text.endsWith(kSuffix)) {
    return false;
  }
  const QString kValue = text.left(text.size() - kSuffix.size());
  const QStringList kParts = kValue.split(QLatin1Char('/'));
  if (kParts.isEmpty() || kParts.size() > 2) {
    return false;
  }
  for (const QString& part : kParts) {
    const std::string kCanonical =
        tauriel::NetworkMonitor::NormalizeLinkSpeed(part.toStdString());
    if (kCanonical.empty() || QString::fromStdString(kCanonical) != part) {
      return false;
    }
  }
  return true;
}

bool ValidDisplayedNetSpeed(const QString& text) {
  return text == QStringLiteral("n/a") || ValidNetSpeedText(text);
}

}  // namespace

int main(int argc, char** argv) {
  // Fixture world: copy the .desktop fixtures into a temp XDG tree and
  // repoint the env at it before any widget exists, so the probe can
  // never read or write the real ~/.config/autostart or /etc/xdg/autostart.
  const std::filesystem::path kFixtureDir =
      std::filesystem::path(__FILE__).parent_path().parent_path() / "fixtures";
  std::error_code ec;
  std::filesystem::create_directories("/tmp/opencode", ec);
  CHECK(!ec);  // mkdtemp needs the parent to already exist
  std::string tmp_template = "/tmp/opencode/tauriel-probe-XXXXXX";
  const char* made = mkdtemp(tmp_template.data());
  CHECK(made != nullptr);
  const std::filesystem::path kRoot{tmp_template};
  const std::filesystem::path kConfigHome = kRoot / "config";
  const std::filesystem::path kConfigDirs = kRoot / "system";
  const std::filesystem::path kCacheRoot = kRoot / "cache";
  const std::filesystem::path kDataRoot = kRoot / "data";
  const std::filesystem::path kStateRoot = kRoot / "state";
  std::filesystem::create_directories(kConfigHome, ec);
  CHECK(!ec);
  std::filesystem::create_directories(kConfigDirs, ec);
  CHECK(!ec);
  std::filesystem::create_directories(kCacheRoot, ec);
  CHECK(!ec);
  std::filesystem::create_directories(kDataRoot, ec);
  CHECK(!ec);
  std::filesystem::create_directories(kStateRoot, ec);
  CHECK(!ec);
  std::filesystem::copy(kFixtureDir / "autostart", kConfigHome / "autostart",
                        std::filesystem::copy_options::recursive, ec);
  CHECK(!ec);
  std::filesystem::copy(kFixtureDir / "system-autostart",
                        kConfigDirs / "autostart",
                        std::filesystem::copy_options::recursive, ec);
  CHECK(!ec);
  CHECK(setenv("XDG_CONFIG_HOME", kConfigHome.c_str(), 1) == 0);
  CHECK(setenv("XDG_CONFIG_DIRS", kConfigDirs.c_str(), 1) == 0);
  CHECK(setenv("XDG_CACHE_HOME", kCacheRoot.c_str(), 1) == 0);
  CHECK(setenv("XDG_DATA_HOME", kDataRoot.c_str(), 1) == 0);
  CHECK(setenv("XDG_STATE_HOME", kStateRoot.c_str(), 1) == 0);

  // Directory scanner fixture: alpha is bigger than beta, root file only
  // counts toward totals, nested files aggregate into alpha.
  const std::filesystem::path kScanRoot = kRoot / "scan";
  std::filesystem::create_directories(kScanRoot / "alpha" / "nested", ec);
  CHECK(!ec);
  std::filesystem::create_directories(kScanRoot / "beta", ec);
  CHECK(!ec);
  {
    QFile alpha_a(
        QString::fromStdString((kScanRoot / "alpha" / "a.bin").string()));
    CHECK(alpha_a.open(QIODevice::WriteOnly));
    CHECK(alpha_a.write(QByteArray(2048, 'a')) == 2048);
    alpha_a.close();
    QFile alpha_b(QString::fromStdString(
        (kScanRoot / "alpha" / "nested" / "b.bin").string()));
    CHECK(alpha_b.open(QIODevice::WriteOnly));
    CHECK(alpha_b.write(QByteArray(1024, 'b')) == 1024);
    alpha_b.close();
    QFile beta_c(
        QString::fromStdString((kScanRoot / "beta" / "c.bin").string()));
    CHECK(beta_c.open(QIODevice::WriteOnly));
    CHECK(beta_c.write(QByteArray(512, 'c')) == 512);
    beta_c.close();
    QFile root_d(QString::fromStdString((kScanRoot / "root.bin").string()));
    CHECK(root_d.open(QIODevice::WriteOnly));
    CHECK(root_d.write(QByteArray(256, 'd')) == 256);
    root_d.close();
  }

  // Power fixture: host-independent battery + mains entries. The backend
  // honors TAURIEL_POWER_SUPPLY_PATH as its /sys/class/power_supply root.
  const std::filesystem::path kPowerSupplyRoot = kRoot / "power_supply";
  CHECK(WritePowerBatteryFixture(kPowerSupplyRoot));
  CHECK(WritePowerAcFixture(kPowerSupplyRoot));
  CHECK(setenv("TAURIEL_POWER_SUPPLY_PATH", kPowerSupplyRoot.c_str(), 1) == 0);

  QApplication app(argc, argv);
  InstallThemeAndFont(app);
  CHECK(!app.styleSheet().isEmpty());  // theme must be loaded

  // Cleaner fixtures are created after font/theme setup so any toolkit
  // cache writes do not pollute the isolated cache root.
  std::filesystem::remove_all(kCacheRoot, ec);
  CHECK(!ec);
  std::filesystem::create_directories(kCacheRoot, ec);
  CHECK(!ec);
  const std::filesystem::path kCacheItem = kCacheRoot / "app-cache";
  std::filesystem::create_directories(kCacheItem / "nested", ec);
  CHECK(!ec);
  CHECK(WriteBytes(kCacheItem / "one.bin", 2048, 'a'));
  CHECK(WriteBytes(kCacheItem / "nested" / "two.bin", 1024, 'b'));
  const std::filesystem::path kTrashFiles = kDataRoot / "Trash" / "files";
  const std::filesystem::path kTrashInfo = kDataRoot / "Trash" / "info";
  std::filesystem::create_directories(kTrashFiles, ec);
  CHECK(!ec);
  std::filesystem::create_directories(kTrashInfo, ec);
  CHECK(!ec);
  const std::filesystem::path kTrashData = kTrashFiles / "old.bin";
  CHECK(WriteBytes(kTrashData, 512, 't'));
  {
    QFile info(
        QString::fromStdString((kTrashInfo / "old.bin.trashinfo").string()));
    CHECK(info.open(QIODevice::WriteOnly | QIODevice::Truncate));
    CHECK(info.write("Path=/old.bin\n") > 0);
    info.close();
  }
  const std::filesystem::path kDupesRoot = kRoot / "dupes";
  std::filesystem::create_directories(kDupesRoot, ec);
  CHECK(!ec);
  for (const char* name : {"a.txt", "b.txt", "c.txt"}) {
    CHECK(WriteBytes(kDupesRoot / name, 1024, 'D'));
  }
  CHECK(WriteBytes(kDupesRoot / "unique.txt", 700, 'U'));
  const std::filesystem::path kOldRoot = kRoot / "old";
  std::filesystem::create_directories(kOldRoot, ec);
  CHECK(!ec);
  const std::filesystem::path kOldStable = kOldRoot / "stable.bin";
  const std::filesystem::path kOldChanged = kOldRoot / "changed.bin";
  CHECK(WriteBytes(kOldStable, 2048, 'S'));
  CHECK(WriteBytes(kOldChanged, 1024, 'C'));
  CHECK(SetFileAgeDays(kOldStable, 100));
  CHECK(SetFileAgeDays(kOldChanged, 100));

  QWidget* dash = tauriel::CreateDashboard();
  dash->show();
  QApplication::processEvents();

  auto* pkg = dash->findChild<QTableWidget*>(QStringLiteral("pkgTable"));
  CHECK(pkg != nullptr);
  CHECK(pkg->columnCount() == 2);
  CHECK(pkg->rowCount() > 0);

  auto* filter = dash->findChild<QLineEdit*>(QStringLiteral("pkgFilter"));
  CHECK(filter != nullptr);
  filter->setText(QStringLiteral("zzz_no_such_package_zzz"));
  CHECK(pkg->rowCount() == 0);
  filter->setText(QString());
  CHECK(pkg->rowCount() > 0);

  auto* proc = dash->findChild<QTableWidget*>(QStringLiteral("procTable"));
  CHECK(proc != nullptr);
  CHECK(proc->columnCount() == 5);
  CHECK(proc->rowCount() > 0);
  CHECK(proc->rowCount() <= 200);

  // First painted frame is the zero baseline, not a delta over the ~12 ms
  // of constructor work between two rapid samples.
  for (int r = 0; r < proc->rowCount(); ++r) {
    CHECK(proc->item(r, 2)->text() == QStringLiteral("0.0"));
  }

  // Resource-heavy rows carry the red foreground on every cell; other rows
  // keep the stylesheet color.
  for (int r = 0; r < proc->rowCount(); ++r) {
    tauriel::ProcessInfo info;
    info.cpu_percent = proc->item(r, 2)->text().toDouble();
    info.mem_percent = proc->item(r, 3)->text().toDouble();
    const bool kHeavy = tauriel::ProcessMonitor::IsResourceHeavy(info);
    for (int col = 0; col < proc->columnCount(); ++col) {
      const QVariant kForeground = proc->item(r, col)->data(Qt::ForegroundRole);
      if (kHeavy) {
        CHECK(kForeground.canConvert<QBrush>());
        CHECK(kForeground.value<QBrush>().color() ==
              QColor(QStringLiteral("#e57474")));
      } else {
        CHECK(!kForeground.isValid());
      }
    }
  }

  // Spec: tables render without gridlines.
  CHECK(!pkg->showGrid());
  CHECK(!proc->showGrid());

  CHECK(dash->findChildren<QLabel*>(QStringLiteral("statValue")).size() >= 3);
  CHECK(dash->findChild<QLabel*>(QStringLiteral("axis")) != nullptr);

  // Hazard tape strip is gone; the root paints a solid background.
  CHECK(dash->findChild<QWidget*>(QStringLiteral("headerStripe")) == nullptr);
  CHECK(dash->testAttribute(Qt::WA_StyledBackground));
  CHECK(dash->minimumSize() == QSize(320, 240));

  auto* too_small = dash->findChild<QLabel*>(QStringLiteral("tooSmallText"));
  CHECK(too_small != nullptr);
  CHECK(!too_small->isVisible());
  const auto kRootBg = QColor(QStringLiteral("#141b1e"));

  auto* stack = dash->findChild<QStackedWidget*>();
  CHECK(stack != nullptr);
  CHECK(stack->count() == 5);
  CHECK(stack->widget(0)->objectName() == QStringLiteral("dashboardPage"));
  CHECK(stack->widget(1)->objectName() == QStringLiteral("appsPage"));
  CHECK(stack->widget(2)->objectName() == QStringLiteral("storagePage"));
  CHECK(stack->widget(3)->objectName() == QStringLiteral("cleanerPage"));
  CHECK(stack->widget(4)->objectName() == QStringLiteral("settingsPage"));

  // Power card: top row directly right of Resources, with Battery and DC IN
  // sub-sections fed by the fixture in TAURIEL_POWER_SUPPLY_PATH.
  auto* dashboard_page =
      dash->findChild<QWidget*>(QStringLiteral("dashboardPage"));
  CHECK(dashboard_page != nullptr);
  QWidget* resources_card = FindCardByTitle(dash, QStringLiteral("RESOURCES"));
  CHECK(resources_card != nullptr);
  QWidget* power_card = FindCardByTitle(dash, QStringLiteral("POWER"));
  CHECK(power_card != nullptr);
  auto* power_sub = power_card->findChild<QLabel*>(QStringLiteral("cardSub"));
  CHECK(power_sub != nullptr);
  CHECK(power_sub->text() == QStringLiteral("BATTERY & DC IN"));
  auto* power_battery_section =
      power_card->findChild<QWidget*>(QStringLiteral("powerBatterySection"));
  auto* power_dc_section =
      power_card->findChild<QWidget*>(QStringLiteral("powerDcInSection"));
  CHECK(power_battery_section != nullptr);
  CHECK(power_dc_section != nullptr);
  CHECK(power_battery_section->isVisible());
  CHECK(power_dc_section->isVisible());
  auto* battery_title = power_battery_section->findChild<QLabel*>(
      QStringLiteral("powerSectionTitle"));
  auto* dc_title =
      power_dc_section->findChild<QLabel*>(QStringLiteral("powerSectionTitle"));
  CHECK(battery_title != nullptr);
  CHECK(dc_title != nullptr);
  CHECK(battery_title->text() == QStringLiteral("BATTERY"));
  CHECK(dc_title->text() == QStringLiteral("DC IN"));
  CHECK(battery_title->isVisible());
  CHECK(dc_title->isVisible());
  auto* power_battery_value = power_battery_section->findChild<QLabel*>(
      QStringLiteral("powerBatteryValue"));
  auto* power_battery_state = power_battery_section->findChild<QLabel*>(
      QStringLiteral("powerBatteryState"));
  auto* power_battery_metrics = power_battery_section->findChild<QLabel*>(
      QStringLiteral("powerBatteryMetrics"));
  auto* power_battery_energy = power_battery_section->findChild<QLabel*>(
      QStringLiteral("powerBatteryEnergy"));
  auto* power_dc_state =
      power_dc_section->findChild<QLabel*>(QStringLiteral("powerDcState"));
  auto* power_dc_metrics =
      power_dc_section->findChild<QLabel*>(QStringLiteral("powerDcMetrics"));
  CHECK(power_battery_value != nullptr);
  CHECK(power_battery_state != nullptr);
  CHECK(power_battery_metrics != nullptr);
  CHECK(power_battery_energy != nullptr);
  CHECK(power_dc_state != nullptr);
  CHECK(power_dc_metrics != nullptr);

  dashboard_page->layout()->activate();
  QApplication::processEvents();
  const QRect kPowerPageRect(QPoint(0, 0), dashboard_page->size());
  const QRect kPowerCardRect(power_card->mapTo(dashboard_page, QPoint(0, 0)),
                             power_card->size());
  const QRect kResourcesCardRect(
      resources_card->mapTo(dashboard_page, QPoint(0, 0)),
      resources_card->size());
  CHECK(kPowerPageRect.contains(kPowerCardRect));
  CHECK(kPowerCardRect.left() > kResourcesCardRect.left());
  CHECK(kPowerCardRect.left() >= kResourcesCardRect.right());
  CHECK(kPowerCardRect.top() == kResourcesCardRect.top());

  // Present fixture values at full size, including the energy row.
  CHECK(power_battery_value->isVisible());
  CHECK(power_battery_state->isVisible());
  CHECK(power_battery_metrics->isVisible());
  CHECK(power_battery_energy->isVisible());
  CHECK(power_dc_state->isVisible());
  CHECK(power_dc_metrics->isVisible());
  CHECK(power_battery_value->text() == QStringLiteral("82%"));
  CHECK(power_battery_state->text() == QStringLiteral("Charging"));
  CHECK(power_battery_metrics->text() ==
        QStringLiteral("10.0 W · 15.80 V · 0.78 A"));
  CHECK(power_battery_energy->text() == QStringLiteral("20.0 Wh · 3h 0m"));
  CHECK(power_dc_state->text() == QStringLiteral("Online"));
  CHECK(power_dc_metrics->text() ==
        QStringLiteral("20.00 V · 3.25 A · 65.0 W"));

  {
    auto* power_timer =
        dash->findChild<QTimer*>(QString(), Qt::FindDirectChildrenOnly);
    CHECK(power_timer != nullptr);
    // Missing battery only: honest "No battery detected", never 0%.
    std::error_code power_ec;
    std::filesystem::remove_all(kPowerSupplyRoot / "BAT0", power_ec);
    CHECK(!power_ec);
    QMetaObject::invokeMethod(power_timer, "timeout", Qt::DirectConnection);
    QApplication::processEvents();
    CHECK(power_battery_state->text() == QStringLiteral("No battery detected"));
    CHECK(power_battery_value->text() == QStringLiteral("n/a"));
    CHECK(power_battery_metrics->text() == QStringLiteral("n/a"));
    CHECK(power_battery_energy->text() == QStringLiteral("n/a"));
    CHECK(power_dc_state->text() == QStringLiteral("Online"));
    CHECK(power_dc_metrics->text() ==
          QStringLiteral("20.00 V · 3.25 A · 65.0 W"));

    // Missing DC entry as well.
    power_ec.clear();
    std::filesystem::remove_all(kPowerSupplyRoot / "AC", power_ec);
    CHECK(!power_ec);
    QMetaObject::invokeMethod(power_timer, "timeout", Qt::DirectConnection);
    QApplication::processEvents();
    CHECK(power_dc_state->text() == QStringLiteral("No DC input detected"));
    CHECK(power_dc_metrics->text() == QStringLiteral("n/a"));
    CHECK(power_battery_state->text() == QStringLiteral("No battery detected"));

    // Restore the fixture so later checks see the present state.
    CHECK(WritePowerBatteryFixture(kPowerSupplyRoot));
    CHECK(WritePowerAcFixture(kPowerSupplyRoot));
    QMetaObject::invokeMethod(power_timer, "timeout", Qt::DirectConnection);
    QApplication::processEvents();
    CHECK(power_battery_value->text() == QStringLiteral("82%"));
    CHECK(power_battery_state->text() == QStringLiteral("Charging"));
    CHECK(power_battery_metrics->text() ==
          QStringLiteral("10.0 W · 15.80 V · 0.78 A"));
    CHECK(power_battery_energy->text() == QStringLiteral("20.0 Wh · 3h 0m"));
    CHECK(power_dc_state->text() == QStringLiteral("Online"));
    CHECK(power_dc_metrics->text() ==
          QStringLiteral("20.00 V · 3.25 A · 65.0 W"));

    // Host-like fixture: a Full battery without power_now/current_now shows
    // only measured voltage and energy (no fabricated 0 W/0 A/time), while a
    // Mains entry with only online=1 keeps unavailable metrics as n/a.
    CHECK(WritePowerHostLikeFixture(kPowerSupplyRoot));
    QMetaObject::invokeMethod(power_timer, "timeout", Qt::DirectConnection);
    QApplication::processEvents();
    dashboard_page->layout()->activate();
    QApplication::processEvents();
    CHECK(power_battery_value->text() == QStringLiteral("100%"));
    CHECK(power_battery_state->text() == QStringLiteral("Full"));
    CHECK(power_battery_metrics->text() == QStringLiteral("16.23 V"));
    CHECK(power_battery_energy->text() == QStringLiteral("70.1 Wh"));
    CHECK(power_dc_state->text() == QStringLiteral("Online"));
    CHECK(power_dc_metrics->text() == QStringLiteral("n/a"));
    const std::array<QLabel*, 8> kHostLikePowerLabels = {
        battery_title,         dc_title,
        power_battery_value,   power_battery_state,
        power_battery_metrics, power_battery_energy,
        power_dc_state,        power_dc_metrics,
    };
    const auto kCheckHostLikePowerLabels = [&]() {
      const QRect kCardRect(power_card->mapTo(dashboard_page, QPoint(0, 0)),
                            power_card->size());
      for (QLabel* label : kHostLikePowerLabels) {
        if (!label->isVisible()) {
          return false;
        }
        if (!LabelFits(label)) {
          return false;
        }
        const QRect kLabelRect(label->mapTo(dashboard_page, QPoint(0, 0)),
                               label->size());
        if (!kCardRect.contains(kLabelRect)) {
          return false;
        }
      }
      return true;
    };
    CHECK(kCheckHostLikePowerLabels());
    dash->resize(900, 720);
    QApplication::processEvents();
    QApplication::processEvents();
    dashboard_page->layout()->activate();
    QApplication::processEvents();
    CHECK(kCheckHostLikePowerLabels());
    CHECK(power_battery_energy->isVisible());
    dash->resize(1180, 864);
    QApplication::processEvents();
    QApplication::processEvents();
    dashboard_page->layout()->activate();
    QApplication::processEvents();
    CHECK(power_battery_energy->isVisible());

    // Restore the original explicit-power fixture so subsequent compact,
    // full-size, layout, and formatter checks stay deterministic.
    CHECK(RestorePowerFixtures(kPowerSupplyRoot));
    QMetaObject::invokeMethod(power_timer, "timeout", Qt::DirectConnection);
    QApplication::processEvents();
    dashboard_page->layout()->activate();
    QApplication::processEvents();
    CHECK(power_battery_value->text() == QStringLiteral("82%"));
    CHECK(power_battery_state->text() == QStringLiteral("Charging"));
    CHECK(power_battery_metrics->text() ==
          QStringLiteral("10.0 W · 15.80 V · 0.78 A"));
    CHECK(power_battery_energy->isVisible());
    CHECK(power_battery_energy->text() == QStringLiteral("20.0 Wh · 3h 0m"));
    CHECK(power_dc_state->text() == QStringLiteral("Online"));
    CHECK(power_dc_metrics->text() ==
          QStringLiteral("20.00 V · 3.25 A · 65.0 W"));
  }

  const auto kDashSubs =
      stack->widget(0)->findChildren<QLabel*>(QStringLiteral("cardSub"));
  CHECK(!kDashSubs.isEmpty());
  dash->resize(900, 720);
  QApplication::processEvents();
  QApplication::processEvents();
  dashboard_page->layout()->activate();
  QApplication::processEvents();
  for (QLabel* sub : kDashSubs) {
    CHECK(sub->isVisible());
  }
  // Compact mode is dense but complete: Power labels remain visible.
  CHECK(power_battery_section->isVisible());
  CHECK(power_dc_section->isVisible());
  CHECK(battery_title->isVisible());
  CHECK(dc_title->isVisible());
  CHECK(power_battery_value->isVisible());
  CHECK(power_battery_state->isVisible());
  CHECK(power_battery_metrics->isVisible());
  CHECK(power_dc_state->isVisible());
  CHECK(power_dc_metrics->isVisible());
  CHECK(power_battery_energy->isVisible());
  // The CPU card's Detail button must survive compact mode.
  auto* cpu_open =
      dash->findChild<QPushButton*>(QStringLiteral("cpuDetailOpen"));
  CHECK(cpu_open != nullptr);
  CHECK(cpu_open->isVisible());
  // The network card's Detail button must also survive compact mode.
  auto* net_open =
      dash->findChild<QPushButton*>(QStringLiteral("netDetailOpen"));
  CHECK(net_open != nullptr);
  CHECK(net_open->isVisible());
  auto* net_select =
      dash->findChild<QComboBox*>(QStringLiteral("netIfaceSelect"));
  CHECK(net_select != nullptr);
  CHECK(net_select->isVisible());
  CHECK(net_select->count() >= 1);
  CHECK(net_select->findText(QStringLiteral("lo")) >= 0);
  CHECK(!net_select->currentText().isEmpty());
  auto* net_conn = dash->findChild<QLabel*>(QStringLiteral("netConn"));
  CHECK(net_conn != nullptr);
  CHECK(net_conn->text() == QStringLiteral("CONNECTED") ||
        net_conn->text() == QStringLiteral("DISCONNECTED") ||
        net_conn->text() == QStringLiteral("n/a"));
  auto* net_speed = dash->findChild<QLabel*>(QStringLiteral("netSpeed"));
  CHECK(net_speed != nullptr);
  CHECK(ValidDisplayedNetSpeed(net_speed->text()));
  const QString kOriginalSpeed = net_speed->text();
  auto* net_chart_parent =
      dash->findChild<QWidget*>(QStringLiteral("netChart"));
  CHECK(net_chart_parent != nullptr);
  auto* net_sub_label = net_chart_parent->parentWidget()->findChild<QLabel*>(
      QStringLiteral("cardSub"));
  CHECK(net_sub_label != nullptr);
  const QString kOriginalIface = net_select->currentText();
  CHECK(net_sub_label->text() == kOriginalIface.toUpper());
  const int kLoIndex = net_select->findText(QStringLiteral("lo"));
  CHECK(kLoIndex >= 0);
  if (kOriginalIface != QStringLiteral("lo")) {
    net_select->setCurrentIndex(kLoIndex);
    QApplication::processEvents();
    CHECK(net_select->currentText() == QStringLiteral("lo"));
    CHECK(net_sub_label->text() == QStringLiteral("LO"));
    CHECK(net_speed->text() == QStringLiteral("n/a"));
    net_select->setCurrentIndex(net_select->findText(kOriginalIface));
    QApplication::processEvents();
    CHECK(net_sub_label->text() == kOriginalIface.toUpper());
    CHECK(net_speed->text() == kOriginalSpeed);
  }
  // Compact must never clip text: legends keep their full advance width and
  // the button keeps its sizeHint, or the label renders mid-word ("SYSTE").
  bool fits = true;
  for (QLabel* text : dash->findChildren<QLabel*>(QStringLiteral("legend"))) {
    if (!text->isVisible()) {
      continue;  // hidden at compact (secondary lines dropped wholesale)
    }
    fits = fits &&
           text->width() >= text->fontMetrics().horizontalAdvance(text->text());
  }
  fits = fits && cpu_open->width() >= cpu_open->sizeHint().width();
  fits = fits && net_open->width() >= net_open->sizeHint().width();
  const std::array<QLabel*, 7> kPowerLabels = {
      battery_title,         dc_title,
      power_battery_value,   power_battery_state,
      power_battery_metrics, power_dc_state,
      power_dc_metrics,
  };
  for (QLabel* label : kPowerLabels) {
    fits = fits && LabelFits(label);
  }
  // Heatmaps paint every column out to the right edge (axis "now"), not just
  // up to sizeHint; an unpainted edge leaves the card background showing.
  for (QWidget* widget : dash->findChildren<QWidget*>()) {
    auto* heat = dynamic_cast<tauriel::HeatmapGrid*>(widget);
    if (heat == nullptr) {
      continue;
    }
    QImage img(heat->size(), QImage::Format_ARGB32);
    img.fill(Qt::transparent);
    heat->render(&img);
    fits =
        fits && qAlpha(img.pixel(heat->width() - 4, heat->height() - 2)) == 255;
  }
  CHECK(fits);
  // The chart ceiling must cover BOTH series: with an upload-heavy sample
  // (tx >> rx) the dashed upload line has to stay inside the plot area,
  // not scale off the top of the widget.
  tauriel::AreaChart plot;
  plot.resize(300, 150);
  plot.SetSeries({0.5, 0.5});
  plot.SetSecondarySeries({50.0, 50.0});
  QImage plot_img(plot.size(), QImage::Format_ARGB32);
  plot_img.fill(Qt::transparent);
  plot.render(&plot_img);
  bool upload_line_seen = false;
  for (int y = 0; y < plot_img.height() / 4 && !upload_line_seen; ++y) {
    for (int x = 0; x < plot_img.width(); ++x) {
      const QColor kPixel = plot_img.pixelColor(x, y);
      // The dashed upload stroke (#b3b9b8) blends toward the opaque panel
      // background but stays a light neutral gray; the panel, grid lines
      // and the green download series are all darker or tinted.
      if (kPixel.red() > 90 && qAbs(kPixel.red() - kPixel.green()) < 15 &&
          qAbs(kPixel.green() - kPixel.blue()) < 15) {
        upload_line_seen = true;
      }
    }
  }
  CHECK(upload_line_seen);
  // The network card's badge reads MB/s, not the CPU card's percent sign.
  auto* net_chart_widget =
      dash->findChild<QWidget*>(QStringLiteral("netChart"));
  CHECK(net_chart_widget != nullptr);
  auto* net_chart = dynamic_cast<tauriel::AreaChart*>(net_chart_widget);
  CHECK(net_chart != nullptr);
  CHECK(!net_chart->BadgeText().contains(QLatin1Char('%')));
  CHECK(net_chart->BadgeText().contains(QStringLiteral("MB/s")));

  // Direct chart accessor edges: min size, suffix badge, cell geometry.
  tauriel::AreaChart accessor_chart;
  accessor_chart.SetMinHeight(64);
  CHECK(accessor_chart.minimumSizeHint() == QSize(160, 64));
  accessor_chart.SetSeries({1.0, 2.5});
  accessor_chart.SetBadgeSuffix(QStringLiteral(" MB/s"));
  CHECK(accessor_chart.BadgeText() == QStringLiteral("2.5 MB/s"));
  accessor_chart.SetSeries({0.002});
  CHECK(accessor_chart.BadgeText() == QStringLiteral("0.002 MB/s"));
  CHECK(tauriel::FormatChartNumber(0.0) == QStringLiteral("0.0"));
  CHECK(tauriel::FormatChartNumber(0.04) == QStringLiteral("0.04"));
  CHECK(tauriel::FormatChartNumber(2.5) == QStringLiteral("2.5"));
  tauriel::HeatmapGrid heat;
  CHECK(heat.sizeHint() == QSize(200, 14));
  heat.SetCellSize(10, 2);
  heat.SetCells({{0.5, 0.5}, {-1.0, 0.5}});
  CHECK(heat.sizeHint() == QSize(22, 22));
  tauriel::DonutChart donut;
  CHECK(donut.minimumSizeHint() == QSize(120, 120));
  donut.SetMinSide(80);
  CHECK(donut.minimumSizeHint() == QSize(80, 80));

  // Power display formatters and sysfs parsers (deterministic helpers).
  CHECK(tauriel::PowerMonitor::FormatWatts(12.345) == "12.3 W");
  CHECK(tauriel::PowerMonitor::FormatWatts(-1.0) == "n/a");
  CHECK(tauriel::PowerMonitor::FormatVolts(15.8) == "15.80 V");
  CHECK(tauriel::PowerMonitor::FormatAmps(0.78) == "0.78 A");
  CHECK(tauriel::PowerMonitor::FormatWattHours(45.2) == "45.2 Wh");
  CHECK(tauriel::PowerMonitor::FormatRemainingHours(1.5) == "1h 30m");
  CHECK(tauriel::PowerMonitor::FormatRemainingHours(0.5) == "30m");
  CHECK(tauriel::PowerMonitor::FormatRemainingHours(-1.0) == "n/a");
  CHECK(tauriel::PowerMonitor::ParseCapacity("82\n") == 82);
  CHECK(tauriel::PowerMonitor::ParseCapacity("82") == 82);
  CHECK(tauriel::PowerMonitor::ParseCapacity("") == -1);
  CHECK(tauriel::PowerMonitor::ParseCapacity("garbage") == -1);
  CHECK(tauriel::PowerMonitor::ParseStatus("Charging\n") ==
        tauriel::PowerStatus::kCharging);
  CHECK(tauriel::PowerMonitor::ParseStatus("Discharging") ==
        tauriel::PowerStatus::kDischarging);
  CHECK(tauriel::PowerMonitor::ParseStatus("Full") ==
        tauriel::PowerStatus::kFull);
  CHECK(tauriel::PowerMonitor::ParseStatus("Not charging") ==
        tauriel::PowerStatus::kNotCharging);
  CHECK(tauriel::PowerMonitor::ParseStatus("Unknown") ==
        tauriel::PowerStatus::kUnknown);
  CHECK(tauriel::PowerMonitor::ParseStatus("") ==
        tauriel::PowerStatus::kUnknown);

  if (argc > 4) {
    dash->grab().save(QString::fromLocal8Bit(argv[4]));
  }
  // No sibling widgets overlap inside any card at the compact floor.
  for (QWidget* card : dash->findChildren<QWidget*>(QStringLiteral("card"))) {
    const auto kIds = card->findChildren<QWidget*>();
    for (QWidget* a : kIds) {
      for (QWidget* b : kIds) {
        if (a == b || a->isAncestorOf(b) || b->isAncestorOf(a) ||
            !a->isVisible() || !b->isVisible()) {
          continue;
        }
        const QRect kRa(a->mapToGlobal(QPoint(0, 0)), a->size());
        const QRect kRb(b->mapToGlobal(QPoint(0, 0)), b->size());
        CHECK(!kRa.intersects(kRb));
      }
    }
  }
  // Below 900x720 the dashboard is replaced by one centered message over a
  // solid background, so a 938x494 window never shows clipped widgets.
  dash->resize(938, 494);
  QApplication::processEvents();
  QApplication::processEvents();
  CHECK(too_small->isVisible());
  CHECK(too_small->text() == QStringLiteral("WINDOW TOO SMALL"));
  CHECK(!cpu_open->isVisible());
  CHECK(dash->grab().toImage().pixelColor(0, 0) == kRootBg);

  dash->resize(1180, 864);
  QApplication::processEvents();
  QApplication::processEvents();
  CHECK(!too_small->isVisible());
  CHECK(dash->grab().toImage().pixelColor(2, 2) == kRootBg);
  for (QLabel* sub : kDashSubs) {
    CHECK(sub->isVisible());
  }
  CHECK(net_speed->isVisible());
  CHECK(ValidDisplayedNetSpeed(net_speed->text()));
  CHECK(power_battery_energy->isVisible());
  CHECK(power_battery_energy->text() == QStringLiteral("20.0 Wh · 3h 0m"));
  const QRect kFullPowerPageRect(QPoint(0, 0), dashboard_page->size());
  const QRect kFullPowerCardRect(
      power_card->mapTo(dashboard_page, QPoint(0, 0)), power_card->size());
  CHECK(kFullPowerPageRect.contains(kFullPowerCardRect));

  QWidget* gpu_card = nullptr;
  for (QWidget* card : dash->findChildren<QWidget*>(QStringLiteral("card"))) {
    auto* title = card->findChild<QLabel*>(QStringLiteral("cardTitle"));
    if (title != nullptr && title->text() == QStringLiteral("GPU")) {
      gpu_card = card;
      break;
    }
  }
  CHECK(gpu_card != nullptr);
  auto* gpu_sub = gpu_card->findChild<QLabel*>(QStringLiteral("cardSub"));
  CHECK(gpu_sub != nullptr);
  CHECK(gpu_sub->isVisible());
  // The Power fixture checks above forced extra dashboard refreshes, so
  // refresh once more and sample immediately to keep the GPU comparison
  // against the same tick instead of an older UI value.
  auto* gpu_timer =
      dash->findChild<QTimer*>(QString(), Qt::FindDirectChildrenOnly);
  CHECK(gpu_timer != nullptr);
  QMetaObject::invokeMethod(gpu_timer, "timeout", Qt::DirectConnection);
  QApplication::processEvents();
  const tauriel::GpuInfo kGpu = tauriel::GpuMonitor::GetGpuInfo();
  QString expected_gpu_name = kGpu.model.empty()
                                  ? QString::fromStdString(kGpu.driver)
                                  : QString::fromStdString(kGpu.model);
  expected_gpu_name = expected_gpu_name.isEmpty() ? QStringLiteral("n/a")
                                                  : expected_gpu_name.toUpper();
  if (expected_gpu_name.size() > 48) {
    expected_gpu_name = expected_gpu_name.left(47) + QStringLiteral("…");
  }
  CHECK(gpu_sub->text() == expected_gpu_name);
  CHECK(gpu_sub->width() >=
        gpu_sub->fontMetrics().horizontalAdvance(gpu_sub->text()));
  const QRect kDashRect(QPoint(0, 0), dashboard_page->size());
  const QRect kGpuCardRect(gpu_card->mapTo(dashboard_page, QPoint(0, 0)),
                           gpu_card->size());
  CHECK(kDashRect.contains(kGpuCardRect));

  const std::array<const char*, 6> kGpuLegendNames = {"UTIL", "VRAM",  "GTT",
                                                      "TEMP", "CLOCK", "POWER"};
  const auto kGpuNames =
      gpu_card->findChildren<QLabel*>(QStringLiteral("legend"));
  const auto kGpuValues =
      gpu_card->findChildren<QLabel*>(QStringLiteral("legendValue"));
  CHECK(kGpuNames.size() == static_cast<qsizetype>(kGpuLegendNames.size()));
  CHECK(kGpuValues.size() == static_cast<qsizetype>(kGpuLegendNames.size()));
  const std::array<QString, 6> kExpectedGpuValues = {
      kGpu.util_percent < 0
          ? QStringLiteral("n/a")
          : QStringLiteral("%1%").arg(kGpu.util_percent, 0, 'f', 0),
      kGpu.vram_percent < 0
          ? QStringLiteral("n/a")
          : QStringLiteral("%1%").arg(kGpu.vram_percent, 0, 'f', 0),
      kGpu.gtt_percent < 0
          ? QStringLiteral("n/a")
          : QStringLiteral("%1%").arg(kGpu.gtt_percent, 0, 'f', 0),
      kGpu.temp_c < 0 ? QStringLiteral("n/a")
                      : QStringLiteral("%1°C").arg(kGpu.temp_c, 0, 'f', 0),
      kGpu.clock_mhz < 0
          ? QStringLiteral("n/a")
          : QStringLiteral("%1 MHz").arg(kGpu.clock_mhz, 0, 'f', 0),
      kGpu.power_w >= 0.0
          ? QString::fromStdString(
                tauriel::PowerMonitor::FormatWatts(kGpu.power_w))
          : QStringLiteral("n/a"),
  };
  for (std::size_t i = 0; i < kGpuLegendNames.size(); ++i) {
    const auto kIndex = static_cast<qsizetype>(i);
    CHECK(kGpuNames.at(kIndex)->text() ==
          QString::fromLatin1(kGpuLegendNames[i]));
    CHECK(kGpuValues.at(kIndex)->text() == kExpectedGpuValues[i]);
  }

  if (argc > 1) {
    dash->grab().save(QString::fromLocal8Bit(argv[1]));
  }

  // Five nav buttons in visual order: Dashboard, Apps, Storage, Cleaner,
  // Settings; labels come from the Dashboard translation context.
  const std::array<const char*, 5> kNavLabels = {"DASHBOARD", "APPS", "STORAGE",
                                                 "CLEANER", "SETTINGS"};
  std::array<QPushButton*, 5> nav_buttons{};
  int nav_count = 0;
  for (QPushButton* button : dash->findChildren<QPushButton*>()) {
    if (button->objectName() != QStringLiteral("navOn") &&
        button->objectName() != QStringLiteral("navOff")) {
      continue;
    }
    ++nav_count;
    for (std::size_t i = 0; i < kNavLabels.size(); ++i) {
      if (button->text() == QString::fromLatin1(kNavLabels[i])) {
        nav_buttons[i] = button;
      }
    }
  }
  CHECK(nav_count == 5);
  for (QPushButton* button : nav_buttons) {
    CHECK(button != nullptr);
  }
  for (std::size_t i = 0; i + 1 < nav_buttons.size(); ++i) {
    CHECK(nav_buttons[i]->mapTo(dash, QPoint(0, 0)).x() <
          nav_buttons[i + 1]->mapTo(dash, QPoint(0, 0)).x());
  }
  auto* nav_dash = nav_buttons[0];
  auto* nav_apps = nav_buttons[1];
  auto* nav_cleaner = nav_buttons[3];
  CHECK(nav_dash != nullptr);
  CHECK(nav_apps != nullptr);
  CHECK(nav_cleaner != nullptr);
  CHECK(dash->height() == 864);  // ctor default
  // A full Refresh settles the layout's true minimum height to 1127 (the
  // older 947/1030 reads were mid-transition cache; the pre-power baseline
  // also settles to 1127 after a refresh). Still guards bloat vs the
  // pre-split 1502; the message page covers below the 900x720 floor.
  CHECK(dash->minimumSizeHint().height() <= 1200);
  CHECK(!proc->isVisible());  // apps page starts hidden
  CHECK(nav_dash->objectName() == QStringLiteral("navOn"));
  CHECK(nav_apps->objectName() == QStringLiteral("navOff"));

  nav_apps->click();
  QApplication::processEvents();
  CHECK(proc->isVisible() && pkg->isVisible());
  CHECK(nav_apps->objectName() == QStringLiteral("navOn"));
  CHECK(nav_dash->objectName() == QStringLiteral("navOff"));
  // Navigation must not trigger a sample: first frame stays zero.
  for (int r = 0; r < proc->rowCount(); ++r) {
    CHECK(proc->item(r, 2)->text() == QStringLiteral("0.0"));
  }

  nav_apps->click();  // rapid double click must not corrupt state
  QApplication::processEvents();
  CHECK(proc->isVisible());
  CHECK(nav_apps->objectName() == QStringLiteral("navOn"));

  nav_dash->click();
  QApplication::processEvents();
  CHECK(!proc->isVisible());
  CHECK(pkg->rowCount() > 0);  // data survives the round trip

  nav_apps->click();  // end on the apps page
  QApplication::processEvents();
  CHECK(proc->isVisible());
  {
    // The action column must never clip its buttons: a stale cell-widget
    // rect leaves DELETE narrower than its sizeHint and it renders as
    // "ELET" in the painted table.
    auto* st = dash->findChild<QTableWidget*>(QStringLiteral("startupTable"));
    for (QPushButton* b : st->findChildren<QPushButton*>()) {
      if (b->isVisible()) {
        CHECK(b->width() >= b->sizeHint().width());
      }
    }
  }
  if (argc > 2) {
    dash->grab().save(QString::fromLocal8Bit(argv[2]));
  }

  // Startup Apps: everything below reads and writes only the temp XDG
  // tree installed at the top of main, never the real autostart dirs.
  auto* startup =
      dash->findChild<QTableWidget*>(QStringLiteral("startupTable"));
  CHECK(startup != nullptr);
  CHECK(startup->rowCount() == 4);  // alpha, beta, delta, gamma
  // The user copy of alpha carries a different Name than the system copy,
  // so row 0 proves the merge let the user file win.
  CHECK(startup->item(0, 0)->text() == QStringLiteral("Tauriel FX Alpha"));

  const std::filesystem::path kUserAutostart = kRoot / "config" / "autostart";

  // Toggle: gamma is system-only and enabled, so switching it off must
  // drop a user override holding Hidden=true onto disk.
  auto* gamma_check = qobject_cast<QCheckBox*>(startup->cellWidget(3, 2));
  CHECK(gamma_check != nullptr);
  gamma_check->click();
  QApplication::processEvents();
  QFile gamma_file(QString::fromStdString(
      (kUserAutostart / "tauriel-fx-gamma.desktop").string()));
  CHECK(gamma_file.open(QIODevice::ReadOnly | QIODevice::Text));
  CHECK(QString::fromUtf8(gamma_file.readAll())
            .contains(QStringLiteral("Hidden=true")));
  gamma_file.close();

  // Edit: the dialog opens with all five fields prefilled from the row,
  // and saving rewrites the governing user file on disk.
  auto* row0_actions = startup->cellWidget(0, 3);
  CHECK(row0_actions != nullptr);
  auto* edit_btn =
      row0_actions->findChild<QPushButton*>(QStringLiteral("startupEdit"));
  CHECK(edit_btn != nullptr);
  edit_btn->click();
  QApplication::processEvents();
  auto* edit_dialog = dash->findChild<QDialog*>(QStringLiteral("startupEdit"));
  CHECK(edit_dialog != nullptr);
  CHECK(edit_dialog->isVisible());
  const auto kFields = edit_dialog->findChildren<QLineEdit*>();
  CHECK(kFields.size() == 5);
  QStringList prefill;
  for (QLineEdit* field : kFields) {
    prefill << field->text();
  }
  prefill.sort();
  QStringList expected{
      QStringLiteral("Tauriel FX Alpha"),    QStringLiteral("Alpha Switcher"),
      QStringLiteral("Alpha startup entry"), QStringLiteral("alpha-icon"),
      QStringLiteral("echo alpha"),
  };
  expected.sort();
  CHECK(prefill == expected);
  QLineEdit* name_field = nullptr;
  for (QLineEdit* field : kFields) {
    if (field->text() == QStringLiteral("Tauriel FX Alpha")) {
      name_field = field;
    }
  }
  CHECK(name_field != nullptr);
  name_field->setText(QStringLiteral("Tauriel FX Alpha Edited"));
  auto* save_btn =
      edit_dialog->findChild<QPushButton*>(QStringLiteral("startupSave"));
  CHECK(save_btn != nullptr);
  save_btn->click();
  QApplication::processEvents();
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  QFile alpha_file(QString::fromStdString(
      (kUserAutostart / "tauriel-fx-alpha.desktop").string()));
  CHECK(alpha_file.open(QIODevice::ReadOnly | QIODevice::Text));
  CHECK(QString::fromUtf8(alpha_file.readAll())
            .contains(QStringLiteral("Name=Tauriel FX Alpha Edited")));
  alpha_file.close();

  // Delete: the confirm box names the row's file; No keeps it on disk,
  // Yes removes it (read back from disk, not just widget state).
  auto* row1_actions = startup->cellWidget(1, 3);
  CHECK(row1_actions != nullptr);
  auto* delete_btn =
      row1_actions->findChild<QPushButton*>(QStringLiteral("startupDelete"));
  CHECK(delete_btn != nullptr);
  const std::filesystem::path kBetaFile =
      kUserAutostart / "tauriel-fx-beta.desktop";
  delete_btn->click();
  QApplication::processEvents();
  auto* del_confirm =
      dash->findChild<QMessageBox*>(QStringLiteral("startupDeleteConfirm"));
  CHECK(del_confirm != nullptr);
  CHECK(del_confirm->isVisible());
  CHECK(
      del_confirm->text().contains(QStringLiteral("tauriel-fx-beta.desktop")));
  del_confirm->button(QMessageBox::No)->click();
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  CHECK(QFile::exists(
      QString::fromStdString(kBetaFile.string())));  // No keeps it

  delete_btn->click();  // the No path never reloaded the table
  QApplication::processEvents();
  del_confirm =
      dash->findChild<QMessageBox*>(QStringLiteral("startupDeleteConfirm"));
  CHECK(del_confirm != nullptr);
  del_confirm->button(QMessageBox::Yes)->click();
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  CHECK(!QFile::exists(
      QString::fromStdString(kBetaFile.string())));  // Yes removes it
  CHECK(startup->rowCount() == 3);

  // Compact floor: at 900x720 every apps-page table stays inside its card.
  dash->resize(900, 720);
  QApplication::processEvents();
  QApplication::processEvents();
  for (const char* name : {"pkgTable", "procTable", "startupTable"}) {
    auto* table = dash->findChild<QTableWidget*>(QString::fromUtf8(name));
    CHECK(table != nullptr);
    CHECK(table->isVisible());
    CHECK(table->geometry().bottom() <= table->parentWidget()->height());
  }

  // Sorting moves rows: the clicked row's identity must travel with it,
  // never stay at the old visual position.
  proc->sortItems(0, Qt::DescendingOrder);
  const QString kPid0 = proc->item(0, 0)->text();
  proc->cellDoubleClicked(0, 0);
  auto* dialog = dash->findChild<QDialog*>(QStringLiteral("procDetail"));
  CHECK(dialog != nullptr);
  CHECK(dialog->isVisible());
  auto* detail_table =
      dialog->findChild<QTableWidget*>(QStringLiteral("procDetailTable"));
  CHECK(detail_table != nullptr);
  bool has_pid = false;
  for (int r = 0; r < detail_table->rowCount(); ++r) {
    QTableWidgetItem* value_cell = detail_table->item(r, 1);
    if (value_cell != nullptr && value_cell->text() == kPid0) {
      has_pid = true;
    }
  }
  CHECK(has_pid);  // the clicked row's pid is shown
  bool has_children = false;
  for (int r = 0; r < detail_table->rowCount(); ++r) {
    QTableWidgetItem* field_cell = detail_table->item(r, 0);
    QTableWidgetItem* value_cell = detail_table->item(r, 1);
    if (field_cell != nullptr &&
        field_cell->text() == QStringLiteral("CHILDREN") &&
        value_cell != nullptr && !value_cell->text().isEmpty()) {
      has_children = true;
    }
  }
  CHECK(has_children);  // CHILDREN row exists with a value
  // Row heights must already be measured at the final column widths:
  // re-measuring after show() must be a no-op. Measuring before the table
  // enters the layout computed wrap heights against the pre-layout width
  // (a 227px CMD row), which then failed to paint - the empty CMD row bug.
  int cmd_row = -1;
  for (int r = 0; r < detail_table->rowCount(); ++r) {
    if (detail_table->item(r, 0)->text() == QStringLiteral("CMD")) {
      cmd_row = r;
    }
  }
  CHECK(cmd_row >= 0);
  const int kCmdHeight = detail_table->rowHeight(cmd_row);
  detail_table->resizeRowsToContents();
  CHECK(detail_table->rowHeight(cmd_row) == kCmdHeight);
  // Opening the dialog must not sample: first frame stays zero (anti-fake-CPU).
  for (int r = 0; r < proc->rowCount(); ++r) {
    CHECK(proc->item(r, 2)->text() == QStringLiteral("0.0"));
  }
  if (argc > 3) {
    dialog->grab().save(QString::fromLocal8Bit(argv[3]));
  }
  auto* close_btn =
      dialog->findChild<QPushButton*>(QStringLiteral("procDetailClose"));
  CHECK(close_btn != nullptr);
  close_btn->click();  // synchronous hide; WA_DeleteOnClose defers deletion
  CHECK(!dialog->isVisible());
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

  const pid_t kVictim = fork();
  if (kVictim == 0) {
    execlp("sh", "sh", "-c", "while :; do :; done",
           static_cast<char*>(nullptr));
    _exit(127);
  }
  CHECK(kVictim > 0);
  const pid_t kWatchdog = fork();
  if (kWatchdog == 0) {
    sleep(30);
    kill(kVictim, SIGKILL);
    _exit(0);
  }
  if (kWatchdog < 0) {
    kill(kVictim, SIGKILL);  // no watchdog: never leak the burner
  }
  CHECK(kWatchdog > 0);

  // Table holds only the top 200 by CPU (this machine runs ~300), so wait
  // up to 3 s for 1 Hz refreshes to pull the burner in.
  int victim_row = -1;
  for (int i = 0; i < 600 && victim_row < 0; ++i) {
    QCoreApplication::processEvents();
    QThread::msleep(10);
    for (int r = 0; r < proc->rowCount(); ++r) {
      if (proc->item(r, 0)->text() == QString::number(kVictim)) {
        victim_row = r;
      }
    }
  }
  CHECK(victim_row >= 0);

  proc->cellDoubleClicked(victim_row, 0);
  dialog = dash->findChild<QDialog*>(QStringLiteral("procDetail"));
  CHECK(dialog != nullptr);
  CHECK(dialog->isVisible());
  auto* sigterm =
      dialog->findChild<QPushButton*>(QStringLiteral("procDetailSigterm"));
  auto* sigkill =
      dialog->findChild<QPushButton*>(QStringLiteral("procDetailSigkill"));
  CHECK(sigterm != nullptr);
  CHECK(sigkill != nullptr);
  auto* status = dialog->findChild<QLabel*>(QStringLiteral("procDetailStatus"));
  CHECK(status != nullptr);
  CHECK(status->text().isEmpty());
  detail_table =
      dialog->findChild<QTableWidget*>(QStringLiteral("procDetailTable"));
  CHECK(detail_table != nullptr);
  CHECK(detail_table->horizontalScrollBarPolicy() == Qt::ScrollBarAlwaysOff);
  if (argc > 3) {
    dialog->grab().save(QStringLiteral("/tmp/opencode/page-proc-kill.png"));
  }

  // Cancel path: confirm opens, No changes nothing.
  sigterm->click();
  auto* confirm =
      dash->findChild<QMessageBox*>(QStringLiteral("procKillConfirm"));
  CHECK(confirm != nullptr);
  CHECK(confirm->isVisible());
  CHECK(confirm->text().contains(QString::number(kVictim)));
  CHECK(confirm->text().contains(QStringLiteral("SIGTERM")));
  CHECK(confirm->icon() == QMessageBox::NoIcon);  // monochrome: no amber
  if (argc > 3) {
    confirm->grab().save(QStringLiteral("/tmp/opencode/page-proc-confirm.png"));
  }
  confirm->button(QMessageBox::No)->click();
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  CHECK(dialog->isVisible());
  CHECK(status->text().isEmpty());
  int wstatus = 0;
  CHECK(waitpid(kVictim, &wstatus, WNOHANG) == 0);  // burner still alive

  // SIGKILL confirm names the other signal (fresh box, old one deleted).
  sigkill->click();
  confirm = dash->findChild<QMessageBox*>(QStringLiteral("procKillConfirm"));
  CHECK(confirm != nullptr);
  CHECK(confirm->text().contains(QStringLiteral("SIGKILL")));
  confirm->button(QMessageBox::No)->click();
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  CHECK(dialog->isVisible());

  // Confirm path: Yes kills the burner and closes the dialog.
  sigterm->click();
  confirm = dash->findChild<QMessageBox*>(QStringLiteral("procKillConfirm"));
  CHECK(confirm != nullptr);
  confirm->button(QMessageBox::Yes)->click();
  CHECK(!dialog->isVisible());
  CHECK(waitpid(kVictim, &wstatus, 0) == kVictim);
  CHECK(WIFSIGNALED(wstatus));
  CHECK(WTERMSIG(wstatus) == SIGTERM);
  kill(kWatchdog, SIGKILL);  // watchdog has nothing left to guard

  nav_dash->click();
  QApplication::processEvents();
  CHECK(cpu_open->isVisible());
  cpu_open->click();
  auto* cpu_dialog = dash->findChild<QDialog*>(QStringLiteral("cpuDetail"));
  CHECK(cpu_dialog != nullptr);
  CHECK(cpu_dialog->isVisible());
  auto* cpu_table =
      cpu_dialog->findChild<QTableWidget*>(QStringLiteral("cpuDetailTable"));
  CHECK(cpu_table != nullptr);
  bool has_model = false;
  for (int r = 0; r < cpu_table->rowCount(); ++r) {
    QTableWidgetItem* field_cell = cpu_table->item(r, 0);
    QTableWidgetItem* value_cell = cpu_table->item(r, 1);
    if (field_cell != nullptr && value_cell != nullptr &&
        field_cell->text() == QStringLiteral("MODEL") &&
        !value_cell->text().isEmpty()) {
      has_model = true;
    }
  }
  CHECK(has_model);  // static CPU info is always present on Linux
  auto* core_table =
      cpu_dialog->findChild<QTableWidget*>(QStringLiteral("cpuCoreTable"));
  CHECK(core_table != nullptr);
  CHECK(core_table->rowCount() >= 1);  // per-core rows exist
  if (argc > 3) {
    cpu_dialog->grab().save(
        QStringLiteral("/tmp/opencode/page-cpu-detail.png"));
  }
  auto* cpu_close =
      cpu_dialog->findChild<QPushButton*>(QStringLiteral("cpuDetailClose"));
  CHECK(cpu_close != nullptr);
  cpu_close->click();
  CHECK(!cpu_dialog->isVisible());
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

  net_open->click();
  auto* net_dialog = dash->findChild<QDialog*>(QStringLiteral("netDetail"));
  CHECK(net_dialog != nullptr);
  CHECK(net_dialog->isVisible());
  auto* net_status_label =
      net_dialog->findChild<QLabel*>(QStringLiteral("netConnectionStatus"));
  CHECK(net_status_label != nullptr);
  CHECK(!net_status_label->text().isEmpty());
  auto* net_ifaces_table = net_dialog->findChild<QTableWidget*>(
      QStringLiteral("netInterfacesTable"));
  CHECK(net_ifaces_table != nullptr);
  CHECK(net_ifaces_table->columnCount() == 7);
  CHECK(net_ifaces_table->rowCount() == net_select->count());
  CHECK(net_ifaces_table->rowCount() >= 1);
  bool selected_row_has_state = false;
  bool lo_has_address = false;
  for (int r = 0; r < net_ifaces_table->rowCount(); ++r) {
    QTableWidgetItem* iface_cell = net_ifaces_table->item(r, 0);
    QTableWidgetItem* state_cell = net_ifaces_table->item(r, 1);
    QTableWidgetItem* ip_cell = net_ifaces_table->item(r, 2);
    CHECK(iface_cell != nullptr);
    CHECK(!iface_cell->text().isEmpty());
    CHECK(state_cell != nullptr);
    CHECK(ip_cell != nullptr);
    if (iface_cell->text() == net_select->currentText() &&
        !state_cell->text().isEmpty()) {
      selected_row_has_state = true;
    }
    if (iface_cell->text() == QStringLiteral("lo") &&
        ip_cell->text().contains(QStringLiteral("127.0.0.1"))) {
      lo_has_address = true;
    }
  }
  CHECK(selected_row_has_state);
  CHECK(lo_has_address);
  auto* net_table =
      net_dialog->findChild<QTableWidget*>(QStringLiteral("netDetailTable"));
  CHECK(net_table != nullptr);
  CHECK(net_table->rowCount() == 11);  // spec row list, all present
  bool has_speed_value = false;
  bool has_duplex_value = false;
  for (int r = 0; r < net_table->rowCount(); ++r) {
    QTableWidgetItem* field_cell = net_table->item(r, 0);
    QTableWidgetItem* value_cell = net_table->item(r, 1);
    if (field_cell == nullptr || value_cell == nullptr) {
      continue;
    }
    if (field_cell->text() == QStringLiteral("SPEED")) {
      has_speed_value = true;
      CHECK(value_cell->text() == QStringLiteral("(not available)") ||
            ValidNetSpeedText(value_cell->text()));
    }
    if (field_cell->text() == QStringLiteral("DUPLEX")) {
      has_duplex_value = true;
      CHECK(value_cell->text() == QStringLiteral("(not available)") ||
            value_cell->text() == QStringLiteral("full") ||
            value_cell->text() == QStringLiteral("half"));
    }
  }
  CHECK(has_speed_value);
  CHECK(has_duplex_value);
  // System Info is a six-tile bento grid; values stay inside their tiles.
  const auto kBentoTiles =
      dash->findChildren<QWidget*>(QStringLiteral("sysBentoTile"));
  CHECK(kBentoTiles.size() == 6);
  for (QWidget* tile : kBentoTiles) {
    CHECK(tile->isVisible());
    const auto kLabels = tile->findChildren<QLabel*>();
    CHECK(kLabels.size() == 2);
    QLabel* value = nullptr;
    for (QLabel* label : kLabels) {
      if (label->objectName() != QStringLiteral("sysTileKey")) {
        value = label;
      }
    }
    CHECK(value != nullptr);
    if (value != nullptr) {
      CHECK(!value->text().isEmpty());
      CHECK(value->wordWrap() ||
            value->width() >=
                value->fontMetrics().horizontalAdvance(value->text()));
    }
  }
  bool has_iface = false;
  for (int r = 0; r < net_table->rowCount(); ++r) {
    QTableWidgetItem* field_cell = net_table->item(r, 0);
    QTableWidgetItem* value_cell = net_table->item(r, 1);
    if (field_cell != nullptr && value_cell != nullptr &&
        field_cell->text() == QStringLiteral("INTERFACE") &&
        !value_cell->text().isEmpty()) {
      has_iface = true;
    }
  }
  CHECK(has_iface);
  if (argc > 3) {
    net_dialog->grab().save(
        QStringLiteral("/tmp/opencode/page-net-detail.png"));
  }
  auto* net_close =
      net_dialog->findChild<QPushButton*>(QStringLiteral("netDetailClose"));
  CHECK(net_close != nullptr);
  net_close->click();
  CHECK(!net_dialog->isVisible());
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

  // Language pipeline: translations must come from the compiled-in
  // table with no resource files, and an unknown code must fail loudly
  // instead of pretending.
  CHECK(tauriel::i18n::KnownCode(QStringLiteral("fr")));
  CHECK(tauriel::i18n::KnownCode(QStringLiteral("id")));
  CHECK(!tauriel::i18n::KnownCode(QStringLiteral("en")));
  CHECK(!tauriel::i18n::KnownCode(QStringLiteral("zz")));
  CHECK(tauriel::i18n::Lookup(QStringLiteral("id"), "tauriel::AppsPage",
                              "ARCHITECTURE") == QStringLiteral("ARSITEKTUR"));
  CHECK(tauriel::i18n::Lookup(QStringLiteral("fr"), "tauriel::AppsPage",
                              "ARCHITECTURE") ==
        QStringLiteral("ARCHITECTURE"));
  CHECK(tauriel::i18n::Lookup(QStringLiteral("id"), "tauriel::Dashboard",
                              "STORAGE") == QStringLiteral("PENYIMPANAN"));
  CHECK(tauriel::i18n::Lookup(QStringLiteral("id"), "tauriel::Dashboard",
                              "CLEANER") == QStringLiteral("PEMBERSIH"));
  CHECK(tauriel::i18n::Lookup(QStringLiteral("fr"), "tauriel::CleanerPage",
                              "SYSTEM CLEANER") ==
        QStringLiteral("NETTOYEUR SYSTÈME"));
  CHECK(tauriel::i18n::Lookup(QStringLiteral("id"), "tauriel::CleanerPage",
                              "REVIEW & CLEAN") ==
        QStringLiteral("TINJAU & BERSIHKAN"));
  CHECK(tauriel::i18n::Lookup(QStringLiteral("id"), "tauriel::CleanerPage",
                              "SCAN AGAIN") == QStringLiteral("PINDAI LAGI"));
  CHECK(tauriel::i18n::Lookup(QStringLiteral("fr"), "tauriel::CleanerPage",
                              "SCAN AGAIN") ==
        QStringLiteral("ANALYSER À NOUVEAU"));
  CHECK(tauriel::i18n::Lookup(QStringLiteral("id"), "tauriel::CleanerPage",
                              "%1 entries") == QStringLiteral("%1 entri"));
  CHECK(tauriel::i18n::Lookup(QStringLiteral("id"), "tauriel::CleanerPage",
                              "%1/%2 targets") ==
        QStringLiteral("%1/%2 target"));
  CHECK(tauriel::i18n::Lookup(QStringLiteral("fr"), "tauriel::CleanerPage",
                              "elapsed %1s") == QStringLiteral("écoulé %1 s"));
  for (const char* lang : {"id", "ar", "fr", "nl", "es"}) {
    CHECK(!tauriel::i18n::Lookup(QString::fromLatin1(lang),
                                 "tauriel::CleanerPage", "+%1 more warnings")
               .isEmpty());
  }
  CHECK(tauriel::i18n::Lookup(QStringLiteral("id"), "tauriel::CleanerPage",
                              "+%1 more warnings") ==
        QStringLiteral("+%1 peringatan lainnya"));
  CHECK(tauriel::i18n::Lookup(QStringLiteral("fr"), "tauriel::CleanerPage",
                              "+%1 more warnings") ==
        QStringLiteral("+%1 avertissements supplémentaires"));
  CHECK(tauriel::i18n::Lookup(QStringLiteral("id"), "tauriel::DashboardPage",
                              "Power") == QStringLiteral("Daya"));
  CHECK(tauriel::i18n::Lookup(QStringLiteral("id"), "tauriel::DashboardPage",
                              "No battery detected") ==
        QStringLiteral("Tidak ada baterai terdeteksi"));
  CHECK(tauriel::i18n::Lookup(QStringLiteral("fr"), "tauriel::DashboardPage",
                              "No DC input detected") ==
        QStringLiteral("Aucune entrée CC détectée"));
  for (const char* source :
       {"Battery", "DC IN", "Online", "Offline", "Charging", "Discharging",
        "Full", "Not charging", "Unknown"}) {
    for (const char* lang : {"id", "ar", "fr", "nl", "es"}) {
      CHECK(!tauriel::i18n::Lookup(QString::fromLatin1(lang),
                                   "tauriel::DashboardPage", source)
                 .isEmpty());
    }
  }
  CHECK(tauriel::i18n::Lookup(QStringLiteral("zz"), "tauriel::AppsPage",
                              "ARCHITECTURE")
            .isNull());
  CHECK(tauriel::i18n::Lookup(QStringLiteral("fr"), "tauriel::AppsPage",
                              "NO SUCH STRING")
            .isNull());
  CHECK(tauriel::i18n::Lookup(QStringLiteral("fr"), "tauriel::DashboardPage",
                              "NO SUCH STRING")
            .isNull());
  CHECK(tauriel::ApplyLanguage(QStringLiteral("fr")));
  CHECK(QGuiApplication::layoutDirection() == Qt::LeftToRight);
  CHECK(tauriel::ApplyLanguage(QStringLiteral("ar")));
  CHECK(QGuiApplication::layoutDirection() == Qt::RightToLeft);
  CHECK(!tauriel::ApplyLanguage(QStringLiteral("zz")));
  CHECK(tauriel::ApplyLanguage(QStringLiteral("en")));
  CHECK(QGuiApplication::layoutDirection() == Qt::LeftToRight);

  // Uninstall/update flow behind PATH stubs and an Arch os-release fixture:
  // no real package manager, no polkit, and host-distro independent.
  const char* env_path = std::getenv("PATH");
  const std::string kOldPath = env_path != nullptr ? env_path : "";
  const char* env_os_release = std::getenv("TAURIEL_OS_RELEASE_PATH");
  const bool kHadOsRelease = env_os_release != nullptr;
  const std::string kOldOsRelease =
      kHadOsRelease ? env_os_release : std::string{};
  const std::filesystem::path kOsRelease = kRoot / "os-release";
  {
    QFile out(QString::fromStdString(kOsRelease.string()));
    CHECK(out.open(QIODevice::WriteOnly | QIODevice::Truncate));
    const std::string kBody =
        "ID=arch\nID_LIKE=arch\nPRETTY_NAME=\"Arch Linux\"\n";
    CHECK(out.write(kBody.c_str(), static_cast<qint64>(kBody.size())) > 0);
    out.close();
  }
  CHECK(setenv("TAURIEL_OS_RELEASE_PATH", kOsRelease.c_str(), 1) == 0);
  const std::filesystem::path kStubBin = kRoot / "stub-bin";
  std::filesystem::create_directories(kStubBin, ec);
  CHECK(!ec);
  auto write_stub = [&kStubBin](const std::string& name,
                                const std::string& body) {
    QFile out(QString::fromStdString((kStubBin / name).string()));
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
      return false;
    }
    if (out.write(body.c_str(), static_cast<qint64>(body.size())) <= 0) {
      return false;
    }
    out.close();
    std::error_code perm_ec;
    std::filesystem::permissions(
        kStubBin / name,
        std::filesystem::perms::owner_exec | std::filesystem::perms::owner_read,
        std::filesystem::perm_options::add, perm_ec);
    return !perm_ec;
  };
  const std::string kOkStub = "#!/bin/sh\nexit 0\n";
  const std::string kPacmanStub = R"(#!/bin/sh
case "$1" in
  -Sy)
    /bin/sleep 0.4
    printf 'updated %s\n' "$*"
    exit 0
    ;;
  -Qu)
    printf 'cached 0.9-1 -> 1.0-1\n'
    exit 0
    ;;
esac
exit 0
)";
  const std::filesystem::path kCheckupdatesCount = kRoot / "checkupdates-count";
  const std::string kCheckupdatesStub =
      "#!/bin/sh\n"
      "count_file='" +
      kCheckupdatesCount.string() +
      "'\n"
      "n=0\n"
      "if [ -r \"$count_file\" ]; then\n"
      "  read -r n < \"$count_file\"\n"
      "fi\n"
      "n=$((n + 1))\n"
      "printf '%s\\n' \"$n\" > \"$count_file\"\n"
      "if [ \"$n\" -eq 1 ]; then\n"
      "  printf 'alpha 1.0-1 -> 1.1-1\\nbeta 2.0-1 -> 2.1-1\\n'\n"
      "  exit 0\n"
      "fi\n"
      "printf 'gamma 3.0-1 -> 3.1-1\\n'\n"
      "exit 0\n";
  const std::vector<std::pair<std::string, std::string>> kStubs = {
      {"pacman", kPacmanStub},
      {"checkupdates", kCheckupdatesStub},
      {"apt-get", kOkStub},
      {"rpm", kOkStub},
      {"dpkg", kOkStub},
      {"dpkg-query", kOkStub},
      {"pkexec", "#!/bin/sh\nexec \"$@\"\n"},
  };
  for (const auto& [kName, kBody] : kStubs) {
    CHECK(write_stub(kName, kBody));
  }
  CHECK(setenv("PATH", kStubBin.c_str(), 1) == 0);

  nav_apps->click();
  QCoreApplication::processEvents();
  // Wrong-package hazard: with a filter active the clicked row is not
  // packages_[0], the dialog must still show the clicked package.
  CHECK(pkg->rowCount() >= 2);
  const QString kFirst = pkg->item(0, 0)->text();
  filter->setText(pkg->item(1, 0)->text());
  const QString kClicked = pkg->item(0, 0)->text();
  // If the filter leaves row 0 untouched, the NAME-row check below would
  // pass even with the old broken indexing; fail loudly instead.
  CHECK(kClicked != kFirst);
  pkg->cellDoubleClicked(0, 0);
  auto* pkg_dialog = dash->findChild<QDialog*>(QStringLiteral("pkgDetail"));
  CHECK(pkg_dialog != nullptr);
  CHECK(pkg_dialog->isVisible());
  auto* uninstall =
      pkg_dialog->findChild<QPushButton*>(QStringLiteral("pkgUninstall"));
  CHECK(uninstall != nullptr);
  CHECK(uninstall->isVisible());
  detail_table =
      pkg_dialog->findChild<QTableWidget*>(QStringLiteral("pkgDetailTable"));
  CHECK(detail_table != nullptr);
  CHECK(detail_table->item(0, 1)->text() == kClicked);  // NAME row = clicked

  filter->setText(QString());
  uninstall->click();
  confirm =
      dash->findChild<QMessageBox*>(QStringLiteral("pkgUninstallConfirm"));
  CHECK(confirm != nullptr);
  CHECK(confirm->isVisible());
  CHECK(confirm->text().contains(kClicked.toUpper()));
  const std::string kCmd =
      tauriel::PackageManager::UninstallCommandLine(kClicked.toStdString());
  if (geteuid() != 0) {
    CHECK(kCmd.starts_with("pkexec "));  // non-root must go through polkit
  }
  CHECK(confirm->text().contains(QString::fromStdString(kCmd)));
  CHECK(confirm->icon() == QMessageBox::NoIcon);
  confirm->button(QMessageBox::No)->click();
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  CHECK(dash->findChild<QMessageBox*>(QStringLiteral("pkgUninstallConfirm")) ==
        nullptr);
  CHECK(pkg_dialog->isVisible());
  CHECK(dash->findChild<QMessageBox*>(QStringLiteral("pkgError")) == nullptr);

  uninstall->click();
  confirm =
      dash->findChild<QMessageBox*>(QStringLiteral("pkgUninstallConfirm"));
  CHECK(confirm != nullptr);
  confirm->button(QMessageBox::Yes)->click();
  // Checks before any DeferredDelete flush: close() hides synchronously,
  // flushing first would free pkg_dialog under us (WA_DeleteOnClose).
  CHECK(!pkg_dialog->isVisible());  // success closes it
  CHECK(dash->findChild<QMessageBox*>(QStringLiteral("pkgError")) == nullptr);
  CHECK(pkg->rowCount() == 0);  // cache invalidated, stub query is empty
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

  // Update flow behind PATH stubs: fresh checkupdates metadata, per-package
  // pacman upgrade of only the selected rows, async progress, and a fresh
  // re-check when done.
  auto* update_btn =
      dash->findChild<QPushButton*>(QStringLiteral("updateAvailable"));
  CHECK(update_btn != nullptr);
  CHECK(update_btn->isVisible());
  CHECK(update_btn->text() == QStringLiteral("CHECK UPDATES"));
  update_btn->click();
  CHECK(WaitFor([&] {
    auto* dlg = dash->findChild<QDialog*>(QStringLiteral("updateDialog"));
    auto* table = dash->findChild<QTableWidget*>(QStringLiteral("updateTable"));
    return dlg != nullptr && dlg->isVisible() && table != nullptr &&
           table->rowCount() == 2;
  }));
  {
    QFile count(QString::fromStdString(kCheckupdatesCount.string()));
    CHECK(count.open(QIODevice::ReadOnly));
    CHECK(count.readAll().trimmed() == "1");
  }
  auto* update_dialog =
      dash->findChild<QDialog*>(QStringLiteral("updateDialog"));
  CHECK(update_dialog != nullptr);
  CHECK(update_dialog->isVisible());
  auto* update_table =
      dash->findChild<QTableWidget*>(QStringLiteral("updateTable"));
  CHECK(update_table != nullptr);
  CHECK(update_table->columnCount() == 4);
  CHECK(update_table->item(0, 1)->text() == QStringLiteral("alpha"));
  CHECK(update_table->item(0, 2)->text() == QStringLiteral("1.0-1"));
  CHECK(update_table->item(0, 3)->text() == QStringLiteral("1.1-1"));
  CHECK(update_table->item(1, 1)->text() == QStringLiteral("beta"));
  CHECK(update_table->item(0, 0)->checkState() == Qt::Checked);
  CHECK(update_table->item(1, 0)->checkState() == Qt::Checked);
  CHECK(update_btn->text() == QStringLiteral("2 UPDATES AVAILABLE"));
  auto* update_status =
      dash->findChild<QLabel*>(QStringLiteral("updateStatus"));
  CHECK(update_status != nullptr);
  CHECK(update_status->text() == QStringLiteral("2 updates available"));
  auto* update_progress =
      dash->findChild<QProgressBar*>(QStringLiteral("updateProgress"));
  CHECK(update_progress != nullptr);
  CHECK(!update_progress->isVisible());
  auto* update_select_all =
      dash->findChild<QCheckBox*>(QStringLiteral("updateSelectAll"));
  CHECK(update_select_all != nullptr);
  CHECK(update_select_all->isChecked());
  CHECK(update_select_all->isEnabled());
  // Pacman now upgrades only the checked packages.
  update_table->item(1, 0)->setCheckState(Qt::Unchecked);
  QCoreApplication::processEvents();
  CHECK(update_table->item(1, 0)->checkState() == Qt::Unchecked);
  CHECK(!update_select_all->isChecked());
  CHECK(update_select_all->isEnabled());
  auto* update_selected =
      dash->findChild<QPushButton*>(QStringLiteral("updateSelected"));
  CHECK(update_selected != nullptr);
  CHECK(update_selected->text() == QStringLiteral("UPDATE SELECTED"));
  update_selected->click();
  CHECK(update_progress->isVisible());
  CHECK(update_btn->text() == QStringLiteral("UPDATING…"));
  CHECK(update_status->text() == QStringLiteral("Updating 1 packages…"));
  auto* update_hide =
      dash->findChild<QPushButton*>(QStringLiteral("updateHide"));
  CHECK(update_hide != nullptr);
  update_hide->click();
  CHECK(!update_dialog->isVisible());
  update_btn->click();
  CHECK(update_dialog->isVisible());  // reopen shows the live progress
  CHECK(update_progress->isVisible());
  auto* update_log =
      dash->findChild<QPlainTextEdit*>(QStringLiteral("updateLog"));
  CHECK(update_log != nullptr);
  CHECK(update_log->toPlainText().contains(
      QStringLiteral("pacman -Sy --noconfirm alpha")));
  CHECK(!update_log->toPlainText().contains(
      QStringLiteral("pacman -Sy --noconfirm alpha beta")));
  CHECK(WaitFor([&] {
    return update_log->toPlainText().contains(
        QStringLiteral("updated -Sy --noconfirm alpha"));
  }));
  CHECK(WaitFor([&] {
    return update_btn->text() == QStringLiteral("1 UPDATES AVAILABLE") &&
           !update_progress->isVisible();
  }));
  {
    QFile count(QString::fromStdString(kCheckupdatesCount.string()));
    CHECK(count.open(QIODevice::ReadOnly));
    CHECK(count.readAll().trimmed() == "2");
  }
  CHECK(update_table->rowCount() == 1);
  CHECK(update_table->item(0, 1)->text() == QStringLiteral("gamma"));
  CHECK(update_table->item(0, 2)->text() == QStringLiteral("3.0-1"));
  CHECK(update_table->item(0, 3)->text() == QStringLiteral("3.1-1"));
  auto* update_min =
      dash->findChild<QPushButton*>(QStringLiteral("updateMinimize"));
  CHECK(update_min != nullptr);
  update_min->click();
  CHECK(update_dialog->isMinimized() || !update_dialog->isVisible());
  update_btn->click();
  CHECK(update_dialog->isVisible());
  CHECK(update_btn->text() == QStringLiteral("1 UPDATES AVAILABLE"));
  update_hide->click();
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

  // A failed upgrade must surface diagnostics, clear stale rows, and let a
  // fresh check recover instead of staying stuck in the failed state.
  CHECK(write_stub("pacman",
                   "#!/bin/sh\n"
                   "/bin/sleep 0.2\n"
                   "printf 'error: failed to commit transaction\\n' >&2\n"
                   "exit 1\n"));
  update_btn->click();
  CHECK(update_dialog->isVisible());
  CHECK(update_selected->text() == QStringLiteral("UPDATE SELECTED"));
  update_selected->click();
  CHECK(WaitFor(
      [&] { return update_btn->text() == QStringLiteral("UPDATE FAILED"); }));
  CHECK(update_status->text() ==
        QStringLiteral("Update failed: error: failed to commit transaction"));
  CHECK(update_table->rowCount() == 0);
  CHECK(update_log->toPlainText().contains(
      QStringLiteral("error: failed to commit transaction")));
  CHECK(write_stub("pacman", kPacmanStub));
  update_btn->click();
  CHECK(WaitFor([&] {
    return update_btn->text() == QStringLiteral("1 UPDATES AVAILABLE");
  }));
  CHECK(update_table->rowCount() == 1);
  CHECK(update_table->item(0, 1)->text() == QStringLiteral("gamma"));
  update_hide->click();
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

  // checkupdates exit 1 falls back to the local pacman sync DB.
  const std::filesystem::path kPacmanCalls = kRoot / "pacman-calls";
  const std::string kQuStub =
      "#!/bin/sh\n"
      "printf '%s\\n' \"$*\" >> '" +
      kPacmanCalls.string() +
      "'\n"
      "case \"$1\" in\n"
      "  -Qu) printf 'delta 4.0-1 -> 4.1-1\\n'; exit 0 ;;\n"
      "esac\n"
      "exit 0\n";
  CHECK(write_stub("checkupdates",
                   "#!/bin/sh\n"
                   "printf '==> ERROR: Cannot fetch updates\\n' >&2\n"
                   "exit 1\n"));
  CHECK(write_stub("pacman", kQuStub));
  {
    tauriel::AppsPage fallback_page;
    fallback_page.show();
    QCoreApplication::processEvents();
    auto* fallback_btn = fallback_page.findChild<QPushButton*>(
        QStringLiteral("updateAvailable"));
    CHECK(fallback_btn != nullptr);
    fallback_btn->click();
    CHECK(WaitFor([&] {
      return fallback_btn->text() == QStringLiteral("1 UPDATES AVAILABLE");
    }));
    auto* fallback_table =
        fallback_page.findChild<QTableWidget*>(QStringLiteral("updateTable"));
    CHECK(fallback_table != nullptr);
    CHECK(fallback_table->rowCount() == 1);
    CHECK(fallback_table->item(0, 1)->text() == QStringLiteral("delta"));
    auto* fallback_status =
        fallback_page.findChild<QLabel*>(QStringLiteral("updateStatus"));
    CHECK(fallback_status != nullptr);
    CHECK(fallback_status->text() == QStringLiteral("1 updates available"));
    auto* fallback_log =
        fallback_page.findChild<QPlainTextEdit*>(QStringLiteral("updateLog"));
    CHECK(fallback_log != nullptr);
    CHECK(fallback_log->toPlainText().contains(
        QStringLiteral("Cannot fetch updates")));
    QFile calls(QString::fromStdString(kPacmanCalls.string()));
    CHECK(calls.open(QIODevice::ReadOnly));
    CHECK(calls.readAll().contains("-Qu"));
  }

  // checkupdates exit 1 with a failing fallback surfaces diagnostics rather
  // than a false up-to-date.
  CHECK(write_stub("checkupdates",
                   "#!/bin/sh\n"
                   "printf '==> ERROR: Cannot fetch updates\\n' >&2\n"
                   "exit 1\n"));
  CHECK(write_stub("pacman",
                   "#!/bin/sh\n"
                   "if [ \"$1\" = \"-Qu\" ]; then\n"
                   "  printf 'error: database locked\\n' >&2\n"
                   "  exit 2\n"
                   "fi\n"
                   "exit 0\n"));
  {
    tauriel::AppsPage error_page;
    error_page.show();
    QCoreApplication::processEvents();
    auto* error_btn =
        error_page.findChild<QPushButton*>(QStringLiteral("updateAvailable"));
    CHECK(error_btn != nullptr);
    error_btn->click();
    CHECK(WaitFor([&] {
      return error_btn->text() == QStringLiteral("UPDATE CHECK FAILED");
    }));
    auto* error_status =
        error_page.findChild<QLabel*>(QStringLiteral("updateStatus"));
    CHECK(error_status != nullptr);
    CHECK(error_status->text().contains(QStringLiteral("Update check failed")));
    CHECK(error_status->text().contains(QStringLiteral("database locked")));
    auto* error_table =
        error_page.findChild<QTableWidget*>(QStringLiteral("updateTable"));
    CHECK(error_table != nullptr);
    CHECK(error_table->rowCount() == 0);
    auto* error_log =
        error_page.findChild<QPlainTextEdit*>(QStringLiteral("updateLog"));
    CHECK(error_log != nullptr);
    CHECK(error_log->toPlainText().contains(
        QStringLiteral("Cannot fetch updates")));
    CHECK(error_log->toPlainText().contains(QStringLiteral("database locked")));
  }

  // A successful check exit with no parseable rows is also a failure.
  CHECK(write_stub("checkupdates",
                   "#!/bin/sh\n"
                   "printf 'unexpected output without package rows\\n'\n"
                   "exit 0\n"));
  {
    tauriel::AppsPage bad_output_page;
    bad_output_page.show();
    QCoreApplication::processEvents();
    auto* bad_output_btn = bad_output_page.findChild<QPushButton*>(
        QStringLiteral("updateAvailable"));
    CHECK(bad_output_btn != nullptr);
    bad_output_btn->click();
    CHECK(WaitFor([&] {
      return bad_output_btn->text() == QStringLiteral("UPDATE CHECK FAILED");
    }));
    auto* bad_output_status =
        bad_output_page.findChild<QLabel*>(QStringLiteral("updateStatus"));
    CHECK(bad_output_status != nullptr);
    CHECK(bad_output_status->text().contains(
        QStringLiteral("Update check failed")));
    CHECK(bad_output_status->text().contains(
        QStringLiteral("unexpected output")));
    auto* bad_output_table =
        bad_output_page.findChild<QTableWidget*>(QStringLiteral("updateTable"));
    CHECK(bad_output_table != nullptr);
    CHECK(bad_output_table->rowCount() == 0);
  }

  // checkupdates exit 2 is a genuine up-to-date result.
  CHECK(write_stub("checkupdates", "#!/bin/sh\nexit 2\n"));
  {
    tauriel::AppsPage up_to_date_page;
    up_to_date_page.show();
    QCoreApplication::processEvents();
    auto* up_to_date_btn = up_to_date_page.findChild<QPushButton*>(
        QStringLiteral("updateAvailable"));
    CHECK(up_to_date_btn != nullptr);
    up_to_date_btn->click();
    CHECK(WaitFor([&] {
      return up_to_date_btn->text() == QStringLiteral("UP TO DATE");
    }));
    auto* up_to_date_status =
        up_to_date_page.findChild<QLabel*>(QStringLiteral("updateStatus"));
    CHECK(up_to_date_status != nullptr);
    CHECK(up_to_date_status->text() == QStringLiteral("System is up to date"));
  }

  // A missing checkupdates binary also falls back to pacman -Qu.
  CHECK(write_stub("pacman",
                   "#!/bin/sh\n"
                   "case \"$1\" in\n"
                   "  -Qu) printf 'epsilon 5.0-1 -> 5.1-1\\n'; exit 0 ;;\n"
                   "esac\n"
                   "exit 0\n"));
  std::filesystem::remove(kStubBin / "checkupdates", ec);
  CHECK(!ec);
  {
    tauriel::AppsPage missing_binary_page;
    missing_binary_page.show();
    QCoreApplication::processEvents();
    auto* missing_binary_btn = missing_binary_page.findChild<QPushButton*>(
        QStringLiteral("updateAvailable"));
    CHECK(missing_binary_btn != nullptr);
    missing_binary_btn->click();
    CHECK(WaitFor([&] {
      return missing_binary_btn->text() ==
             QStringLiteral("1 UPDATES AVAILABLE");
    }));
    auto* missing_binary_table = missing_binary_page.findChild<QTableWidget*>(
        QStringLiteral("updateTable"));
    CHECK(missing_binary_table != nullptr);
    CHECK(missing_binary_table->rowCount() == 1);
    CHECK(missing_binary_table->item(0, 1)->text() ==
          QStringLiteral("epsilon"));
  }

  // Missing both checkupdates and pacman is a visible failed check.
  std::filesystem::remove(kStubBin / "pacman", ec);
  CHECK(!ec);
  {
    tauriel::AppsPage no_pm_page;
    no_pm_page.show();
    QCoreApplication::processEvents();
    auto* no_pm_btn =
        no_pm_page.findChild<QPushButton*>(QStringLiteral("updateAvailable"));
    CHECK(no_pm_btn != nullptr);
    no_pm_btn->click();
    CHECK(WaitFor([&] {
      return no_pm_btn->text() == QStringLiteral("UPDATE CHECK FAILED");
    }));
    auto* no_pm_status =
        no_pm_page.findChild<QLabel*>(QStringLiteral("updateStatus"));
    CHECK(no_pm_status != nullptr);
    CHECK(no_pm_status->text().contains(QStringLiteral("Update check failed")));
    CHECK(no_pm_status->text().contains(QStringLiteral("pacman -Qu")));
  }

  CHECK(setenv("PATH", kOldPath.c_str(), 1) == 0);
  if (kHadOsRelease) {
    CHECK(setenv("TAURIEL_OS_RELEASE_PATH", kOldOsRelease.c_str(), 1) == 0);
  } else {
    CHECK(unsetenv("TAURIEL_OS_RELEASE_PATH") == 0);
  }

  // Storage section: nav entry between Apps and Settings, first section
  // = all mounted filesystems (kernel mount table, distro-agnostic).
  QPushButton* storage_btn = nullptr;
  for (QPushButton* b : dash->findChildren<QPushButton*>()) {
    if (b->text() == QStringLiteral("STORAGE")) {
      storage_btn = b;
    }
  }
  CHECK(storage_btn != nullptr);
  storage_btn->click();
  CHECK(stack->currentIndex() == 2);
  CHECK(storage_btn->objectName() == QStringLiteral("navOn"));
  CHECK(nav_dash->objectName() == QStringLiteral("navOff"));
  {
    auto* storage_page_w =
        dash->findChild<QWidget*>(QStringLiteral("storagePage"));
    CHECK(storage_page_w != nullptr);
    auto* stor_title =
        storage_page_w->findChild<QLabel*>(QStringLiteral("cardTitle"));
    CHECK(stor_title != nullptr);
    CHECK(stor_title->text() == QStringLiteral("ALL MOUNTED FILESYSTEMS"));
    auto* stor_sub =
        storage_page_w->findChild<QLabel*>(QStringLiteral("cardSub"));
    CHECK(stor_sub != nullptr);
    CHECK(stor_sub->text() == QStringLiteral("KERNEL MOUNT TABLE"));
    auto* mount_table =
        storage_page_w->findChild<QTableWidget*>(QStringLiteral("mountTable"));
    CHECK(mount_table != nullptr);
    CHECK(mount_table->columnCount() == 8);
    const std::array kHeaders = {
        QStringLiteral("DEVICE"), QStringLiteral("MOUNT POINT"),
        QStringLiteral("TYPE"),   QStringLiteral("SIZE"),
        QStringLiteral("USED"),   QStringLiteral("USE%"),
        QStringLiteral("READ"),   QStringLiteral("WRITE"),
    };
    for (int c = 0; c < 8; ++c) {
      CHECK(mount_table->horizontalHeaderItem(c)->text() ==
            kHeaders[static_cast<std::size_t>(c)]);
    }
    CHECK(mount_table->rowCount() >= 1);
    const auto kDiskCounters = tauriel::StorageMonitor::ListDiskCounters();
    bool root_seen = false;
    for (int r = 0; r < mount_table->rowCount(); ++r) {
      const QString kMount = mount_table->item(r, 1)->text();
      CHECK(!kMount.startsWith(QStringLiteral("/proc")));
      CHECK(!kMount.startsWith(QStringLiteral("/sys")));
      const QString kDevice = mount_table->item(r, 0)->text();
      const std::string kDevicePath = kDevice.toStdString();
      std::error_code kCanonicalError;
      const std::filesystem::path kReal =
          std::filesystem::canonical(kDevicePath, kCanonicalError);
      const std::string kName =
          std::filesystem::path(kCanonicalError ? kDevicePath : kReal.string())
              .filename()
              .string();
      const bool kHasCounters = kDiskCounters.contains(kName);
      for (int c = 6; c < 8; ++c) {
        const QString kRate = mount_table->item(r, c)->text();
        CHECK(kRate == QStringLiteral("n/a") ||
              kRate.endsWith(QStringLiteral("/s")));
        CHECK(kRate.endsWith(QStringLiteral("/s")) == kHasCounters);
      }
      if (kMount == QStringLiteral("/")) {
        root_seen = true;
        CHECK(!mount_table->item(r, 2)->text().isEmpty());  // type
        CHECK(!mount_table->item(r, 3)->text().isEmpty());  // size
        CHECK(mount_table->item(r, 5)->text().endsWith(QStringLiteral("%")));
      }
    }
    CHECK(root_seen);

    // Large-directory card: idle until asked, then scans off the GUI
    // thread and fills top subdirectories with recursive bytes/files.
    auto* dir_path =
        storage_page_w->findChild<QLineEdit*>(QStringLiteral("dirScanPath"));
    CHECK(dir_path != nullptr);
    CHECK(!dir_path->text().isEmpty());
    auto* dir_scan = storage_page_w->findChild<QPushButton*>(
        QStringLiteral("dirScanButton"));
    CHECK(dir_scan != nullptr);
    CHECK(dir_scan->text() == QStringLiteral("SCAN"));
    auto* dir_cancel = storage_page_w->findChild<QPushButton*>(
        QStringLiteral("dirCancelButton"));
    CHECK(dir_cancel != nullptr);
    CHECK(dir_cancel->text() == QStringLiteral("CANCEL"));
    CHECK(!dir_cancel->isEnabled());
    auto* dir_status =
        storage_page_w->findChild<QLabel*>(QStringLiteral("dirScanStatus"));
    CHECK(dir_status != nullptr);
    auto* dir_table =
        storage_page_w->findChild<QTableWidget*>(QStringLiteral("dirTable"));
    CHECK(dir_table != nullptr);
    CHECK(dir_table->columnCount() == 3);
    CHECK(dir_table->horizontalHeaderItem(0)->text() ==
          QStringLiteral("DIRECTORY"));
    CHECK(dir_table->horizontalHeaderItem(1)->text() == QStringLiteral("SIZE"));
    CHECK(dir_table->horizontalHeaderItem(2)->text() ==
          QStringLiteral("FILES"));
    CHECK(dir_table->rowCount() == 0);  // no automatic scan on paint/refresh
    CHECK(dir_table->isVisible());
    CHECK(dir_table->geometry().bottom() <=
          dir_table->parentWidget()->height());

    // Path autocompletion suggests matching subdirectories (only dirs),
    // case-insensitively, with a trailing slash to keep drilling down.
    auto* dir_completer = dir_path->completer();
    CHECK(dir_completer != nullptr);
    const auto kWaitCompletions = [&]() {
      for (int i = 0; i < 30; ++i) {
        QCoreApplication::processEvents();
        QThread::msleep(10);
      }
    };
    const QString kAlphaPrefix =
        QString::fromStdString((kScanRoot / "al").string());
    dir_path->setText(kAlphaPrefix);
    dir_path->textEdited(kAlphaPrefix);
    kWaitCompletions();
    CHECK(dir_completer->completionCount() == 1);
    CHECK(dir_completer->currentCompletion() ==
          QString::fromStdString((kScanRoot / "alpha").string()) +
              QStringLiteral("/"));

    const QString kUpperAlphaPrefix =
        QString::fromStdString(kScanRoot.string()) + "/AL";
    dir_path->setText(kUpperAlphaPrefix);
    dir_path->textEdited(kUpperAlphaPrefix);
    kWaitCompletions();
    CHECK(dir_completer->completionCount() == 1);
    CHECK(
        dir_completer->currentCompletion().endsWith(QStringLiteral("/alpha/")));

    const QString kRootPrefix =
        QString::fromStdString(kScanRoot.string()) + "/";
    dir_path->setText(kRootPrefix);
    dir_path->textEdited(kRootPrefix);
    kWaitCompletions();
    CHECK(dir_completer->completionCount() == 2);

    const QString kFilePrefix =
        QString::fromStdString((kScanRoot / "root").string());
    dir_path->setText(kFilePrefix);
    dir_path->textEdited(kFilePrefix);
    kWaitCompletions();
    CHECK(dir_completer->completionCount() == 0);

    dir_path->setText(QString::fromStdString(kScanRoot.string()));
    dir_scan->click();
    CHECK(!dir_scan->isEnabled());
    CHECK(dir_cancel->isEnabled());
    for (int i = 0; i < 300 && !dir_scan->isEnabled(); ++i) {
      QCoreApplication::processEvents();
      QThread::msleep(10);
    }
    CHECK(dir_scan->isEnabled());
    CHECK(!dir_cancel->isEnabled());
    CHECK(dir_table->rowCount() == 2);
    CHECK(dir_table->item(0, 0)->text() ==
          QString::fromStdString((kScanRoot / "alpha").string()));
    CHECK(dir_table->item(1, 0)->text() ==
          QString::fromStdString((kScanRoot / "beta").string()));
    CHECK(dir_table->item(0, 2)->text() == QStringLiteral("2"));
    CHECK(dir_table->item(1, 2)->text() == QStringLiteral("1"));
    CHECK(!dir_table->item(0, 1)->text().isEmpty());
    CHECK(dir_status->text().contains(QStringLiteral("2 directories")));
    CHECK(dir_status->text().contains(QStringLiteral("4 files")));
    CHECK(dir_status->text().contains(QStringLiteral("0 skipped")));

    // Disk info card: bento tile card beside the directories card under
    // the full-width mount card, with drive metadata plus hwmon temps.
    auto* temp_grid =
        storage_page_w->findChild<QWidget*>(QStringLiteral("diskTempGrid"));
    CHECK(temp_grid != nullptr);
    CHECK(temp_grid->isVisible());
    auto* temp_card_widget = temp_grid->parentWidget();
    CHECK(temp_card_widget != nullptr);
    auto* temp_title =
        temp_card_widget->findChild<QLabel*>(QStringLiteral("cardTitle"));
    CHECK(temp_title != nullptr);
    CHECK(temp_title->text() == QStringLiteral("DISK INFO"));
    auto* temp_sub =
        temp_card_widget->findChild<QLabel*>(QStringLiteral("cardSub"));
    CHECK(temp_sub != nullptr);
    CHECK(temp_sub->text() == QStringLiteral("SYSFS DRIVE DETAILS"));
    auto* mount_card_widget = mount_table->parentWidget();
    CHECK(mount_card_widget != nullptr);
    CHECK(mount_card_widget->geometry().bottom() <
          temp_card_widget->geometry().top());
    auto* dir_card_widget = dir_table->parentWidget();
    CHECK(dir_card_widget != nullptr);
    CHECK(dir_card_widget->geometry().top() ==
          temp_card_widget->geometry().top());
    CHECK(dir_card_widget->geometry().right() <
          temp_card_widget->geometry().left());
    CHECK(temp_card_widget->geometry().right() <= storage_page_w->width());
    CHECK(temp_card_widget->geometry().bottom() <= storage_page_w->height());
    auto* info_block =
        storage_page_w->findChild<QWidget*>(QStringLiteral("diskInfoBlock"));
    CHECK(info_block != nullptr);
    CHECK(info_block->isVisible());
    CHECK(info_block->geometry().bottom() <= temp_card_widget->height());
    auto* disk_combo =
        storage_page_w->findChild<QComboBox*>(QStringLiteral("diskCombo"));
    CHECK(disk_combo != nullptr);
    const std::vector<std::string> kWholeDisks =
        tauriel::DiskInfoReader::ListWholeDisks();
    CHECK(disk_combo->count() == static_cast<int>(kWholeDisks.size()));
    CHECK(disk_combo->isVisible() == (kWholeDisks.size() > 1));
    if (!kWholeDisks.empty()) {
      CHECK(disk_combo->currentText() ==
            QString::fromStdString(kWholeDisks.front()));
    }
    {
      std::vector<std::string> kChoices = {"tauriel-a", "tauriel-b"};
      if (!kWholeDisks.empty()) {
        kChoices = {kWholeDisks.front(), "tauriel-missing"};
      }
      tauriel::StoragePage combo_page(nullptr, kChoices);
      combo_page.resize(420, 600);
      combo_page.show();
      QApplication::processEvents();
      auto* combo =
          combo_page.findChild<QComboBox*>(QStringLiteral("diskCombo"));
      CHECK(combo != nullptr);
      CHECK(combo->isVisible());
      CHECK(combo->count() == 2);
      CHECK(combo->currentText() == QString::fromStdString(kChoices.front()));
      auto* combo_info =
          combo_page.findChild<QWidget*>(QStringLiteral("diskInfoBlock"));
      CHECK(combo_info != nullptr);
      const auto kDriverText = [combo_info]() -> QString {
        auto* label =
            combo_info->findChild<QLabel*>(QStringLiteral("diskInfoDriver"));
        return label == nullptr ? QString() : label->text();
      };
      const tauriel::DiskInfo kFirstInfo =
          kWholeDisks.empty()
              ? tauriel::DiskInfo()
              : tauriel::DiskInfoReader::GetDiskInfo(kWholeDisks.front());
      const QString kFirstDriver =
          kFirstInfo.driver.empty()
              ? QStringLiteral("n/a")
              : QString::fromStdString(kFirstInfo.driver).toUpper();
      CHECK(kDriverText() == kFirstDriver);
      combo->setCurrentIndex(1);
      QApplication::processEvents();
      CHECK(combo->currentText() == QStringLiteral("tauriel-missing") ||
            combo->currentText() == QStringLiteral("tauriel-b"));
      CHECK(kDriverText() == QStringLiteral("n/a"));
      auto* health_value =
          combo_page.findChild<QLabel*>(QStringLiteral("diskHealthValue"));
      CHECK(health_value != nullptr);
      CHECK(health_value->text() == QStringLiteral("n/a"));
      auto* health_label =
          combo_page.findChild<QLabel*>(QStringLiteral("diskHealthLabel"));
      CHECK(health_label != nullptr);
      CHECK(health_label->text() == QStringLiteral("NOT AVAILABLE"));
      combo->setCurrentIndex(0);
      QApplication::processEvents();
      CHECK(kDriverText() == kFirstDriver);

      tauriel::StoragePage single_page(nullptr, {"tauriel-single"});
      single_page.resize(420, 600);
      single_page.show();
      QApplication::processEvents();
      auto* single_combo =
          single_page.findChild<QComboBox*>(QStringLiteral("diskCombo"));
      CHECK(single_combo != nullptr);
      CHECK(single_combo->count() == 1);
      CHECK(!single_combo->isVisible());
    }
    const tauriel::DiskInfo kDisk = tauriel::DiskInfoReader::GetDiskInfo();
    struct InfoField {
      const char* object;
      const std::string* value;
    };
    const std::array kInfoFields = {
        InfoField{"diskInfoDriver", &kDisk.driver},
        InfoField{"diskInfoSerial", &kDisk.serial},
        InfoField{"diskInfoFirmware", &kDisk.firmware},
        InfoField{"diskInfoStandard", &kDisk.standard},
        InfoField{"diskInfoFeatures", &kDisk.features},
        InfoField{"diskInfoNand", &kDisk.nand_type},
    };
    for (const InfoField& field : kInfoFields) {
      auto* label =
          info_block->findChild<QLabel*>(QString::fromLatin1(field.object));
      CHECK(label != nullptr);
      const QString kExpected =
          field.value->empty() ? QStringLiteral("n/a")
                               : QString::fromStdString(*field.value).toUpper();
      CHECK(label->text() == kExpected);
    }
    auto* wear_label =
        info_block->findChild<QLabel*>(QStringLiteral("diskInfoWear"));
    CHECK(wear_label != nullptr);
    const tauriel::DiskHealth kInfoHealth =
        tauriel::DiskHealthReader::GetDiskHealth();
    if (kInfoHealth.available && kInfoHealth.wear_available) {
      CHECK(wear_label->text() ==
            QStringLiteral("%1% USED").arg(kInfoHealth.percent_used));
    } else {
      CHECK(wear_label->text() == QStringLiteral("n/a"));
    }
    auto* crc_label =
        info_block->findChild<QLabel*>(QStringLiteral("diskInfoCrc"));
    CHECK(crc_label != nullptr);
    if (kInfoHealth.available && kInfoHealth.crc_available) {
      CHECK(crc_label->text() == QString::number(kInfoHealth.crc_errors));
    } else {
      CHECK(crc_label->text() == QStringLiteral("n/a"));
    }
    const auto kTemps = tauriel::SensorReader::GetDiskTemperatures();
    const auto kTiles =
        temp_grid->findChildren<QWidget*>(QStringLiteral("diskTempTile"));
    if (kTemps.empty()) {
      CHECK(kTiles.size() == 1);
      auto* value =
          kTiles[0]->findChild<QLabel*>(QStringLiteral("diskTempValue"));
      CHECK(value != nullptr);
      CHECK(value->text() == QStringLiteral("n/a"));
      auto* label =
          kTiles[0]->findChild<QLabel*>(QStringLiteral("diskTempLabel"));
      CHECK(label != nullptr);
      CHECK(label->text() == QStringLiteral("NOT SUPPORTED"));
    } else {
      CHECK(kTiles.size() == static_cast<qsizetype>(kTemps.size()));
      for (QWidget* tile : kTiles) {
        auto* device =
            tile->findChild<QLabel*>(QStringLiteral("diskTempDevice"));
        CHECK(device != nullptr);
        CHECK(!device->text().isEmpty());
        auto* value = tile->findChild<QLabel*>(QStringLiteral("diskTempValue"));
        CHECK(value != nullptr);
        CHECK(value->text().endsWith(QStringLiteral("°C")));
        auto* label = tile->findChild<QLabel*>(QStringLiteral("diskTempLabel"));
        CHECK(label != nullptr);
        CHECK(!label->text().isEmpty());
      }
    }
    auto* health_tile =
        temp_grid->findChild<QWidget*>(QStringLiteral("diskHealthTile"));
    CHECK(health_tile != nullptr);
    CHECK(health_tile->isVisible());
    auto* health_title =
        health_tile->findChild<QLabel*>(QStringLiteral("diskHealthTitle"));
    CHECK(health_title != nullptr);
    CHECK(health_title->text() == QStringLiteral("HEALTH"));
    auto* health_value =
        health_tile->findChild<QLabel*>(QStringLiteral("diskHealthValue"));
    CHECK(health_value != nullptr);
    auto* health_label =
        health_tile->findChild<QLabel*>(QStringLiteral("diskHealthLabel"));
    CHECK(health_label != nullptr);
    CHECK(!health_label->text().isEmpty());
    const tauriel::DiskHealth kHealth =
        tauriel::DiskHealthReader::GetDiskHealth();
    if (!kHealth.available) {
      CHECK(health_value->text() == QStringLiteral("n/a"));
      CHECK(health_label->text() == QStringLiteral("NOT AVAILABLE"));
    } else {
      CHECK(health_value->text() == QString::fromStdString(kHealth.status));
      CHECK(health_label->text() ==
            tauriel::StoragePage::HealthDetail(kHealth));
    }
    tauriel::DiskHealth ata_health;
    ata_health.available = true;
    ata_health.kind = "ata";
    ata_health.status = "GOOD";
    CHECK(tauriel::StoragePage::HealthDetail(ata_health) ==
          QStringLiteral("SMART"));
    tauriel::DiskHealth ata_wear_health = ata_health;
    ata_wear_health.wear_available = true;
    ata_wear_health.percent_used = 8;
    CHECK(tauriel::StoragePage::HealthDetail(ata_wear_health) ==
          QStringLiteral("92% LEFT"));
    tauriel::DiskHealth nvme_health;
    nvme_health.available = true;
    nvme_health.kind = "nvme";
    nvme_health.status = "GOOD";
    nvme_health.percent_used = 8;
    CHECK(tauriel::StoragePage::HealthDetail(nvme_health) ==
          QStringLiteral("92% LEFT"));
    tauriel::DiskHealth absent_health;
    CHECK(tauriel::StoragePage::HealthDetail(absent_health) ==
          QStringLiteral("NOT AVAILABLE"));
    if (argc > 3) {
      dash->grab().save(QStringLiteral("/tmp/opencode/page-storage.png"));
    }
  }

  // Cleaner section: fifth page between Storage and Settings, user-only
  // scan/review/cleanup flows, and layout at both compact and default sizes.
  CHECK(nav_cleaner->text() == QStringLiteral("CLEANER"));
  nav_cleaner->click();
  CHECK(stack->currentIndex() == 3);
  CHECK(nav_cleaner->objectName() == QStringLiteral("navOn"));
  CHECK(nav_dash->objectName() == QStringLiteral("navOff"));
  auto* cleaner_page_w =
      dash->findChild<QWidget*>(QStringLiteral("cleanerPage"));
  CHECK(cleaner_page_w != nullptr);
  auto* cleaner_title =
      cleaner_page_w->findChild<QLabel*>(QStringLiteral("cleanerTitle"));
  CHECK(cleaner_title != nullptr);
  CHECK(cleaner_title->text() == QStringLiteral("SYSTEM CLEANER"));
  auto* cleaner_status =
      cleaner_page_w->findChild<QLabel*>(QStringLiteral("cleanerStatus"));
  CHECK(cleaner_status != nullptr);
  CHECK(cleaner_status->text() == QStringLiteral("choose locations and scan"));
  auto* cleaner_progress = cleaner_page_w->findChild<QProgressBar*>(
      QStringLiteral("cleanerProgress"));
  CHECK(cleaner_progress != nullptr);
  CHECK(!cleaner_progress->isVisible());
  CHECK(!cleaner_progress->isTextVisible());
  auto* cleaner_scan =
      cleaner_page_w->findChild<QPushButton*>(QStringLiteral("cleanerScan"));
  auto* cleaner_cancel =
      cleaner_page_w->findChild<QPushButton*>(QStringLiteral("cleanerCancel"));
  auto* cleaner_review_btn =
      cleaner_page_w->findChild<QPushButton*>(QStringLiteral("cleanerReview"));
  CHECK(cleaner_scan != nullptr);
  CHECK(cleaner_cancel != nullptr);
  CHECK(cleaner_review_btn != nullptr);
  CHECK(cleaner_scan->text() == QStringLiteral("SCAN"));
  CHECK(cleaner_cancel->text() == QStringLiteral("CANCEL"));
  CHECK(cleaner_review_btn->text() == QStringLiteral("REVIEW & CLEAN"));
  CHECK(cleaner_scan->isEnabled());
  CHECK(!cleaner_cancel->isEnabled());
  CHECK(!cleaner_review_btn->isEnabled());
  auto* cleaner_table =
      cleaner_page_w->findChild<QTableView*>(QStringLiteral("cleanerTable"));
  CHECK(cleaner_table != nullptr);
  QAbstractItemModel* cleaner_model = cleaner_table->model();
  CHECK(cleaner_model != nullptr);
  CHECK(cleaner_model->columnCount() == 4);
  CHECK(cleaner_model->headerData(0, Qt::Horizontal, Qt::DisplayRole)
            .toString() == QStringLiteral("CATEGORY"));
  CHECK(cleaner_model->headerData(1, Qt::Horizontal, Qt::DisplayRole)
            .toString() == QStringLiteral("ITEM"));
  CHECK(cleaner_model->headerData(2, Qt::Horizontal, Qt::DisplayRole)
            .toString() == QStringLiteral("SIZE"));
  CHECK(cleaner_model->headerData(3, Qt::Horizontal, Qt::DisplayRole)
            .toString() == QStringLiteral("DETAIL"));
  CHECK(cleaner_model->rowCount() == 0);  // no scan on construction
  auto* cleaner_cache = cleaner_page_w->findChild<QCheckBox*>(
      QStringLiteral("cleanerCacheCheck"));
  auto* cleaner_trash = cleaner_page_w->findChild<QCheckBox*>(
      QStringLiteral("cleanerTrashCheck"));
  auto* cleaner_custom = cleaner_page_w->findChild<QCheckBox*>(
      QStringLiteral("cleanerCustomCheck"));
  CHECK(cleaner_cache != nullptr);
  CHECK(cleaner_trash != nullptr);
  CHECK(cleaner_custom != nullptr);
  CHECK(cleaner_cache->text() == QStringLiteral("Application caches"));
  CHECK(cleaner_trash->text() == QStringLiteral("Trash"));
  CHECK(cleaner_custom->text() == QStringLiteral("Scan custom folder"));
  CHECK(cleaner_cache->isChecked());
  CHECK(cleaner_trash->isChecked());
  CHECK(!cleaner_custom->isChecked());
  auto* cleaner_path = cleaner_page_w->findChild<QLineEdit*>(
      QStringLiteral("cleanerCustomPath"));
  auto* cleaner_mode =
      cleaner_page_w->findChild<QComboBox*>(QStringLiteral("cleanerMode"));
  auto* cleaner_age =
      cleaner_page_w->findChild<QSpinBox*>(QStringLiteral("cleanerAgeDays"));
  CHECK(cleaner_path != nullptr);
  CHECK(cleaner_mode != nullptr);
  CHECK(cleaner_age != nullptr);
  CHECK(cleaner_path->text().isEmpty());
  CHECK(!cleaner_path->isEnabled());
  CHECK(cleaner_mode->currentText() == QStringLiteral("DUPLICATES"));
  CHECK(cleaner_mode->count() == 3);
  CHECK(!cleaner_mode->isEnabled());
  CHECK(cleaner_age->value() == 90);
  CHECK(!cleaner_age->isEnabled());
  auto* cleaner_select_all =
      cleaner_page_w->findChild<QCheckBox*>(QStringLiteral("cleanerSelectAll"));
  auto* cleaner_filter =
      cleaner_page_w->findChild<QComboBox*>(QStringLiteral("cleanerFilter"));
  CHECK(cleaner_select_all != nullptr);
  CHECK(cleaner_filter != nullptr);
  CHECK(cleaner_filter->count() == 6);
  CHECK(cleaner_filter->currentText() == QStringLiteral("ALL"));
  CHECK(!cleaner_filter->isEnabled());

  const auto kWaitCleanerIdle = [cleaner_scan, cleaner_cancel]() {
    for (int i = 0; i < 800; ++i) {
      QCoreApplication::processEvents();
      if (cleaner_scan->isEnabled() && !cleaner_cancel->isEnabled()) {
        QCoreApplication::processEvents();
        return true;
      }
      QThread::msleep(10);
    }
    return false;
  };
  const auto kCleanerCell = [cleaner_model](int row, int column) {
    return cleaner_model
        ->data(cleaner_model->index(row, column), Qt::DisplayRole)
        .toString();
  };
  const auto kFindCleanerRow = [cleaner_model](const std::string& path) {
    const QString kPath = QString::fromStdString(path);
    for (int row = 0; row < cleaner_model->rowCount(); ++row) {
      if (cleaner_model->data(cleaner_model->index(row, 1), Qt::DisplayRole)
              .toString() == kPath) {
        return row;
      }
    }
    return -1;
  };

  // Page must fit at the 900x720 compact floor and at the 1180x864 default.
  QApplication::processEvents();
  QApplication::processEvents();
  CHECK(CleanerLayoutFits(cleaner_page_w));
  dash->resize(1180, 864);
  QApplication::processEvents();
  QApplication::processEvents();
  CHECK(CleanerLayoutFits(cleaner_page_w));
  dash->resize(900, 720);
  QApplication::processEvents();
  QApplication::processEvents();

  // Cache + trash fixture scan.
  cleaner_scan->click();
  CHECK(!cleaner_scan->isEnabled());
  CHECK(cleaner_cancel->isEnabled());
  CHECK(cleaner_progress->isVisible());
  CHECK(cleaner_status->text().startsWith(QStringLiteral("scanning…")));
  CHECK(cleaner_status->text().contains(QStringLiteral("0 entries")));
  CHECK(cleaner_status->text().contains(QStringLiteral("elapsed 0s")));
  QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
  CHECK(CleanerLayoutFits(cleaner_page_w, true));
  CHECK(kWaitCleanerIdle());
  CHECK(cleaner_scan->isEnabled());
  CHECK(!cleaner_cancel->isEnabled());
  CHECK(!cleaner_progress->isVisible());
  CHECK(cleaner_model->rowCount() == 2);
  const int kCacheRow = kFindCleanerRow(kCacheItem.string());
  const int kTrashRow = kFindCleanerRow(kTrashData.string());
  CHECK(kCacheRow >= 0);
  CHECK(kTrashRow >= 0);
  CHECK(kCleanerCell(kCacheRow, 0) == QStringLiteral("CACHE"));
  CHECK(kCleanerCell(kCacheRow, 2) == QStringLiteral("3.0 K"));
  CHECK(kCleanerCell(kCacheRow, 3) == QStringLiteral("dir · 2 files"));
  CHECK(kCleanerCell(kTrashRow, 0) == QStringLiteral("TRASH"));
  CHECK(kCleanerCell(kTrashRow, 2) == QStringLiteral("512 B"));
  CHECK(kCleanerCell(kTrashRow, 3) == QStringLiteral("entry"));
  CHECK(cleaner_model->data(cleaner_model->index(kCacheRow, 1), Qt::ToolTipRole)
            .toString() == QString::fromStdString(kCacheItem.string()));
  CHECK(cleaner_model->data(cleaner_model->index(kTrashRow, 1), Qt::ToolTipRole)
            .toString() == QString::fromStdString(kTrashData.string()));
  for (int row = 0; row < cleaner_model->rowCount(); ++row) {
    const QModelIndex kCategory = cleaner_model->index(row, 0);
    CHECK(cleaner_model->flags(kCategory).testFlag(Qt::ItemIsUserCheckable));
    CHECK(kCategory.data(Qt::CheckStateRole).toInt() ==
          static_cast<int>(Qt::Checked));
  }
  CHECK(cleaner_select_all->checkState() == Qt::Checked);
  CHECK(cleaner_review_btn->isEnabled());
  CHECK(cleaner_status->text().contains(QStringLiteral("2 items")));
  CHECK(cleaner_status->text().contains(QStringLiteral("3.5 K found")));
  CHECK(cleaner_status->text().contains(QStringLiteral("2 selected")));
  QApplication::processEvents();
  CHECK(CleanerLayoutFits(cleaner_page_w));

  // Review dialog: exact target count (one per cache child + trash entry),
  // directory/target detail, and cancel leaves every target on disk.
  cleaner_review_btn->click();
  QApplication::processEvents();
  auto* cleaner_review_dialog =
      cleaner_page_w->findChild<QDialog*>(QStringLiteral("cleanerReview"));
  CHECK(cleaner_review_dialog != nullptr);
  CHECK(cleaner_review_dialog->isVisible());
  auto* cleaner_review_confirm = cleaner_review_dialog->findChild<QPushButton*>(
      QStringLiteral("cleanerReviewConfirm"));
  auto* cleaner_review_cancel = cleaner_review_dialog->findChild<QPushButton*>(
      QStringLiteral("cleanerReviewCancel"));
  CHECK(cleaner_review_confirm != nullptr);
  CHECK(cleaner_review_cancel != nullptr);
  CHECK(cleaner_review_dialog->findChild<QScrollArea*>(
            QStringLiteral("cleanerReviewScroll")) != nullptr);
  CHECK(cleaner_review_confirm->text() ==
        QStringLiteral("DELETE 2 TARGETS (3.5 K)"));
  CHECK(cleaner_review_cancel->isDefault());
  bool review_has_cache = false;
  bool review_has_trash = false;
  const auto kReviewTargets = cleaner_review_dialog->findChildren<QLabel*>(
      QStringLiteral("cleanerReviewTarget"));
  CHECK(kReviewTargets.size() == 2);
  for (QLabel* target : kReviewTargets) {
    if (target->text().contains(QString::fromStdString(kCacheItem.string()))) {
      review_has_cache = target->text().contains(QStringLiteral("3.0 K")) &&
                         target->text().contains(QStringLiteral("2 files"));
    }
    if (target->text().contains(QString::fromStdString(kTrashData.string()))) {
      review_has_trash = target->text().contains(QStringLiteral("info:")) &&
                         target->text().contains(QString::fromStdString(
                             (kTrashInfo / "old.bin.trashinfo").string()));
    }
  }
  CHECK(review_has_cache);
  CHECK(review_has_trash);
  cleaner_review_cancel->click();
  CHECK(!cleaner_review_dialog->isVisible());
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  CHECK(cleaner_page_w->findChild<QDialog*>(QStringLiteral("cleanerReview")) ==
        nullptr);
  CHECK(std::filesystem::exists(kCacheItem));
  CHECK(std::filesystem::exists(kTrashData));
  CHECK(std::filesystem::exists(kTrashInfo / "old.bin.trashinfo"));
  CHECK(cleaner_model->rowCount() == 2);

  // Selection cleanup: unchecking trash leaves it untouched and narrows the
  // review/confirm target count to the single cache directory.
  CHECK(kTrashRow != kCacheRow);
  CHECK(cleaner_model->setData(cleaner_model->index(kTrashRow, 0),
                               Qt::Unchecked, Qt::CheckStateRole));
  CHECK(cleaner_model
            ->data(cleaner_model->index(kTrashRow, 0), Qt::CheckStateRole)
            .toInt() == static_cast<int>(Qt::Unchecked));
  QApplication::processEvents();
  CHECK(cleaner_select_all->checkState() == Qt::PartiallyChecked);
  CHECK(cleaner_status->text().contains(QStringLiteral("1 selected (3.0 K)")));
  cleaner_review_btn->click();
  QApplication::processEvents();
  cleaner_review_dialog =
      cleaner_page_w->findChild<QDialog*>(QStringLiteral("cleanerReview"));
  CHECK(cleaner_review_dialog != nullptr);
  cleaner_review_confirm = cleaner_review_dialog->findChild<QPushButton*>(
      QStringLiteral("cleanerReviewConfirm"));
  CHECK(cleaner_review_confirm != nullptr);
  CHECK(cleaner_review_confirm->text() ==
        QStringLiteral("DELETE 1 TARGET (3.0 K)"));
  const auto kOneTargets = cleaner_review_dialog->findChildren<QLabel*>(
      QStringLiteral("cleanerReviewTarget"));
  CHECK(kOneTargets.size() == 1);
  CHECK(kOneTargets[0]->text().contains(
      QString::fromStdString(kCacheItem.string())));
  cleaner_review_confirm->click();
  CHECK(!cleaner_scan->isEnabled());
  CHECK(cleaner_cancel->isEnabled());
  CHECK(cleaner_progress->isVisible());
  CHECK(cleaner_status->text().startsWith(QStringLiteral("cleaning…")));
  CHECK(cleaner_status->text().contains(QStringLiteral("elapsed 0s")));
  QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
  CHECK(CleanerLayoutFits(cleaner_page_w, true));
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  CHECK(kWaitCleanerIdle());
  CHECK(!cleaner_progress->isVisible());
  CHECK(cleaner_progress->maximum() == 1);
  CHECK(cleaner_scan->text() == QStringLiteral("SCAN AGAIN"));
  CHECK(std::filesystem::exists(kCacheRoot));
  CHECK(!std::filesystem::exists(kCacheItem));
  CHECK(std::filesystem::exists(kTrashData));
  CHECK(std::filesystem::exists(kTrashInfo / "old.bin.trashinfo"));
  CHECK(cleaner_model->rowCount() == 0);  // processed rows cleared
  CHECK(!cleaner_review_btn->isEnabled());
  CHECK(cleaner_status->text().contains(QStringLiteral("freed 3.0 K")));
  CHECK(cleaner_status->text().contains(QStringLiteral("1 deleted")));
  CHECK(cleaner_status->text().contains(QStringLiteral("0 partial")));
  CHECK(cleaner_status->text().contains(QStringLiteral("0 skipped")));
  CHECK(cleaner_status->text().contains(QStringLiteral("0 failed")));
  CHECK(cleaner_page_w->findChild<QDialog*>(QStringLiteral("cleanerReport")) ==
        nullptr);
  QApplication::processEvents();
  CHECK(CleanerLayoutFits(cleaner_page_w));

  const auto kReadCleanerLog = [&kStateRoot]() {
    QFile file(QString::fromStdString(
        (kStateRoot / "tauriel" / "cleaner.log").string()));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
      return QString();
    }
    return QString::fromUtf8(file.readAll());
  };
  {
    const QString kLog = kReadCleanerLog();
    CHECK(kLog.contains(QStringLiteral("application_cache")));
    CHECK(kLog.contains(QString::fromStdString(kCacheItem.string())));
    CHECK(kLog.contains(QStringLiteral("\tdeleted\t")));
  }

  // Duplicate keep-one flow in an explicit custom folder.
  cleaner_cache->setChecked(false);
  cleaner_trash->setChecked(false);
  cleaner_custom->setChecked(true);
  QApplication::processEvents();
  CHECK(cleaner_path->isEnabled());
  CHECK(cleaner_mode->isEnabled());
  CHECK(!cleaner_age->isEnabled());
  const QString kDupPrefix =
      QString::fromStdString(kRoot.string()) + QStringLiteral("/du");
  cleaner_path->setText(kDupPrefix);
  cleaner_path->textEdited(kDupPrefix);
  for (int i = 0; i < 40; ++i) {
    QCoreApplication::processEvents();
    QThread::msleep(10);
  }
  auto* cleaner_completer = cleaner_path->completer();
  CHECK(cleaner_completer != nullptr);
  CHECK(cleaner_completer->completionCount() >= 1);
  CHECK(cleaner_completer->currentCompletion().endsWith(
      QStringLiteral("/dupes/")));
  cleaner_path->setText(QString::fromStdString(kDupesRoot.string()));
  cleaner_scan->click();
  CHECK(cleaner_scan->text() == QStringLiteral("SCAN"));
  CHECK(!cleaner_scan->isEnabled());
  CHECK(cleaner_cancel->isEnabled());
  CHECK(cleaner_progress->isVisible());
  CHECK(cleaner_status->text().startsWith(QStringLiteral("scanning…")));
  dash->resize(1180, 864);
  QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
  CHECK(CleanerLayoutFits(cleaner_page_w, true));
  dash->resize(900, 720);
  QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
  CHECK(CleanerLayoutFits(cleaner_page_w, true));
  CHECK(kWaitCleanerIdle());
  CHECK(!cleaner_progress->isVisible());
  CHECK(cleaner_model->rowCount() == 1);
  CHECK(kCleanerCell(0, 0) == QStringLiteral("DUPES"));
  CHECK(kCleanerCell(0, 2) == QStringLiteral("2.0 K"));
  CHECK(kCleanerCell(0, 3) == QStringLiteral("3 copies"));
  CHECK(cleaner_status->text().contains(QStringLiteral("1 items")));
  CHECK(cleaner_status->text().contains(QStringLiteral("2.0 K found")));
  cleaner_review_btn->click();
  QApplication::processEvents();
  cleaner_review_dialog =
      cleaner_page_w->findChild<QDialog*>(QStringLiteral("cleanerReview"));
  CHECK(cleaner_review_dialog != nullptr);
  cleaner_review_confirm = cleaner_review_dialog->findChild<QPushButton*>(
      QStringLiteral("cleanerReviewConfirm"));
  CHECK(cleaner_review_confirm != nullptr);
  CHECK(cleaner_review_confirm->text() ==
        QStringLiteral("DELETE 2 TARGETS (2.0 K)"));
  auto* cleaner_review_group = cleaner_review_dialog->findChild<QLabel*>(
      QStringLiteral("cleanerReviewGroup"));
  CHECK(cleaner_review_group != nullptr);
  CHECK(cleaner_review_group->text().contains(QStringLiteral("3 copies")));
  CHECK(cleaner_review_group->text().contains(QStringLiteral("keep one")));
  const auto kKeepRadios = cleaner_review_dialog->findChildren<QRadioButton*>(
      QStringLiteral("cleanerKeepRadio"));
  CHECK(kKeepRadios.size() == 3);
  QRadioButton* keep_a = nullptr;
  QRadioButton* keep_b = nullptr;
  for (QRadioButton* radio : kKeepRadios) {
    const QString kPath = radio->property("path").toString();
    if (kPath.endsWith(QStringLiteral("/a.txt"))) {
      keep_a = radio;
    }
    if (kPath.endsWith(QStringLiteral("/b.txt"))) {
      keep_b = radio;
    }
  }
  CHECK(keep_a != nullptr);
  CHECK(keep_b != nullptr);
  CHECK(keep_a->isChecked());  // lexical first is the default keep copy
  CHECK(!keep_b->isChecked());
  keep_b->click();
  CHECK(keep_b->isChecked());
  CHECK(!keep_a->isChecked());
  cleaner_review_confirm->click();
  CHECK(!cleaner_scan->isEnabled());
  CHECK(cleaner_cancel->isEnabled());
  CHECK(cleaner_progress->isVisible());
  CHECK(cleaner_status->text().startsWith(QStringLiteral("cleaning…")));
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  CHECK(kWaitCleanerIdle());
  CHECK(!cleaner_progress->isVisible());
  CHECK(cleaner_progress->maximum() == 2);
  CHECK(cleaner_scan->text() == QStringLiteral("SCAN AGAIN"));
  CHECK(!std::filesystem::exists(kDupesRoot / "a.txt"));
  CHECK(std::filesystem::exists(kDupesRoot / "b.txt"));
  CHECK(!std::filesystem::exists(kDupesRoot / "c.txt"));
  CHECK(std::filesystem::exists(kDupesRoot / "unique.txt"));
  CHECK(std::filesystem::exists(kDupesRoot));
  CHECK(cleaner_model->rowCount() == 0);
  CHECK(cleaner_status->text().contains(QStringLiteral("freed 2.0 K")));
  CHECK(cleaner_status->text().contains(QStringLiteral("2 deleted")));
  CHECK(cleaner_status->text().contains(QStringLiteral("0 skipped")));
  CHECK(cleaner_page_w->findChild<QDialog*>(QStringLiteral("cleanerReport")) ==
        nullptr);
  {
    const QString kLog = kReadCleanerLog();
    CHECK(kLog.contains(QStringLiteral("duplicate_files")));
    CHECK(
        kLog.contains(QString::fromStdString((kDupesRoot / "a.txt").string())));
    CHECK(
        kLog.contains(QString::fromStdString((kDupesRoot / "c.txt").string())));
    CHECK(!kLog.contains(
        QString::fromStdString((kDupesRoot / "b.txt").string())));
  }

  // Cleanup report scan-again action: another old file is changed after
  // scan so cleanup ends in a partial report. Cleanup alone must not start
  // a scan; the report button closes the report and starts one fresh scan
  // with the controls unchanged.
  const std::filesystem::path kReportRoot = kRoot / "report-old";
  std::filesystem::create_directories(kReportRoot, ec);
  CHECK(!ec);
  const std::filesystem::path kReportFile = kReportRoot / "target.bin";
  CHECK(WriteBytes(kReportFile, 1024, 'R'));
  CHECK(SetFileAgeDays(kReportFile, 100));
  cleaner_mode->setCurrentIndex(
      cleaner_mode->findText(QStringLiteral("OLD FILES")));
  cleaner_age->setValue(10);
  cleaner_path->setText(QString::fromStdString(kReportRoot.string()));
  QApplication::processEvents();
  cleaner_scan->click();
  CHECK(cleaner_scan->text() == QStringLiteral("SCAN"));
  CHECK(!cleaner_scan->isEnabled());
  CHECK(kWaitCleanerIdle());
  CHECK(cleaner_model->rowCount() == 1);
  CHECK(kCleanerCell(0, 0) == QStringLiteral("OLD FILES"));
  CHECK(WriteBytes(kReportFile, 1200, 'Q'));
  CHECK(SetFileAgeDays(kReportFile, 101));
  cleaner_review_btn->click();
  QApplication::processEvents();
  cleaner_review_dialog =
      cleaner_page_w->findChild<QDialog*>(QStringLiteral("cleanerReview"));
  CHECK(cleaner_review_dialog != nullptr);
  cleaner_review_confirm = cleaner_review_dialog->findChild<QPushButton*>(
      QStringLiteral("cleanerReviewConfirm"));
  CHECK(cleaner_review_confirm != nullptr);
  cleaner_review_confirm->click();
  CHECK(!cleaner_scan->isEnabled());
  CHECK(cleaner_cancel->isEnabled());
  CHECK(kWaitCleanerIdle());
  CHECK(cleaner_scan->isEnabled());
  CHECK(!cleaner_cancel->isEnabled());
  CHECK(!cleaner_progress->isVisible());
  CHECK(cleaner_scan->text() == QStringLiteral("SCAN AGAIN"));
  QApplication::processEvents();
  auto* cleaner_report_rescan =
      cleaner_page_w->findChild<QDialog*>(QStringLiteral("cleanerReport"));
  CHECK(cleaner_report_rescan != nullptr);
  CHECK(cleaner_report_rescan->isVisible());
  CHECK(cleaner_model->rowCount() == 0);  // no auto rescan after cleanup
  CHECK(cleaner_status->text().contains(QStringLiteral("1 skipped")));
  auto* cleaner_report_scan_again =
      cleaner_report_rescan->findChild<QPushButton*>(
          QStringLiteral("cleanerReportScanAgain"));
  CHECK(cleaner_report_scan_again != nullptr);
  CHECK(cleaner_report_scan_again->isVisible());
  CHECK(cleaner_report_scan_again->text() == QStringLiteral("SCAN AGAIN"));
  cleaner_report_scan_again->click();
  CHECK(!cleaner_report_rescan->isVisible());
  CHECK(!cleaner_scan->isEnabled());
  CHECK(cleaner_cancel->isEnabled());
  CHECK(cleaner_progress->isVisible());
  CHECK(cleaner_status->text().startsWith(QStringLiteral("scanning…")));
  CHECK(cleaner_custom->isChecked());
  CHECK(!cleaner_cache->isChecked());
  CHECK(!cleaner_trash->isChecked());
  CHECK(cleaner_path->text() == QString::fromStdString(kReportRoot.string()));
  CHECK(cleaner_mode->currentText() == QStringLiteral("OLD FILES"));
  CHECK(cleaner_age->value() == 10);
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  CHECK(cleaner_page_w->findChild<QDialog*>(QStringLiteral("cleanerReport")) ==
        nullptr);
  CHECK(kWaitCleanerIdle());
  CHECK(!cleaner_progress->isVisible());
  CHECK(cleaner_model->rowCount() == 1);
  CHECK(kCleanerCell(0, 0) == QStringLiteral("OLD FILES"));
  CHECK(kCleanerCell(0, 1) == QString::fromStdString(kReportFile.string()));

  // Bounded warning summary: four depth-limit warnings render the first
  // three plus a +1 summary, with each warning elided to its budget.
  const std::filesystem::path kDeepRoot = kRoot / "deep-warnings";
  std::string shared = kDeepRoot.string();
  for (int i = 0; i < 200; ++i) {
    shared += "/a";
  }
  std::filesystem::create_directories(shared, ec);
  CHECK(!ec);
  for (int branch = 0; branch < 4; ++branch) {
    std::string path = shared + "/b" + std::to_string(100 + branch);
    for (int i = 0; i < 57; ++i) {
      path += "/c";
    }
    std::filesystem::create_directories(path, ec);
    CHECK(!ec);
  }
  cleaner_mode->setCurrentIndex(
      cleaner_mode->findText(QStringLiteral("DUPLICATES")));
  cleaner_path->setText(QString::fromStdString(kDeepRoot.string()));
  QApplication::processEvents();
  cleaner_scan->click();
  CHECK(!cleaner_scan->isEnabled());
  CHECK(kWaitCleanerIdle());
  CHECK(cleaner_model->rowCount() == 0);
  CHECK(cleaner_status->text().contains(QStringLiteral("warnings: ")));
  CHECK(cleaner_status->text().count(
            QStringLiteral("folder depth limit reached")) == 3);
  CHECK(cleaner_status->text().contains(QStringLiteral("+1 more warnings")));
  CHECK(cleaner_status->text().contains(QStringLiteral("…")));
  CHECK(!cleaner_status->text().contains(QString::fromStdString(shared)));
  CHECK(cleaner_status->text().size() < 700);
  CHECK(CleanerLayoutFits(cleaner_page_w));

  // Changed old file after scan: cleanup skips that target, deletes the
  // unchanged one, clears the stale rows, and opens the partial report.
  cleaner_mode->setCurrentIndex(
      cleaner_mode->findText(QStringLiteral("OLD FILES")));
  cleaner_age->setValue(10);
  cleaner_path->setText(QString::fromStdString(kOldRoot.string()));
  QApplication::processEvents();
  CHECK(cleaner_age->isEnabled());
  cleaner_scan->click();
  CHECK(cleaner_scan->text() == QStringLiteral("SCAN"));
  CHECK(!cleaner_scan->isEnabled());
  CHECK(cleaner_cancel->isEnabled());
  CHECK(cleaner_progress->isVisible());
  CHECK(cleaner_status->text().startsWith(QStringLiteral("scanning…")));
  CHECK(kWaitCleanerIdle());
  CHECK(!cleaner_progress->isVisible());
  CHECK(cleaner_model->rowCount() == 2);
  const int kStableRow = kFindCleanerRow(kOldStable.string());
  const int kChangedRow = kFindCleanerRow(kOldChanged.string());
  CHECK(kStableRow >= 0);
  CHECK(kChangedRow >= 0);
  CHECK(kCleanerCell(kStableRow, 0) == QStringLiteral("OLD FILES"));
  CHECK(kCleanerCell(kStableRow, 2) == QStringLiteral("2.0 K"));
  CHECK(kCleanerCell(kStableRow, 3).endsWith(QStringLiteral(" days")));
  CHECK(kCleanerCell(kChangedRow, 2) == QStringLiteral("1.0 K"));
  CHECK(WriteBytes(kOldChanged, 300, 'X'));
  cleaner_review_btn->click();
  QApplication::processEvents();
  cleaner_review_dialog =
      cleaner_page_w->findChild<QDialog*>(QStringLiteral("cleanerReview"));
  CHECK(cleaner_review_dialog != nullptr);
  cleaner_review_confirm = cleaner_review_dialog->findChild<QPushButton*>(
      QStringLiteral("cleanerReviewConfirm"));
  CHECK(cleaner_review_confirm != nullptr);
  CHECK(cleaner_review_confirm->text() ==
        QStringLiteral("DELETE 2 TARGETS (3.0 K)"));
  cleaner_review_confirm->click();
  CHECK(!cleaner_scan->isEnabled());
  CHECK(cleaner_cancel->isEnabled());
  CHECK(cleaner_progress->isVisible());
  CHECK(cleaner_status->text().startsWith(QStringLiteral("cleaning…")));
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  CHECK(kWaitCleanerIdle());
  CHECK(!cleaner_progress->isVisible());
  CHECK(cleaner_progress->maximum() == 2);
  CHECK(cleaner_scan->text() == QStringLiteral("SCAN AGAIN"));
  QApplication::processEvents();
  auto* cleaner_report =
      cleaner_page_w->findChild<QDialog*>(QStringLiteral("cleanerReport"));
  CHECK(cleaner_report != nullptr);
  CHECK(cleaner_report->isVisible());
  auto* cleaner_report_summary = cleaner_report->findChild<QLabel*>(
      QStringLiteral("cleanerReportSummary"));
  CHECK(cleaner_report_summary != nullptr);
  CHECK(cleaner_report_summary->text() ==
        QStringLiteral("Some targets were not fully deleted."));
  auto* cleaner_report_table = cleaner_report->findChild<QTableWidget*>(
      QStringLiteral("cleanerReportTable"));
  CHECK(cleaner_report_table != nullptr);
  CHECK(cleaner_report_table->columnCount() == 4);
  CHECK(cleaner_report_table->horizontalHeaderItem(0)->text() ==
        QStringLiteral("TARGET"));
  CHECK(cleaner_report_table->horizontalHeaderItem(1)->text() ==
        QStringLiteral("OUTCOME"));
  CHECK(cleaner_report_table->horizontalHeaderItem(2)->text() ==
        QStringLiteral("FREED"));
  CHECK(cleaner_report_table->horizontalHeaderItem(3)->text() ==
        QStringLiteral("REASON"));
  CHECK(cleaner_report_table->rowCount() == 1);
  CHECK(cleaner_report_table->item(0, 0)->text() ==
        QString::fromStdString(kOldChanged.string()));
  CHECK(cleaner_report_table->item(0, 1)->text() == QStringLiteral("SKIPPED"));
  CHECK(cleaner_report_table->item(0, 2)->text() == QStringLiteral("0 B"));
  CHECK(cleaner_report_table->item(0, 3)->text().contains(
      QStringLiteral("changed")));
  CHECK(cleaner_report_table->item(0, 3)->toolTip().contains(
      QStringLiteral("changed")));
  CHECK(!std::filesystem::exists(kOldStable));
  CHECK(std::filesystem::exists(kOldChanged));
  CHECK(cleaner_model->rowCount() == 0);
  CHECK(!cleaner_review_btn->isEnabled());
  CHECK(cleaner_status->text().contains(QStringLiteral("freed 2.0 K")));
  CHECK(cleaner_status->text().contains(QStringLiteral("1 deleted")));
  CHECK(cleaner_status->text().contains(QStringLiteral("0 partial")));
  CHECK(cleaner_status->text().contains(QStringLiteral("1 skipped")));
  CHECK(cleaner_status->text().contains(QStringLiteral("0 failed")));
  {
    const QString kLog = kReadCleanerLog();
    CHECK(kLog.contains(QStringLiteral("old_files")));
    CHECK(kLog.contains(QString::fromStdString(kOldStable.string())));
    CHECK(kLog.contains(QString::fromStdString(kOldChanged.string())));
    CHECK(kLog.contains(QStringLiteral("\tskipped\t")));
  }
  auto* cleaner_report_close = cleaner_report->findChild<QPushButton*>(
      QStringLiteral("cleanerReportClose"));
  CHECK(cleaner_report_close != nullptr);
  cleaner_report_close->click();
  CHECK(!cleaner_report->isVisible());
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  CHECK(cleaner_page_w->findChild<QDialog*>(QStringLiteral("cleanerReport")) ==
        nullptr);
  dash->resize(900, 720);
  QApplication::processEvents();
  CHECK(CleanerLayoutFits(cleaner_page_w));

  // Settings section: fifth nav entry, complete at the compact floor.
  QPushButton* settings_btn = nullptr;
  for (QPushButton* b : dash->findChildren<QPushButton*>()) {
    if (b->text() == QStringLiteral("SETTINGS")) {
      settings_btn = b;
    }
  }
  CHECK(settings_btn != nullptr);
  settings_btn->click();
  CHECK(stack->currentIndex() == 4);
  CHECK(settings_btn->objectName() == QStringLiteral("navOn"));
  CHECK(nav_dash->objectName() == QStringLiteral("navOff"));
  CHECK(settings_btn->width() >= settings_btn->sizeHint().width());
  auto* meta_label = dash->findChild<QLabel*>(QStringLiteral("meta"));
  CHECK(meta_label != nullptr);
  CHECK(settings_btn->geometry().right() <= meta_label->geometry().left());

  auto* lang_combo = dash->findChild<QComboBox*>(QStringLiteral("langCombo"));
  CHECK(lang_combo != nullptr);
  CHECK(lang_combo->count() == 6);
  CHECK(lang_combo->currentIndex() == 0);  // fresh config, default en
  auto* settings_page_w =
      dash->findChild<QWidget*>(QStringLiteral("settingsPage"));
  CHECK(settings_page_w != nullptr);
  CHECK(settings_page_w->findChild<QComboBox*>(QStringLiteral("diskCombo")) ==
        nullptr);
  CHECK(
      settings_page_w->findChildren<QWidget*>(QStringLiteral("card")).size() ==
      2);  // appearance + about, no storage card
  auto* appearance_title =
      settings_page_w->findChild<QLabel*>(QStringLiteral("cardTitle"));
  CHECK(appearance_title != nullptr);
  CHECK(appearance_title->text() == QStringLiteral("APPEARANCE"));

  // Every language: nav + first dashboard card title must follow. Page
  // children are replaced by the language-switch rebuild, so find fresh.
  struct LangSample {
    int index;
    const char* nav;
    const char* dash_card;
    const char* apps_card;
    const char* filter;
    const char* apps_sub;
    const char* nav_storage;
    const char* storage_card;
    const char* dirs_card;
    const char* temp_card;
    const char* nav_cleaner;
    const char* cleaner_scan;
    const char* cleaner_title;
    const char* cleaner_found_card;
    const char* cleaner_locations_card;
    const char* cleaner_custom_card;
  };
  const std::array kLangSamples = {
      LangSample{1, "PENGATURAN", "AKTIVITAS SISTEM", "PAKET TERPASANG",
                 "FILTER PAKET…", "TIDAK ADA DATA PAKET", "PENYIMPANAN",
                 "SEMUA SISTEM BERKAS TERPASANG", "DIREKTORI TERBESAR",
                 "INFO DISK", "PEMBERSIH", "PINDAI LAGI", "PEMBERSIH SISTEM",
                 "ITEM DITEMUKAN", "LOKASI PENGGUNA", "FOLDER KHUSUS"},
      LangSample{
          4, "INSTELLINGEN", "SYSTEEMACTIVITEIT", "GEÏNSTALLEERDE PAKKETTEN",
          "PAKKETTEN FILTEREN…", "GEEN PAKKETDATA", "OPSLAG",
          "ALLE AANGEKOPPELDE BESTANDSSYSTEMEN", "GROOTSTE MAPS", "SCHIJFINFO",
          "OPSCHONER", "OPNIEUW SCANNEN", "SYSTEEMOPSCHONER", "GEVONDEN ITEMS",
          "GEBRUIKERSLOCATIES", "AANGEPASTE MAP"},
      LangSample{
          5, "CONFIGURACIÓN", "ACTIVIDAD DEL SISTEMA", "PAQUETES INSTALADOS",
          "FILTRAR PAQUETES…", "SIN DATOS DE PAQUETES", "ALMACENAMIENTO",
          "TODOS LOS SISTEMAS DE ARCHIVOS MONTADOS", "DIRECTORIOS MÁS GRANDES",
          "INFO DEL DISCO", "LIMPIADOR", "ANALIZAR DE NUEVO",
          "LIMPIADOR DEL SISTEMA", "ELEMENTOS ENCONTRADOS",
          "UBICACIONES DEL USUARIO", "CARPETA PERSONALIZADA"},
      LangSample{3, "PARAMÈTRES", "ACTIVITÉ SYSTÈME", "PAQUETS INSTALLÉS",
                 "FILTRER LES PAQUETS…", "AUCUNE DONNÉE DE PAQUET", "STOCKAGE",
                 "TOUS LES SYSTÈMES DE FICHIERS MONTÉS", "PLUS GRANDS DOSSIERS",
                 "INFOS DISQUE", "NETTOYEUR", "ANALYSER À NOUVEAU",
                 "NETTOYEUR SYSTÈME", "ÉLÉMENTS TROUVÉS",
                 "EMPLACEMENTS UTILISATEUR", "DOSSIER PERSONNALISÉ"},
      LangSample{2, "الإعدادات", "نشاط النظام", "الحزم المثبتة", "تصفية الحزم…",
                 "لا توجد بيانات حزم", "التخزين", "جميع أنظمة الملفات المثبتة",
                 "أكبر المجلدات", "معلومات القرص", "المنظف", "فحص مرة أخرى",
                 "منظف النظام", "العناصر التي تم العثور عليها",
                 "مواقع المستخدم", "مجلد مخصص"},
  };
  for (const LangSample& sample : kLangSamples) {
    lang_combo->setCurrentIndex(sample.index);
    CHECK(settings_btn->text() == QString::fromUtf8(sample.nav));
    CHECK(storage_btn->text() == QString::fromUtf8(sample.nav_storage));
    CHECK(nav_cleaner->text() == QString::fromUtf8(sample.nav_cleaner));
    auto* cleaner_page_l =
        dash->findChild<QWidget*>(QStringLiteral("cleanerPage"));
    CHECK(cleaner_page_l != nullptr);
    auto* cleaner_title_l =
        cleaner_page_l->findChild<QLabel*>(QStringLiteral("cleanerTitle"));
    CHECK(cleaner_title_l != nullptr);
    CHECK(cleaner_title_l->text() == QString::fromUtf8(sample.cleaner_title));
    auto* cleaner_scan_l =
        cleaner_page_l->findChild<QPushButton*>(QStringLiteral("cleanerScan"));
    CHECK(cleaner_scan_l != nullptr);
    CHECK(cleaner_scan_l->text() == QString::fromUtf8(sample.cleaner_scan));
    bool found_cleaner_found = false;
    bool found_cleaner_locations = false;
    bool found_cleaner_custom = false;
    for (QLabel* title :
         cleaner_page_l->findChildren<QLabel*>(QStringLiteral("cardTitle"))) {
      if (title->text() == QString::fromUtf8(sample.cleaner_found_card)) {
        found_cleaner_found = true;
      }
      if (title->text() == QString::fromUtf8(sample.cleaner_locations_card)) {
        found_cleaner_locations = true;
      }
      if (title->text() == QString::fromUtf8(sample.cleaner_custom_card)) {
        found_cleaner_custom = true;
      }
    }
    CHECK(found_cleaner_found);
    CHECK(found_cleaner_locations);
    CHECK(found_cleaner_custom);
    // Storage page: nav label and card title follow the language; the
    // page itself is found fresh (Darkly reparents during nav animation).
    auto* storage_page_l =
        dash->findChild<QWidget*>(QStringLiteral("storagePage"));
    CHECK(storage_page_l != nullptr);
    auto* storage_title =
        storage_page_l->findChild<QLabel*>(QStringLiteral("cardTitle"));
    CHECK(storage_title != nullptr);
    CHECK(storage_title->text() == QString::fromUtf8(sample.storage_card));
    auto* dir_table_l =
        storage_page_l->findChild<QTableWidget*>(QStringLiteral("dirTable"));
    CHECK(dir_table_l != nullptr);
    auto* dir_title = dir_table_l->parentWidget()->findChild<QLabel*>(
        QStringLiteral("cardTitle"));
    CHECK(dir_title != nullptr);
    CHECK(dir_title->text() == QString::fromUtf8(sample.dirs_card));
    auto* temp_grid_l =
        storage_page_l->findChild<QWidget*>(QStringLiteral("diskTempGrid"));
    CHECK(temp_grid_l != nullptr);
    auto* temp_title_l = temp_grid_l->parentWidget()->findChild<QLabel*>(
        QStringLiteral("cardTitle"));
    CHECK(temp_title_l != nullptr);
    CHECK(temp_title_l->text() == QString::fromUtf8(sample.temp_card));
    // Scope to the page by objectName: the loaded Darkly style inserts a
    // TransitionWidget into the stack and reparents pages during nav
    // animations, so QObject child order is not stable (layout order is).
    auto* dash_page_w =
        dash->findChild<QWidget*>(QStringLiteral("dashboardPage"));
    CHECK(dash_page_w != nullptr);
    auto* dash_title =
        dash_page_w->findChild<QLabel*>(QStringLiteral("cardTitle"));
    CHECK(dash_title != nullptr);
    CHECK(dash_title->text() == QString::fromUtf8(sample.dash_card));
    // Apps page: installed card title (uppercased by MakeCard), filter
    // placeholder (raw), and the empty-state subtitle (uppercased; the
    // sandbox has no packages, so the "no package data" branch renders).
    auto* apps_page_w = dash->findChild<QWidget*>(QStringLiteral("appsPage"));
    CHECK(apps_page_w != nullptr);
    auto* apps_title =
        apps_page_w->findChild<QLabel*>(QStringLiteral("cardTitle"));
    CHECK(apps_title != nullptr);
    CHECK(apps_title->text() == QString::fromUtf8(sample.apps_card));
    auto* pkg_filter =
        apps_page_w->findChild<QLineEdit*>(QStringLiteral("pkgFilter"));
    CHECK(pkg_filter != nullptr);
    CHECK(pkg_filter->placeholderText() == QString::fromUtf8(sample.filter));
    auto* apps_sub = apps_page_w->findChild<QLabel*>(QStringLiteral("cardSub"));
    CHECK(apps_sub != nullptr);
    CHECK(apps_sub->text() == QString::fromUtf8(sample.apps_sub));
    if (sample.index == 5) {  // longest strings: header must still fit
      dash->layout()->activate();
      CHECK(settings_btn->geometry().right() <= meta_label->geometry().left());
    }
    if (sample.index == 3) {  // visual proof: dashboard fully in French
      nav_dash->click();
      CHECK(stack->currentIndex() == 0);
      // meta_ is dynamic: force one Refresh tick so the screenshot shows
      // it re-rendered in French, not the previous language's text.
      auto* timer = dash->findChild<QTimer*>();
      CHECK(timer != nullptr);
      QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection);
      CHECK(meta_label->text().contains(QStringLiteral("NOYAU")));
      dash->grab().save(QStringLiteral("/tmp/opencode/page-dashboard-fr.png"));
      storage_btn->click();
      CHECK(stack->currentIndex() == 2);
      dash->grab().save(QStringLiteral("/tmp/opencode/page-storage-fr.png"));
      nav_cleaner->click();
      CHECK(stack->currentIndex() == 3);
      settings_btn->click();
      CHECK(stack->currentIndex() == 4);
    }
    nav_cleaner->click();
    CHECK(stack->currentIndex() == 3);
    QApplication::processEvents();
    dash->layout()->activate();
    CHECK(CleanerLayoutFits(cleaner_page_l));
    settings_btn->click();
    CHECK(stack->currentIndex() == 4);
    QApplication::processEvents();
  }
  lang_combo->setCurrentIndex(0);
  CHECK(settings_btn->text() == QStringLiteral("SETTINGS"));
  {
    auto* dash_page_w =
        dash->findChild<QWidget*>(QStringLiteral("dashboardPage"));
    CHECK(dash_page_w != nullptr);
    auto* dash_title =
        dash_page_w->findChild<QLabel*>(QStringLiteral("cardTitle"));
    CHECK(dash_title != nullptr);
    CHECK(dash_title->text() == QStringLiteral("SYSTEM ACTIVITY"));
    auto* apps_page_w = dash->findChild<QWidget*>(QStringLiteral("appsPage"));
    CHECK(apps_page_w != nullptr);
    auto* apps_title =
        apps_page_w->findChild<QLabel*>(QStringLiteral("cardTitle"));
    CHECK(apps_title != nullptr);
    CHECK(apps_title->text() == QStringLiteral("INSTALLED PACKAGES"));
    auto* pkg_filter =
        apps_page_w->findChild<QLineEdit*>(QStringLiteral("pkgFilter"));
    CHECK(pkg_filter != nullptr);
    CHECK(pkg_filter->placeholderText() == QStringLiteral("FILTER PACKAGES…"));
    auto* apps_sub = apps_page_w->findChild<QLabel*>(QStringLiteral("cardSub"));
    CHECK(apps_sub != nullptr);
    CHECK(apps_sub->text() == QStringLiteral("NO PACKAGE DATA"));
  }

  // Persistence: picking fr lands in QSettings, picking ar flips the
  // whole app to RTL and retranslates, en restores both. The appearance
  // card title is the settings retranslate sentinel.
  lang_combo->setCurrentIndex(3);  // Français
  CHECK(tauriel::AppSettings().value("language").toString() ==
        QStringLiteral("fr"));
  CHECK(appearance_title->text() == QStringLiteral("APPARENCE"));
  lang_combo->setCurrentIndex(2);  // العربية
  CHECK(QGuiApplication::layoutDirection() == Qt::RightToLeft);
  CHECK(appearance_title->text() == QStringLiteral("المظهر"));
  lang_combo->setCurrentIndex(0);  // English
  CHECK(QGuiApplication::layoutDirection() == Qt::LeftToRight);
  CHECK(appearance_title->text() == QStringLiteral("APPEARANCE"));
  CHECK(tauriel::AppSettings().value("language").toString() ==
        QStringLiteral("en"));

  if (argc > 3) {
    dash->grab().save(QStringLiteral("/tmp/opencode/page-settings.png"));
  }

  // Monitoring rule 1: with Settings visible the timer must route to the
  // default branch (no sampling of either other page). No deterministic
  // observable exists for "the other page refreshed", so this exercises
  // the branch for crashes and state loss; the invariant itself is the
  // explicit switch in Dashboard::Refresh (see Review Focus 5).
  auto* timer = dash->findChild<QTimer*>();
  CHECK(timer != nullptr);
  QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection);
  CHECK(stack->currentIndex() == 4);
  CHECK(lang_combo->count() == 6);
  nav_dash->click();  // back to the dashboard for any later grabs
  CHECK(stack->currentIndex() == 0);
  return 0;
}