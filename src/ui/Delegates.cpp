#include "ui/Delegates.h"

#include <QApplication>
#include <QPainter>

#include <algorithm>

#include "ui/Icons.h"
#include "ui/TaskModel.h"
#include "ui/Theme.h"

namespace nord::ui {

// На цветной части текст белый с мягкой тенью, на серой — тёмный: так он читается везде.
void paintProgress(QPainter *p, const QRect &rect, double f, const QString &text, const QColor &fill)
{
    p->save();
    p->fillRect(rect, colors::track);
    f = qBound(0.0, f, 1.0);
    QRectF done = rect;
    done.setWidth(f > 0 ? qMax(1.0, rect.width() * f) : 0);
    p->fillRect(done, fill);
    const QRect inner = rect.adjusted(3, 0, -3, 0);
    const QString shown = p->fontMetrics().elidedText(text, Qt::ElideRight, inner.width());
    constexpr int flags = Qt::AlignCenter | Qt::TextSingleLine;
    if (f < 1.0) {
        p->setClipRect(QRectF(done.right(), rect.top(), rect.right() + 1 - done.right(), rect.height()));
        p->setPen(QColor(0x50, 0x50, 0x50));
        p->drawText(inner, flags, shown);
    }
    if (f > 0) {
        p->setClipRect(done);
        QColor shade = fill.darker(210);
        shade.setAlpha(115);
        p->setPen(shade);
        for (const QPoint &d : {QPoint(0, 1), QPoint(1, 1), QPoint(1, 0)})
            p->drawText(inner.translated(d), flags, shown);
        p->setPen(Qt::white);
        p->drawText(inner, flags, shown);
    }
    p->restore();
}

void paintPieces(QPainter *p, const QRect &rect, const QByteArray &pieces, int first, int count)
{
    p->fillRect(rect, colors::pieceEmpty);
    if (count <= 0 || first < 0 || first + count > pieces.size() || rect.width() <= 0)
        return;
    // Считаем в физических пикселях: при дробном масштабе полоса остаётся чёткой.
    const qreal dpr = p->device()->devicePixelRatioF();
    const int w = qMax(1, int(rect.width() * dpr));
    QImage img(w, 1, QImage::Format_RGB32);
    const QColor empty = colors::pieceEmpty, full = colors::upBar;
    for (int x = 0; x < w; ++x) {
        const int a = first + int(qint64(x) * count / w);
        const int b = std::max(a + 1, first + int(qint64(x + 1) * count / w));
        int have = 0;
        for (int i = a; i < b; ++i)
            have += pieces.at(i) == PieceHave;
        const double v = double(have) / (b - a);
        img.setPixelColor(x, 0, QColor(int(empty.red() + (full.red() - empty.red()) * v), int(empty.green() + (full.green() - empty.green()) * v),
                                       int(empty.blue() + (full.blue() - empty.blue()) * v)));
    }
    p->drawImage(rect, img);
}

static void paintBackground(QPainter *p, QStyleOptionViewItem o, const QModelIndex &)
{
    o.text.clear();
    o.icon = QIcon();
    o.features &= ~QStyleOptionViewItem::HasDecoration;
    const QWidget *w = o.widget;
    (w ? w->style() : QApplication::style())->drawControl(QStyle::CE_ItemViewItem, &o, p, w);
}

static QColor barColor(const TaskInfo &t)
{
    if (t.error != ErrorKind::None)
        return colors::errorBar;
    if (t.state == TaskState::Checking)
        return colors::downBar;
    if (t.complete)
        return t.mode == RunMode::Paused ? colors::pausedBar : colors::upBar;
    return t.mode == RunMode::Running ? colors::downBar : colors::pausedBar;
}

void TaskDelegate::paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &i) const
{
    const auto *filter = qobject_cast<const QSortFilterProxyModel *>(i.model());
    if ((i.column() != ColState && i.column() != ColProgress && i.column() != ColWatch) || !filter) {
        QStyledItemDelegate::paint(p, option, i);
        return;
    }
    QStyleOptionViewItem o = option;
    initStyleOption(&o, i);
    paintBackground(p, o, i);
    const TaskInfo &t = static_cast<const TaskModel *>(filter->sourceModel())->at(filter->mapToSource(i).row());
    if (i.column() == ColWatch) {
        if (t.meta->hasMedia) {
            const double side = std::min<double>(px(14), o.rect.height() - 4);
            QRectF r(0, 0, side, side);
            r.moveCenter(QRectF(o.rect).center());
            paintGlyph(p, r, Glyph::Play, t.online ? colors::brand : colors::idle, colors::brand);
        }
        return;
    }
    const double shown = t.complete && t.state != TaskState::Checking ? 1.0 : t.progress;
    paintProgress(p, o.rect.adjusted(1, 1, -1, -1), shown, i.data().toString(), barColor(t));
}

QSize TaskDelegate::sizeHint(const QStyleOptionViewItem &o, const QModelIndex &i) const
{
    QSize s = QStyledItemDelegate::sizeHint(o, i);
    s.setHeight(o.fontMetrics.height() + 7);
    return s;
}

void FractionDelegate::paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &i) const
{
    const QVariant f = i.data(FractionRole);
    if (!f.isValid()) {
        QStyledItemDelegate::paint(p, option, i);
        return;
    }
    QStyleOptionViewItem o = option;
    initStyleOption(&o, i);
    paintBackground(p, o, i);
    paintProgress(p, o.rect.adjusted(1, 1, -1, -1), f.toDouble(), i.data().toString(), f.toDouble() >= 1.0 ? colors::upBar : colors::downBar);
}

} // namespace nord::ui
