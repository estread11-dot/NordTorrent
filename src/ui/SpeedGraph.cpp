#include "ui/SpeedGraph.h"

#include <QDateTime>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <cmath>

#include "core/Format.h"
#include "ui/Theme.h"

namespace nord::ui {

void SpeedHistory::add(const QString &id, int down, int up, qint64 now)
{
    QVector<SpeedSample> &v = m_data[id];
    if (!v.isEmpty() && v.last().time == now) {
        v.last() = {now, down, up};
        return;
    }
    v.push_back({now, down, up});
    int old = 0;
    while (old < v.size() && now - v.at(old).time > kKeepSec)
        ++old;
    if (old > 60) // удаляем пачками, а не каждую секунду
        v.remove(0, old);
}

const QVector<SpeedSample> &SpeedHistory::of(const QString &id) const
{
    static const QVector<SpeedSample> empty;
    const auto it = m_data.constFind(id);
    return it == m_data.constEnd() ? empty : *it;
}

SpeedGraph::SpeedGraph(const SpeedHistory *history, QWidget *parent) : QWidget(parent), m_history(history)
{
    setObjectName(QStringLiteral("speedGraph"));
    setAccessibleName(QStringLiteral("График скорости"));
    setMouseTracking(true);
}

void SpeedGraph::setSource(const QString &id)
{
    if (m_id == id)
        return;
    m_id = id;
    update();
}

void SpeedGraph::setStep(int seconds)
{
    m_step = qMax(1, seconds);
    update();
}

void SpeedGraph::refresh(int downLimit, int upLimit)
{
    m_downLimit = downLimit;
    m_upLimit = upLimit;
    update();
}

void SpeedGraph::mouseMoveEvent(QMouseEvent *e)
{
    m_hoverX = int(e->position().x());
    update();
}

void SpeedGraph::leaveEvent(QEvent *)
{
    m_hoverX = -1;
    update();
}

QRectF SpeedGraph::plotRect() const
{
    const int left = fontMetrics().horizontalAdvance(QStringLiteral("0000 КБ/с")) + px(8);
    return QRectF(rect()).adjusted(left, fontMetrics().height() / 2.0 + 2, -px(6), -(fontMetrics().height() + px(4)));
}

// Верхняя граница оси: 1, 2, 4, 8, 10… в килобайтах или мегабайтах.
static double niceTop(double bytes)
{
    const double unit = bytes >= 1024.0 * 1000 ? 1024.0 * 1024 : 1024.0;
    const double v = std::max(bytes / unit, 4.0);
    const double mag = std::pow(10.0, std::floor(std::log10(v)));
    for (double m : {1.0, 2.0, 4.0, 8.0, 10.0})
        if (v <= m * mag)
            return m * mag * unit;
    return 10 * mag * unit;
}

// Средние значения по шагам. Границы шагов привязаны к часам, а не к «сейчас»:
// иначе уже нарисованная линия подрагивала бы каждую секунду.
QVector<SpeedSample> SpeedGraph::points(qint64 from, qint64 now) const
{
    QVector<SpeedSample> out;
    const QVector<SpeedSample> &all = m_history->of(m_id);
    qint64 bucket = -1, down = 0, up = 0;
    int n = 0;
    const auto flush = [&] {
        if (n > 0)
            out.push_back({std::min(now, (bucket + 1) * m_step), int(down / n), int(up / n)});
        down = up = 0;
        n = 0;
    };
    for (const SpeedSample &s : all) {
        if (s.time < from)
            continue;
        if (s.time / m_step != bucket) {
            flush();
            bucket = s.time / m_step;
        }
        down += s.down;
        up += s.up;
        ++n;
    }
    flush();
    return out;
}

void SpeedGraph::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF plot = plotRect();
    if (plot.width() < 40 || plot.height() < 20)
        return;

    const int window = kPoints * m_step;
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    const qint64 from = now - window;
    const QVector<SpeedSample> all = points(from, now);

