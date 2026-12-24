#pragma once
#include <QStyledItemDelegate>

namespace nord::ui {

// Полоса готовности с процентом поверх. Состояние подписано словами в соседнем
// столбце, поэтому цвет здесь только дополняет смысл.
void paintProgress(QPainter *p, const QRect &rect, double fraction, const QString &text, const QColor &fill);

// Полоса частей: закрашены полученные. Рисует участок [first, first + count).
void paintPieces(QPainter *p, const QRect &rect, const QByteArray &pieces, int first, int count);

class TaskDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *p, const QStyleOptionViewItem &o, const QModelIndex &i) const override;
    QSize sizeHint(const QStyleOptionViewItem &o, const QModelIndex &i) const override;
};

// Для таблиц нижней панели: доля хранится в FractionRole.
class FractionDelegate : public QStyledItemDelegate {
public:
    static constexpr int FractionRole = Qt::UserRole + 77;
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *p, const QStyleOptionViewItem &o, const QModelIndex &i) const override;
};

} // namespace nord::ui
