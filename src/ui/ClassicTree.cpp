#include "ui/ClassicTree.h"

#include <QHeaderView>
#include <QPainter>

#include "ui/Theme.h"

namespace nord::ui {

namespace {

class ClassicDelegate : public QStyledItemDelegate {
public:
    ClassicDelegate(ClassicTree::Look look, QObject *parent) : QStyledItemDelegate(parent), m_look(look) {}

    QSize sizeHint(const QStyleOptionViewItem &o, const QModelIndex &i) const override
    {
        QSize s = QStyledItemDelegate::sizeHint(o, i);
        s.setHeight(o.fontMetrics.height() + (m_look == ClassicTree::FullRow ? px(7) : px(2)));
        return s;
    }

    void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &i) const override
    {
        QStyleOptionViewItem o = option;
        initStyleOption(&o, i);
        const bool selected = o.state & QStyle::State_Selected;
        p->save();
        QRect r = o.rect;
        if (selected && m_look == ClassicTree::FullRow)
            p->fillRect(r, colors::accent);
        if (!o.icon.isNull()) {
            const QSize size = o.decorationSize;
            const QRect ir(r.left() + px(2), r.center().y() - size.height() / 2, size.width(), size.height());
            o.icon.paint(p, ir, Qt::AlignCenter, selected && m_look == ClassicTree::FullRow ? QIcon::Selected : QIcon::Normal);
            r.setLeft(ir.right() + px(5));
        } else {
            r.setLeft(r.left() + px(2));
        }
        const QString text = o.fontMetrics.elidedText(o.text, Qt::ElideRight, r.width());
        if (selected && m_look == ClassicTree::TextLines)
            p->fillRect(QRect(r.left() - 2, r.top(), o.fontMetrics.horizontalAdvance(text) + 4, r.height()), colors::accent);
        const bool enabled = o.state & QStyle::State_Enabled;
        p->setPen(selected ? QColor(Qt::white) : (enabled ? colors::text : colors::idle));
        p->setFont(o.font);
        p->drawText(r, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, text);
        p->restore();
    }

private:
    ClassicTree::Look m_look;
};

} // namespace

ClassicTree::ClassicTree(Look look, QWidget *parent) : QTreeWidget(parent), m_look(look)
{
    setHeaderHidden(true);
    setUniformRowHeights(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setItemDelegate(new ClassicDelegate(look, this));
    setIndentation(px(look == FullRow ? 16 : 18));
    header()->setStretchLastSection(true);
    setMouseTracking(false);
}

void ClassicTree::drawBranches(QPainter *p, const QRect &rect, const QModelIndex &index) const
{
    const bool selected = selectionModel()->isSelected(index);
    if (selected && m_look == FullRow)
        p->fillRect(rect, colors::accent);

    const int step = indentation();
    const QRect cell(rect.right() - step + 1, rect.top(), step, rect.height()); // ячейка самого пункта
    const QPoint c = cell.center();

    if (m_look == TextLines) {
        p->setPen(QPen(QColor(0xA0, 0xA0, 0xA0), 1, Qt::DotLine));
        const bool first = !index.parent().isValid() && index.row() == 0;
        const bool last = !index.sibling(index.row() + 1, 0).isValid();
        p->drawLine(c.x(), first ? c.y() : rect.top(), c.x(), last ? c.y() : rect.bottom());
        p->drawLine(c.x(), c.y(), cell.right(), c.y());
    }
    if (model()->hasChildren(index)) {
        const int side = px(9) | 1; // нечётная сторона, чтобы знак стоял точно посередине
        const QRect box(c.x() - side / 2, c.y() - side / 2, side, side);
        p->setPen(QColor(0x91, 0x91, 0x91));
        p->setBrush(Qt::white);
        p->drawRect(box.adjusted(0, 0, -1, -1));
        const int arm = side / 2 - 2;
        p->setPen(QPen(QColor(0x4B, 0x63, 0xA7), qMax(1, px(1))));
        p->drawLine(c.x() - arm, c.y(), c.x() + arm, c.y());
        if (!isExpanded(index))
            p->drawLine(c.x(), c.y() - arm, c.x(), c.y() + arm);
    }
}

} // namespace nord::ui
