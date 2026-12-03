#include "dashboard.hpp"

#include <QLabel>
#include <QProgressBar>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include <vector>

#include "system_info.hpp"

namespace tauriel {

class Dashboard : public QWidget {
public:
  explicit Dashboard(QWidget *parent = nullptr) : QWidget(parent) {
    setWindowTitle("Tauriel");

    auto *layout = new QVBoxLayout(this);
    cpu_bar_ = AddRow(layout, "CPU");
    mem_bar_ = AddRow(layout, "Memory");
    disk_bar_ = AddRow(layout, "Disk");

    auto *timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &Dashboard::Refresh);
    timer->start(1000);
    Refresh();
  }

private:
  QProgressBar *AddRow(QVBoxLayout *layout, const QString &name) {
    layout->addWidget(new QLabel(name));
    auto *bar = new QProgressBar;
    bar->setRange(0, 100);
    layout->addWidget(bar);
    detail_labels_.push_back(new QLabel);
    layout->addWidget(detail_labels_.back());
    return bar;
  }

  void Refresh() {
    const Usage cpu = info_.GetCpuUsage();
    const Usage mem = info_.GetMemoryUsage();
    const Usage disk = info_.GetDiskUsage();

    cpu_bar_->setValue(static_cast<int>(cpu.percent));
    mem_bar_->setValue(static_cast<int>(mem.percent));
    disk_bar_->setValue(static_cast<int>(disk.percent));

    detail_labels_[0]->setText(QString::fromStdString(cpu.detail));
    detail_labels_[1]->setText(QString::fromStdString(mem.detail));
    detail_labels_[2]->setText(QString::fromStdString(disk.detail));
  }

  SystemInfo info_;
  QProgressBar *cpu_bar_ = nullptr;
  QProgressBar *mem_bar_ = nullptr;
  QProgressBar *disk_bar_ = nullptr;
  std::vector<QLabel *> detail_labels_;
};

QWidget *CreateDashboard(QWidget *parent) {
  return new Dashboard(parent);
}

} // namespace tauriel
