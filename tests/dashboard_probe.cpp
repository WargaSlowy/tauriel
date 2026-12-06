// Offscreen UI probe: builds the dashboard, asserts the Apps section data
// landed in the tables, optionally saves a screenshot. Exit 0 = pass.
#include <QApplication>
#include <QFile>
#include <QFontDatabase>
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
  dash->resize(1180, 1520);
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
  return 0;
}
