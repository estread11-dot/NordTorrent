#include "ui/PiecesMap.h"

#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>

#include <algorithm>

#include "core/Format.h"
#include "core/Types.h"
#include "ui/Theme.h"

namespace nord::ui {

namespace {
const QColor kHave = colors::down;
const QColor kActive{0xE0, 0x93, 0x1A};
const QColor kMissing{0xD5, 0xDB, 0xE1};
const QColor kSkipped{0xF1, 0xF3, 0xF5};
} // namespace

PiecesMap::PiecesMap(QWidget *parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("piecesMap"));
    setAccessibleName(QStringLiteral("Карта частей"));
    setMouseTracking(true);
}

void PiecesMap::setData(const QByteArray &pieces, const QVector<int> &avail, double copies, qint64 len)
{
    if (m_pieces == pieces && m_avail == avail && qFuzzyCompare(m_copies + 1, copies + 1))
        return;
    m_pieces = pieces;
    m_avail = avail;
    m_copies = copies;
    m_pieceLength = len;
    update();
}

PiecesMap::Cells PiecesMap::layoutCells() const
{
    Cells l;
    l.area = rect().adjusted(10, fontMetrics().height() + 16, -10, -8);
    const int n = int(m_pieces.size());
    if (n == 0 || l.area.width() < 30 || l.area.height() < 8)
        return l;
    // Самая крупная клетка, при которой помещаются все части. Если не помещаются
    // даже мелкие, соседние части объединяются в одну клетку.
    for (int cell = 16; cell >= 6; --cell) {
        const int cols = l.area.width() / cell, rows = std::max(1, l.area.height() / cell);
        if (cols * rows >= n || cell == 6) {
            l.cell = cell;
            l.cols = cols;
            l.perCell = (n + cols * rows - 1) / (cols * rows);
            return l;
        }
    }
    return l;
}

void PiecesMap::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), colors::surface);
    const QFontMetrics fm = fontMetrics();
    if (m_pieces.isEmpty()) {
        p.setPen(colors::textMuted);
        p.drawText(rect(), Qt::AlignCenter, QStringLiteral("Выберите задачу, чтобы увидеть карту частей"));
        return;
    }
    const int n = int(m_pieces.size());
    const int have = int(std::count(m_pieces.cbegin(), m_pieces.cend(), char(PieceHave)));
    const int active = int(std::count(m_pieces.cbegin(), m_pieces.cend(), char(PieceActive)));
    const int skipped = int(std::count(m_pieces.cbegin(), m_pieces.cend(), char(PieceSkipped)));

    // Подписи с числами: различать состояния можно и без цвета.
    int x = 10;
    const int y = 7;
    const auto legend = [&](const QColor &c, const QString &text, bool outline) {
        const QRect box(x, y + (fm.height() - 10) / 2, 10, 10);
        p.fillRect(box, c);
        if (outline) {
            p.setPen(colors::idle);
            p.drawRect(box.adjusted(0, 0, -1, -1));
        }
        p.setPen(colors::text);
        p.drawText(x + 15, y + fm.ascent(), text);
        x += 15 + fm.horizontalAdvance(text) + 18;
    };
    const QLocale ru(QLocale::Russian);
    legend(kHave, QStringLiteral("Получено: %1 из %2").arg(ru.toString(have), ru.toString(n)), false);
    legend(kActive, QStringLiteral("Загружается: %1").arg(ru.toString(active)), false);
    legend(kMissing, QStringLiteral("Не хватает: %1").arg(ru.toString(n - have - active - skipped)), false);
    if (skipped > 0)
        legend(kSkipped, QStringLiteral("Не выбрано: %1").arg(ru.toString(skipped)), true);
    QString tail = QStringLiteral("Размер части: %1").arg(fmt::bytes(m_pieceLength));
    if (!m_avail.isEmpty() && have < n)
        tail += QStringLiteral(" · копий у участников: %1").arg(ru.toString(m_copies, 'f', 2));
    if (x + fm.horizontalAdvance(tail) < width() - 8) {
        p.setPen(colors::textMuted);
        p.drawText(QRect(x, y, width() - x - 10, fm.height()), Qt::AlignRight | Qt::AlignVCenter, tail);
    }

    const Cells l = layoutCells();
    if (l.cell == 0)
        return;
    for (int i = 0, cellNo = 0; i < n; i += l.perCell, ++cellNo) {
        const int count = std::min(n, i + l.perCell) - i;
        int h = 0, a = 0, s = 0;
        for (int k = i; k < i + count; ++k) {
            h += m_pieces[k] == PieceHave;
            a += m_pieces[k] == PieceActive;
            s += m_pieces[k] == PieceSkipped;
        }
        const QRect r(l.area.left() + (cellNo % l.cols) * l.cell, l.area.top() + (cellNo / l.cols) * l.cell, l.cell - 2, l.cell - 2);
        if (h == count) {
            p.fillRect(r, kHave);
        } else if (s == count) {
            p.fillRect(r, kSkipped);
            p.setPen(kMissing);
            p.drawRect(r.adjusted(0, 0, -1, -1));
        } else {
            p.fillRect(r, a > 0 ? kActive : kMissing);
            if (h > 0 && a == 0) { // в объединённой клетке уже есть часть данных
                const int filled = std::max(1, r.height() * h / count);
                p.fillRect(QRect(r.left(), r.bottom() - filled + 1, r.width(), filled), kHave);
            }
        }
    }
}

void PiecesMap::mouseMoveEvent(QMouseEvent *e)
{
    const Cells l = layoutCells();
    const QPoint pos = e->pos() - l.area.topLeft();
    const bool inside = l.cell > 0 && pos.x() >= 0 && pos.y() >= 0 && pos.x() / l.cell < l.cols;
    const int first = inside ? (pos.y() / l.cell * l.cols + pos.x() / l.cell) * l.perCell : int(m_pieces.size());
    if (first >= m_pieces.size()) {
        QToolTip::hideText();
        return;
    }
    const int last = std::min(int(m_pieces.size()), first + l.perCell) - 1;
    QString text;
    if (first == last) {
        static const char *names[] = {"не хватает", "получена и проверена", "загружается", "не выбрана"};
        text = QStringLiteral("Часть %1: %2").arg(first + 1).arg(QString::fromUtf8(names[int(m_pieces[first])]));
        if (first < m_avail.size())
            text += QStringLiteral("\nЕсть у участников: %1").arg(m_avail.at(first));
    } else {
        const auto b = m_pieces.cbegin() + first;
        text = QStringLiteral("Части %1–%2: получено %3 из %4")
                   .arg(first + 1).arg(last + 1).arg(std::count(b, b + (last - first + 1), char(PieceHave))).arg(last - first + 1);
    }
    QToolTip::showText(e->globalPosition().toPoint(), text, this);
}

} // namespace nord::ui
