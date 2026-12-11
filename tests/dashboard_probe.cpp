// Offscreen UI probe: builds the dashboard, asserts the Apps section data
// landed in the tables, optionally saves a screenshot. Exit 0 = pass.
#include <sys/wait.h>
#include <unistd.h>

#include <QAbstractButton>
#include <QApplication>
#include <QDialog>
#include <QEvent>
#include <QFile>
#include <QFontDatabase>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QTableWidget>
#include <QThread>
#include <csignal>

#include "chart.hpp"
#include "dashboard.hpp"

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

}  // namespace

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  InstallThemeAndFont(app);
  CHECK(!app.styleSheet().isEmpty());  // theme must be loaded

  QWidget* dash = tauriel::CreateDashboard();
  dash->show();
  app.processEvents();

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

  // Spec: tables render without gridlines.
  CHECK(!pkg->showGrid());
  CHECK(!proc->showGrid());

  CHECK(dash->findChildren<QLabel*>(QStringLiteral("statValue")).size() >= 3);
  CHECK(dash->findChild<QLabel*>(QStringLiteral("axis")) != nullptr);

  // Hazard tape strip sits under the header, thin enough never to crowd
  // content at the 800x600 floor.
  auto* stripe = dash->findChild<QWidget*>(QStringLiteral("headerStripe"));
  CHECK(stripe != nullptr);
  CHECK(stripe->isVisible());
  CHECK(stripe->height() <= 8);

  CHECK(dash->minimumSize() == QSize(800, 600));

  auto* stack = dash->findChild<QStackedWidget*>();
  CHECK(stack != nullptr);
  const auto kDashSubs =
      stack->widget(0)->findChildren<QLabel*>(QStringLiteral("cardSub"));
  CHECK(!kDashSubs.isEmpty());
  dash->resize(800, 600);
  QApplication::processEvents();
  QApplication::processEvents();
  for (QLabel* sub : kDashSubs) {
    CHECK(!sub->isVisible());
  }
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
  if (argc > 4) {
    dash->grab().save(QString::fromLocal8Bit(argv[4]));
  }
  // No sibling widgets overlap inside any card at 800x600.
  for (QWidget* card : dash->findChildren<QWidget*>(QStringLiteral("card"))) {
    const auto kids = card->findChildren<QWidget*>();
    for (QWidget* a : kids) {
      for (QWidget* b : kids) {
        if (a == b || a->isAncestorOf(b) || b->isAncestorOf(a) ||
            !a->isVisible() || !b->isVisible()) {
          continue;
        }
        const QRect ra(a->mapToGlobal(QPoint(0, 0)), a->size());
        const QRect rb(b->mapToGlobal(QPoint(0, 0)), b->size());
        CHECK(!ra.intersects(rb));
      }
    }
  }
  dash->resize(1180, 860);
  QApplication::processEvents();
  QApplication::processEvents();
  for (QLabel* sub : kDashSubs) {
    CHECK(sub->isVisible());
  }

  if (argc > 1) {
    dash->grab().save(QString::fromLocal8Bit(argv[1]));
  }

  auto* nav_dash = dash->findChild<QPushButton*>(QStringLiteral("navOn"));
  auto* nav_apps = dash->findChild<QPushButton*>(QStringLiteral("navOff"));
  CHECK(nav_dash != nullptr);
  CHECK(nav_apps != nullptr);
  CHECK(dash->height() == 860);  // ctor default
  // Settled value is 1030 (fresh or after a round trip; the old 870/693
  // readings were mid-transition cache). Guards bloat vs the pre-split
  // 1502; the hard floor (minimumSize 800x600) is what prevents clipping.
  CHECK(dash->minimumSizeHint().height() <=
        1100);                // measured 1030; was 1502 pre-split
  CHECK(!proc->isVisible());  // apps page starts hidden
  CHECK(nav_dash->objectName() == QStringLiteral("navOn"));
  CHECK(nav_apps->objectName() == QStringLiteral("navOff"));

  nav_apps->click();
  app.processEvents();
  CHECK(proc->isVisible() && pkg->isVisible());
  CHECK(nav_apps->objectName() == QStringLiteral("navOn"));
  CHECK(nav_dash->objectName() == QStringLiteral("navOff"));
  // Navigation must not trigger a sample: first frame stays zero.
  for (int r = 0; r < proc->rowCount(); ++r) {
    CHECK(proc->item(r, 2)->text() == QStringLiteral("0.0"));
  }

  nav_apps->click();  // rapid double click must not corrupt state
  app.processEvents();
  CHECK(proc->isVisible());
  CHECK(nav_apps->objectName() == QStringLiteral("navOn"));

  nav_dash->click();
  app.processEvents();
  CHECK(!proc->isVisible());
  CHECK(pkg->rowCount() > 0);  // data survives the round trip

  nav_apps->click();  // end on the apps page
  app.processEvents();
  CHECK(proc->isVisible());
  if (argc > 2) {
    dash->grab().save(QString::fromLocal8Bit(argv[2]));
  }

  const QString kPid0 = proc->item(0, 0)->text();
  proc->cellDoubleClicked(0,
                          0);  // signals are public in Qt6, handler runs inline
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
  QMessageBox* confirm =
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
  app.processEvents();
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
  auto* net_table =
      net_dialog->findChild<QTableWidget*>(QStringLiteral("netDetailTable"));
  CHECK(net_table != nullptr);
  CHECK(net_table->rowCount() == 11);  // spec row list, all present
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
  return 0;
}