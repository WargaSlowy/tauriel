// Offscreen UI probe: builds the dashboard, asserts the Apps section data
// landed in the tables, optionally saves a screenshot. Exit 0 = pass.
#include <QApplication>
#include <QLineEdit>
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

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  QWidget* dash = tauriel::CreateDashboard();
  dash->resize(1180, 1180);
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

  if (argc > 1) {
    dash->grab().save(QString::fromLocal8Bit(argv[1]));
  }
  return 0;
}
