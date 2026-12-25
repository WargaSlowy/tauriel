#include <QApplication>
#include <QFile>
#include <QFontDatabase>
#include <QWidget>

#include "tauriel/ui/dashboard/dashboard.hpp"

namespace {

// Bundled JetBrains Mono, so the UI does not depend on system fonts.
void InstallJetBrainsMono() {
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
  if (regular < 0) {
    return;
  }
  const QStringList kFamilies = QFontDatabase::applicationFontFamilies(regular);
  if (!kFamilies.isEmpty()) {
    QApplication::setFont(QFont(kFamilies.constFirst()));
  }
}

}  // namespace

int main(int argc, char* argv[]) {
  QApplication app(argc, argv);
  InstallJetBrainsMono();

  QFile theme(QStringLiteral(":/theme.qss"));
  if (theme.open(QIODevice::ReadOnly | QIODevice::Text)) {
    app.setStyleSheet(QString::fromUtf8(theme.readAll()));
  }

  QWidget* dashboard = tauriel::CreateDashboard();
  dashboard->show();
  return QApplication::exec();
}
