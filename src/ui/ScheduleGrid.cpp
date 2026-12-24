#include "ui/ScheduleGrid.h"

#include <QGridLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>

#include "core/Settings.h"
#include "ui/Theme.h"

namespace nord::ui {

namespace {
const char *const kDays[] = {"Пн", "Вт", "Ср", "Чт", "Пт", "Сб", "Вс"};
constexpr int kModes = 4;
} // namespace

ScheduleGrid::ScheduleGrid(QWidget *parent) : QWidget(parent), m_value(7 * 24, QLatin1Char('0'))
{
    setObjectName(QStringLiteral("scheduleGrid"));
    setAccessibleName(QStringLiteral("Расписание на неделю"));
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

QColor ScheduleGrid::modeColor(int mode)
{
    switch (mode) {
    case Settings::PlanFull: return {0x38, 0x38, 0x38};
    case Settings::PlanLimited: return {0x9E, 0x9E, 0x9E};
    case Settings::PlanSeedOnly: return {0xD6, 0xD6, 0xD6};
    default: return Qt::white;
    }
}

QString ScheduleGrid::modeName(int mode)
{
    switch (mode) {
    case Settings::PlanFull: return QStringLiteral("Полный");
    case Settings::PlanLimited: return QStringLiteral("Ограничение");
    case Settings::PlanSeedOnly: return QStringLiteral("Только раздача");
    default: return QStringLiteral("Стоп");
    }
}

void ScheduleGrid::setValue(const QString &v)
{
    if (v.size() != 7 * 24 || v == m_value)
        return;
    m_value = v;
    update();
}

QSize ScheduleGrid::sizeHint() const { return {px(420), fontMetrics().height() + 7 * px(19) + 2}; }
QSize ScheduleGrid::minimumSizeHint() const { return {px(300), sizeHint().height()}; }

QRect ScheduleGrid::field() const
{
    const int left = fontMetrics().horizontalAdvance(QStringLiteral("Пн")) + px(8), top = fontMetrics().height();
    const int side = (width() - left - 1) / 24;
    return {left, top, side * 24, (height() - top - 1) / 7 * 7};
}

QRect ScheduleGrid::cell(int day, int hour) const
{
    const QRect f = field();
    const int w = f.width() / 24, h = f.height() / 7;
    return {f.left() + hour * w, f.top() + day * h, w, h};
}

int ScheduleGrid::at(const QPoint &p) const
{
    const QRect f = field();
    if (!f.contains(p))
        return -1;
    return (p.y() - f.top()) / (f.height() / 7) * 24 + (p.x() - f.left()) / (f.width() / 24);
}

void ScheduleGrid::put(int index, int mode)
{
    const QChar c = QChar(ushort('0' + mode));
    if (index < 0 || m_value.at(index) == c)
        return;
    m_value[index] = c;
    update();
    emit changed();
}

void ScheduleGrid::announce(int index)
{
    if (index < 0) {
        emit hovered({});
        return;
    }
    const int hour = index % 24;
    emit hovered(QStringLiteral("%1, %2:00–%3:00 — %4")
                     .arg(QString::fromUtf8(kDays[index / 24]))
                     .arg(hour).arg(hour + 1)
                     .arg(modeName(m_value.at(index).digitValue()).toLower()));
}

void ScheduleGrid::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton)
        return;
    const QPoint p = e->position().toPoint();
    const int index = at(p);
    if (index >= 0) {
        m_current = index;
        m_brush = (m_value.at(index).digitValue() + 1) % kModes;
        put(index, m_brush);
        announce(index);
        return;
    }
    const QRect f = field();
    if (p.x() < f.left() && p.y() >= f.top() && p.y() < f.bottom()) { // название дня
        const int day = qBound(0, (p.y() - f.top()) / (f.height() / 7), 6);
        const int mode = (m_value.at(day * 24).digitValue() + 1) % kModes;
        for (int h = 0; h < 24; ++h)
            put(day * 24 + h, mode);
    }
}

void ScheduleGrid::mouseMoveEvent(QMouseEvent *e)
{
    const int index = at(e->position().toPoint());
    if (e->buttons() & Qt::LeftButton)
        put(index, m_brush);
    announce(index);
}

void ScheduleGrid::leaveEvent(QEvent *) { announce(-1); }

void ScheduleGrid::keyPressEvent(QKeyEvent *e)
{
    int day = m_current / 24, hour = m_current % 24;
    switch (e->key()) {
    case Qt::Key_Left: hour = qMax(0, hour - 1); break;
    case Qt::Key_Right: hour = qMin(23, hour + 1); break;
    case Qt::Key_Up: day = qMax(0, day - 1); break;
    case Qt::Key_Down: day = qMin(6, day + 1); break;
    case Qt::Key_Space: put(m_current, (m_value.at(m_current).digitValue() + 1) % kModes); break;
    default: QWidget::keyPressEvent(e); return;
    }
    m_current = day * 24 + hour;
    announce(m_current);
    update();
}

void ScheduleGrid::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setOpacity(isEnabled() ? 1.0 : 0.45);
    const QRect f = field();
    const QFontMetrics fm = fontMetrics();
    p.setPen(colors::textMuted);
    for (int h = 0; h <= 24; h += 6) {
        const QString text = QString::number(h);
        const int x = f.left() + h * f.width() / 24, w = fm.horizontalAdvance(text);
        p.drawText(qBound(0, x - w / 2, width() - w), fm.ascent(), text);
    }
    for (int d = 0; d < 7; ++d) {
        const QRect first = cell(d, 0);
        p.setPen(colors::textMuted);
        p.drawText(QRect(0, first.top(), f.left() - px(6), first.height()), Qt::AlignRight | Qt::AlignVCenter, QString::fromUtf8(kDays[d]));
        for (int h = 0; h < 24; ++h) {
            p.setPen(QColor(0x10, 0x10, 0x10));
            p.setBrush(modeColor(m_value.at(d * 24 + h).digitValue()));
            p.drawRect(cell(d, h));
        }
    }
    if (hasFocus()) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(colors::accent, 2));
        p.drawRect(cell(m_current / 24, m_current % 24).adjusted(1, 1, 0, 0));
    }
}

ScheduleLegend::ScheduleLegend(QWidget *parent) : QWidget(parent)
{
    auto *grid = new QGridLayout(this);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(px(6));
    grid->setVerticalSpacing(px(4));
    const int order[] = {Settings::PlanFull, Settings::PlanStop, Settings::PlanLimited, Settings::PlanSeedOnly};
    for (int i = 0; i < 4; ++i) {
        QPixmap box(px(16), px(16));
        box.fill(QColor(0x10, 0x10, 0x10));
        QPainter p(&box);
        p.fillRect(box.rect().adjusted(1, 1, -1, -1), ScheduleGrid::modeColor(order[i]));
        p.end();
        auto *mark = new QLabel;
        mark->setPixmap(box);
        grid->addWidget(mark, i / 2, i % 2 * 2);
        grid->addWidget(new QLabel(ScheduleGrid::modeName(order[i])), i / 2, i % 2 * 2 + 1);
    }
    grid->setColumnMinimumWidth(1, px(100));
}

} // namespace nord::ui
