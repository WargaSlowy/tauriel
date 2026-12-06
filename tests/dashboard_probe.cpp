// Offscreen UI probe: builds the dashboard, asserts the Apps section data
// landed in the tables, optionally saves a screenshot. Exit 0 = pass.
#include <QApplication>
#include <QFile>
#include <QFontDatabase>
#include <QLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QStackedWidget>
#include <QTableWidget>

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

  if (argc > 1) {
    dash->grab().save(QString::fromLocal8Bit(argv[1]));
  }

  // --- page navigation ---
  auto* nav_dash = dash->findChild<QPushButton*>(QStringLiteral("navOn"));
  auto* nav_apps = dash->findChild<QPushButton*>(QStringLiteral("navOff"));
  CHECK(nav_dash != nullptr);
  CHECK(nav_apps != nullptr);
  CHECK(dash->height() == 860);  // ctor default
  std::fprintf(stderr, "DBG minH=%d\n", dash->minimumSizeHint().height());
  QLayout* dbg_root = dash->layout();
  std::fprintf(stderr, "DBG root layout minH=%d\n",
               dbg_root->minimumSize().height());
  for (int i = 0; i < dbg_root->count(); ++i) {
    QLayoutItem* it = dbg_root->itemAt(i);
    std::fprintf(stderr, "DBG root item %d minH=%d\n", i,
                 it->minimumSize().height());
  }
  auto* dbg_stack = dash->findChild<QStackedWidget*>();
  std::fprintf(stderr, "DBG stack minH=%d\n",
               dbg_stack->minimumSizeHint().height());
  for (int i = 0; i < dbg_stack->count(); ++i) {
    QWidget* page = dbg_stack->widget(i);
    std::fprintf(stderr, "DBG page%d minH=%d\n", i,
                 page->minimumSizeHint().height());
    QLayout* pl = page->layout();
    for (int j = 0; pl && j < pl->count(); ++j) {
      std::fprintf(stderr, "DBG page%d item %d minH=%d\n", i, j,
                   pl->itemAt(j)->minimumSize().height());
    }
  }
  CHECK(dash->minimumSizeHint().height() <= 860);  // dashboard page fits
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
  return 0;
}
