#include <QApplication>
#include <QFile>
#include <QWidget>

#include "dashboard.hpp"

int main(int argc, char* argv[]) {
  QApplication app(argc, argv);

  QFile theme(QStringLiteral(":/theme.qss"));
  if (theme.open(QIODevice::ReadOnly | QIODevice::Text)) {
    app.setStyleSheet(QString::fromUtf8(theme.readAll()));
  }

  QWidget* dashboard = tauriel::CreateDashboard();
  dashboard->show();
  return QApplication::exec();
}