    double peak = 0;
    for (const SpeedSample &s : all)
        peak = std::max({peak, double(s.down), double(s.up)});
    const double top = niceTop(peak * 1.05);
    const auto x = [&](qint64 t) { return plot.left() + plot.width() * double(t - from) / double(window); };
    const auto y = [&](double v) { return plot.bottom() - plot.height() * v / top; };

    // Поле графика с пунктирной сеткой и подписи осей
    const QFontMetrics fm = fontMetrics();
    const QRectF frame(std::round(plot.left()) + 0.5, std::round(plot.top()) + 0.5, std::round(plot.width()), std::round(plot.height()));
    p.fillRect(frame, colors::plot);
    const int rows = plot.height() > fm.height() * 6 ? 4 : 2, cols = plot.width() < fm.averageCharWidth() * 90 ? 4 : (window <= 300 ? 8 : 10);
    const QPen dashes(colors::border, 1, Qt::CustomDashLine);
    QPen grid = dashes;
    grid.setDashPattern({3, 3});
    for (int i = 0; i <= rows; ++i) {
        const double v = top * i / rows;
        const qreal yy = std::round(y(v)) + 0.5;
        if (i > 0 && i < rows) {
            p.setPen(grid);
            p.drawLine(QPointF(frame.left(), yy), QPointF(frame.right(), yy));
        }
        p.setPen(colors::textMuted);
        p.drawText(QRectF(0, yy - fm.height() / 2.0, plot.left() - px(4), fm.height()), Qt::AlignRight | Qt::AlignVCenter, fmt::rateOrZero(qint64(v)));
    }
    for (int i = 0; i <= cols; ++i) {
        const qreal xx = std::round(plot.left() + plot.width() * i / cols) + 0.5;
        if (i > 0 && i < cols) {
            p.setPen(grid);
            p.drawLine(QPointF(xx, frame.top()), QPointF(xx, frame.bottom()));
        }
        if (cols > 4 && i % 2)
            continue; // подписи через одну
        const qint64 ago = window - qint64(window) * i / cols;
        const QString text = ago == 0 ? QStringLiteral("сейчас") : QStringLiteral("−") + fmt::duration(ago);
        const qreal w = fm.horizontalAdvance(text) + 4;
        p.setPen(colors::textMuted);
        const qreal left = i == 0 ? plot.left() : qMin(xx - w / 2, width() - w); // первая не должна задеть ось скорости
        p.drawText(QRectF(left, plot.bottom() + 2, w, fm.height()), Qt::AlignCenter, text);
    }
    p.setPen(QPen(colors::border, 1));
    p.setBrush(Qt::NoBrush);
    p.drawRect(frame);

