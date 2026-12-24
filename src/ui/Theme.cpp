#include "ui/Theme.h"

#include <QApplication>
#include <QMenu>
#include <QPainter>
#include <QPolygonF>
#include <QStyleFactory>
#include <QStyleHints>
#include <QStyleOption>

#include <windows.h>
#include <dwmapi.h>

namespace nord::ui {

int px(int v)
{
    static const qreal k = qBound(1.0, QApplication::font().pointSizeF() / 9.0, 3.0);
    return qRound(v * k);
}

static QStyle *createBaseStyle()
{
    // Обычные элементы Windows: те же меню, рамки, флажки и заголовки таблиц.
    if (QStyle *s = QStyleFactory::create(QStringLiteral("windowsvista")))
        return s;
    return QStyleFactory::create(QStringLiteral("Fusion"));
}

Style::Style() : QProxyStyle(createBaseStyle()) {}

void Style::drawPrimitive(PrimitiveElement e, const QStyleOption *o, QPainter *p, const QWidget *w) const
{
    switch (e) {
    case PE_FrameFocusRect:
        // В списках роль рамки фокуса играет выделение строки.
        if (w && w->inherits("QAbstractItemView"))
            return;
        break;
    case PE_PanelStatusBar:
        return;
    case PE_PanelLineEdit:
    case PE_FrameLineEdit:
        // У недоступных полей Windows почти не рисует границ — их не видно вовсе.
        QProxyStyle::drawPrimitive(e, o, p, w);
        if (!(o->state & State_Enabled) && w && !w->inherits("QSpinBox") && !(w->parentWidget() && w->parentWidget()->inherits("QSpinBox")) && !(w->parentWidget() && w->parentWidget()->inherits("QComboBox")))
            drawDisabledFrame(p, o->rect);
        return;
    case PE_IndicatorArrowRight:
        if (w && w->inherits("QMenu")) { // тонкая стрелка вложенного меню
            const bool off = !(o->state & State_Enabled);
            const QPointF c = QRectF(o->rect).center();
            const qreal s = px(3);
            p->save();
            p->setRenderHint(QPainter::Antialiasing);
            p->setPen(QPen(off ? colors::idle : colors::text, qMax(1.0, px(10) / 10.0), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p->drawPolyline(QPolygonF({{c.x() - s / 2, c.y() - s}, {c.x() + s / 2, c.y()}, {c.x() - s / 2, c.y() + s}}));
            p->restore();
            return;
        }
        break;
    case PE_PanelItemViewRow:
    case PE_PanelItemViewItem:
        // Ровное светлое выделение без рамки и без подсветки под курсором.
        if (w && w->inherits("nord::ui::ClassicTree"))
            return; // боковая панель и список разделов рисуют выделение сами
        if (const auto *v = qstyleoption_cast<const QStyleOptionViewItem *>(o); v && (v->state & State_Selected)) {
            p->fillRect(v->rect, colors::selection);
            return;
        } else if (v) {
            if (e == PE_PanelItemViewRow && (v->features & QStyleOptionViewItem::Alternate))
                p->fillRect(v->rect, QColor(0xF6, 0xF7, 0xF9));
            if (e == PE_PanelItemViewItem && v->backgroundBrush.style() != Qt::NoBrush)
                p->fillRect(v->rect, v->backgroundBrush);
            return;
        }
        break;
    default: break;
    }
    QProxyStyle::drawPrimitive(e, o, p, w);
}

void Style::drawControl(ControlElement e, const QStyleOption *o, QPainter *p, const QWidget *w) const
{
    if (e == CE_ToolBar) { // без полосы и градиента, как у обычной панели инструментов
        p->fillRect(o->rect, o->palette.window());
        return;
    }
    if (e == CE_Splitter) {
        p->fillRect(o->rect, o->palette.window());
        return;
    }
    if (e == CE_MenuItem) {
        const auto *mi = qstyleoption_cast<const QStyleOptionMenuItem *>(o);
        if (mi && mi->menuItemType == QStyleOptionMenuItem::Separator && mi->text.isEmpty()) {
            p->fillRect(mi->rect, colors::panel);
            const int y = mi->rect.center().y();
            p->fillRect(QRect(mi->rect.left() + px(5), y, mi->rect.width() - 2 * px(5), 1), QColor(0xD7, 0xD7, 0xD7));
            return;
        }
    }
    QProxyStyle::drawControl(e, o, p, w);
}

void Style::drawDisabledFrame(QPainter *p, const QRect &r) const
{
    p->save();
    p->setPen(QColor(0xD8, 0xD8, 0xD8));
    p->setBrush(Qt::NoBrush);
    p->drawRect(r.adjusted(0, 0, -1, -1));
    p->restore();
}

void Style::drawComplexControl(ComplexControl c, const QStyleOptionComplex *o, QPainter *p, const QWidget *w) const
{
    QProxyStyle::drawComplexControl(c, o, p, w);
    if (c == CC_SpinBox && !(o->state & State_Enabled))
        drawDisabledFrame(p, o->rect);
}

int Style::pixelMetric(PixelMetric m, const QStyleOption *o, const QWidget *w) const
{
    switch (m) {
    case PM_SmallIconSize: return px(16);
    case PM_ToolBarIconSize: return px(18);
    case PM_SplitterWidth: return 5;
    case PM_ToolBarItemSpacing: return 1;
    case PM_LayoutHorizontalSpacing: return px(5);
    case PM_TabBarTabHSpace: return px(16);
    case PM_TabBarTabVSpace: return px(7);
    default: return QProxyStyle::pixelMetric(m, o, w);
    }
}

// Между подписью и полем в строке Windows не оставляет ничего — задаём расстояние сами.
int Style::layoutSpacing(QSizePolicy::ControlType a, QSizePolicy::ControlType b, Qt::Orientation o, const QStyleOption *opt, const QWidget *w) const
{
    const int gap = QProxyStyle::layoutSpacing(a, b, o, opt, w);
    return o == Qt::Horizontal ? qMax(gap, px(5)) : gap;
}

int Style::styleHint(StyleHint h, const QStyleOption *o, const QWidget *w, QStyleHintReturn *r) const
{
    switch (h) {
    case SH_ItemView_ShowDecorationSelected: return 1;
    case SH_ToolTip_WakeUpDelay: return 450;
    case SH_TabBar_ElideMode: return Qt::ElideNone;
    default: return QProxyStyle::styleHint(h, o, w, r);
    }
}

QSize Style::sizeFromContents(ContentsType t, const QStyleOption *o, const QSize &s, const QWidget *w) const
{
    QSize size = QProxyStyle::sizeFromContents(t, o, s, w);
    switch (t) {
    case CT_ItemViewItem:
        size.setHeight(qMax(size.height(), o->fontMetrics.height() + 4));
        break;
    case CT_MenuItem:
        if (const auto *mi = qstyleoption_cast<const QStyleOptionMenuItem *>(o); mi && mi->menuItemType != QStyleOptionMenuItem::Separator)
            size.setHeight(qMax(size.height(), o->fontMetrics.height() + px(7)));
        break;
    case CT_PushButton: // текст не должен упираться в края кнопки
        size = {qMax(size.width() + px(10), px(78)), qMax(size.height(), o->fontMetrics.height() + px(10))};
        break;
    case CT_HeaderSection:
        size.setHeight(qMax(size.height(), o->fontMetrics.height() + px(7)));
        break;
    default: break;
    }
    return size;
}

void Style::polish(QWidget *w)
{
    QProxyStyle::polish(w);
    if (qobject_cast<QMenu *>(w))
        w->installEventFilter(this);
}

// Скруглённые углы и тень всплывающих меню рисует сама Windows 11.
bool Style::eventFilter(QObject *o, QEvent *e)
{
    if (e->type() == QEvent::Show) {
        if (auto *menu = qobject_cast<QMenu *>(o)) {
            const DWORD rounded = 3; // DWMWCP_ROUNDSMALL
            DwmSetWindowAttribute(reinterpret_cast<HWND>(menu->winId()), 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &rounded, sizeof rounded);
        }
    }
    return QProxyStyle::eventFilter(o, e);
}

void applyTheme(QApplication &app)
{
    app.styleHints()->setColorScheme(Qt::ColorScheme::Light);
    QApplication::setAttribute(Qt::AA_DontShowIconsInMenus);
    app.setStyle(new Style);
}

} // namespace nord::ui
