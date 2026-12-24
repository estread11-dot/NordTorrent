#pragma once
#include <QStyledItemDelegate>
#include <QTreeWidget>

namespace nord::ui {

// Дерево в классическом виде Windows: квадратики «плюс/минус» и сплошное синее выделение.
class ClassicTree : public QTreeWidget {
    Q_OBJECT
public:
    enum Look {
        FullRow,   // выделяется вся строка — боковая панель
        TextLines, // пунктирные линии, выделяется только текст — разделы настроек
    };
    explicit ClassicTree(Look look, QWidget *parent = nullptr);
    Look look() const { return m_look; }

protected:
    void drawBranches(QPainter *p, const QRect &rect, const QModelIndex &index) const override;

private:
    Look m_look;
};

} // namespace nord::ui