    p.save();
    p.setClipRect(frame.adjusted(0, -1, 1, 1));
    // Пределы скорости — пунктиром того же цвета, что и сама скорость
    for (const auto &[limit, color] : {std::pair{m_upLimit, colors::up}, std::pair{m_downLimit, colors::down}}) {
        if (limit <= 0 || limit > top)
            continue;
        p.setPen(QPen(color, 1, Qt::DashLine));
        const qreal yy = std::round(y(limit)) + 0.5;
        p.drawLine(QPointF(frame.left(), yy), QPointF(frame.right(), yy));
    }
    // Линии. Большой разрыв означает, что измерений не было.
    const auto draw = [&](int SpeedSample::*field, const QColor &c) {
        QPainterPath line;
        qint64 last = -1;
        for (const SpeedSample &s : all) {
            const QPointF pt(x(s.time), y(s.*field));
            last < 0 || s.time - last > 2 * m_step + 2 ? line.moveTo(pt) : line.lineTo(pt);
            last = s.time;
        }
        p.setPen(QPen(c, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(line);
    };
    draw(&SpeedSample::up, colors::up);
    draw(&SpeedSample::down, colors::down);
    p.restore();

    // Легенда с текущими значениями: цвет несёт метка, текст остаётся обычным.
    const QVector<SpeedSample> &raw = m_history->of(m_id);
    const SpeedSample cur = raw.isEmpty() || now - raw.last().time > 3 ? SpeedSample{} : raw.last();
    struct Entry { QColor color; bool dashed; QString text; };
    QVector<Entry> legend;
    legend << Entry{colors::down, false, QStringLiteral("скорость приёма: %1").arg(fmt::rateOrZero(cur.down))}
           << Entry{colors::up, false, QStringLiteral("скорость отдачи: %1").arg(fmt::rateOrZero(cur.up))};
    if (m_downLimit > 0)
        legend << Entry{colors::down, true, QStringLiteral("ограничение скорости приёма: %1").arg(fmt::limitValue(m_downLimit))};
    if (m_upLimit > 0)
        legend << Entry{colors::up, true, QStringLiteral("ограничение скорости отдачи: %1").arg(fmt::limitValue(m_upLimit))};
    qreal widest = 0;
    for (const Entry &e : std::as_const(legend))
        widest = std::max<qreal>(widest, fm.horizontalAdvance(e.text));
    const qreal mark = px(18);
    const QRectF back(frame.left() + px(4), frame.top() + px(4), widest + mark + px(14), legend.size() * fm.height() + px(6));
    const bool roomy = back.height() < frame.height() * 0.6 && back.width() < frame.width() * 0.7;
    if (roomy) {
        p.fillRect(back, QColor(255, 255, 255, 225));
        for (int i = 0; i < legend.size(); ++i) {
            const qreal yy = back.top() + px(3) + i * fm.height();
            p.setPen(QPen(legend.at(i).color, 2, legend.at(i).dashed ? Qt::DashLine : Qt::SolidLine, Qt::FlatCap));
            p.drawLine(QPointF(back.left() + px(4), yy + fm.height() / 2.0), QPointF(back.left() + px(4) + mark, yy + fm.height() / 2.0));
            p.setPen(colors::text);
            p.drawText(QPointF(back.left() + mark + px(9), yy + fm.ascent()), legend.at(i).text);
        }
    }

    if (all.size() < 2) {
        p.setPen(colors::textMuted);
        p.drawText(plot, Qt::AlignCenter, QStringLiteral("График появится через несколько секунд"));
        return;
    }

    // Подсказка под курсором
    if (m_hoverX < plot.left() || m_hoverX > plot.right())
        return;
    const qint64 at = from + qint64(std::round((m_hoverX - plot.left()) / plot.width() * window));
    const SpeedSample *best = nullptr;
    for (const SpeedSample &s : all)
        if (!best || std::abs(s.time - at) < std::abs(best->time - at))
            best = &s;
    if (!best || std::abs(best->time - at) > std::max(3, 2 * m_step))
        return;
    const qreal hx = x(best->time);
    p.setPen(QPen(colors::idle, 1));
    p.drawLine(QPointF(hx, plot.top()), QPointF(hx, plot.bottom()));
    for (const auto &[value, color] : {std::pair{best->up, colors::up}, std::pair{best->down, colors::down}}) {
        p.setPen(QPen(colors::surface, 2));
        p.setBrush(color);
        p.drawEllipse(QPointF(hx, y(value)), 5, 5);
    }
    const QStringList lines = {QDateTime::fromSecsSinceEpoch(best->time).toString(QStringLiteral("HH:mm:ss")),
                               QStringLiteral("Приём: %1").arg(fmt::rateOrZero(best->down)),
                               QStringLiteral("Отдача: %1").arg(fmt::rateOrZero(best->up))};
    qreal w = 0;
    for (const QString &l : lines)
        w = std::max<qreal>(w, fm.horizontalAdvance(l));
    QRectF box(hx + 10, plot.top() + 2, w + 16, lines.size() * fm.height() + 10);
    if (box.right() > plot.right())
        box.moveRight(hx - 10);
    p.setPen(Qt::NoPen);
    p.setBrush(colors::tipBack);
    p.drawRoundedRect(box, 4, 4);
    p.setPen(colors::tipText);
    for (int i = 0; i < lines.size(); ++i)
        p.drawText(QPointF(box.left() + 8, box.top() + 5 + fm.ascent() + i * fm.height()), lines.at(i));
}

} // namespace nord::ui
