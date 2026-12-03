#include <QApplication>
#include <QWidget>

#include "dashboard.hpp"

int main(int argc, char *argv[]) {
  QApplication app(argc, argv);
  QWidget *dashboard = tauriel::CreateDashboard();
  dashboard->show();
  return app.exec();
}
