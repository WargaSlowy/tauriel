#ifndef TAURIEL_CARD_HPP
#define TAURIEL_CARD_HPP

#include <QHBoxLayout>
#include <QLabel>
#include <QString>
#include <QVBoxLayout>
#include <QWidget>

namespace tauriel {

struct Card {
  QWidget* widget = nullptr;
  QVBoxLayout* body = nullptr;
  QLabel* subtitle = nullptr;
};

inline Card MakeCard(const QString& title, const QString& subtitle,
                     QWidget* parent) {
  auto* widget = new QWidget(parent);
  widget->setObjectName("card");

  auto* body = new QVBoxLayout(widget);
  body->setContentsMargins(16, 14, 16, 16);
  body->setSpacing(12);

  auto* header = new QHBoxLayout;
  auto* titles = new QVBoxLayout;
  titles->setSpacing(2);

  auto* title_label = new QLabel(title.toUpper());
  title_label->setObjectName("cardTitle");
  titles->addWidget(title_label);

  auto* sub_label = new QLabel(subtitle.toUpper());
  sub_label->setObjectName("cardSub");
  titles->addWidget(sub_label);

  header->addLayout(titles);
  header->addStretch(1);
  body->addLayout(header);

  return Card{.widget = widget, .body = body, .subtitle = sub_label};
}

}  // namespace tauriel

#endif  // TAURIEL_CARD_HPP