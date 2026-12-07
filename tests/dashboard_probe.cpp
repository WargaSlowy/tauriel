// Offscreen UI probe: builds the dashboard, asserts the Apps section data
// landed in the tables, optionally saves a screenshot. Exit 0 = pass.
#include <QAbstractButton>
#include <QApplication>
#include <QDialog>
#include <QEvent>
#include <QFile>
#include <QFontDatabase>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QTableWidget>
#include <QThread>
#include <csignal>
#include <sys/wait.h>
#include <unistd.h>

#include "dashboard.hpp"

#define CHECK(cond)                                        \
  do {                                                     \
    if (!(cond)) {                                         \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__,   \
                   __LINE__, #cond);                       \
      return 1;                                            \
    }                                                      \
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
      app.setFont(QFont(kFamilies.constFirst()));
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

  // The dashboard page must exist with its stat labels after the split.
  CHECK(dash->findChildren<QLabel*>(QStringLiteral("statValue")).size() >= 3);
  CHECK(dash->findChild<QLabel*>(QStringLiteral("axis")) != nullptr);

  if (argc > 1) {
    dash->grab().save(QString::fromLocal8Bit(argv[1]));
  }

  // --- page navigation ---
  auto* nav_dash = dash->findChild<QPushButton*>(QStringLiteral("navOn"));
  auto* nav_apps = dash->findChild<QPushButton*>(QStringLiteral("navOff"));
  CHECK(nav_dash != nullptr);
  CHECK(nav_apps != nullptr);
  CHECK(dash->height() == 860);  // ctor default
  CHECK(dash->minimumSizeHint().height() <= 900);  // measured 870 (chart minimums); was 1502 pre-split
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

  // --- process detail dialog ---
  const QString kPid0 = proc->item(0, 0)->text();
  proc->cellDoubleClicked(0, 0);  // signals are public in Qt6, handler runs inline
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

  // --- kill flow: fork our own burner, watchdog bounds it to 30 s ---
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
  for (int i = 0; i < 300 && victim_row < 0; ++i) {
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
  auto* status =
      dialog->findChild<QLabel*>(QStringLiteral("procDetailStatus"));
  CHECK(status != nullptr);
  CHECK(status->text().isEmpty());
  detail_table =
      dialog->findChild<QTableWidget*>(QStringLiteral("procDetailTable"));
  CHECK(detail_table != nullptr);
  CHECK(detail_table->horizontalScrollBarPolicy() ==
        Qt::ScrollBarAlwaysOff);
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
    confirm->grab().save(
        QStringLiteral("/tmp/opencode/page-proc-confirm.png"));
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
  return 0;
}