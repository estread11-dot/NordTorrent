#include "ui/Icons.h"

#include <QBuffer>
#include <QDataStream>
#include <QFile>
#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>

#include "ui/Theme.h"

namespace nord::ui {

namespace {

QPen stroke(const QColor &c, qreal w = 2.0) { return QPen(c, w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin); }

void arrow(QPainter *p, qreal x, qreal y1, qreal y2, qreal head)
{
    p->drawLine(QPointF(x, y1), QPointF(x, y2));
    const qreal d = y2 > y1 ? -head : head;
    p->drawPolyline(QPolygonF({{x - head, y2 + d}, {x, y2}, {x + head, y2 + d}}));
}

void plus(QPainter *p, QPointF c, qreal r)
{
    p->drawLine(c - QPointF(r, 0), c + QPointF(r, 0));
    p->drawLine(c - QPointF(0, r), c + QPointF(0, r));
}

void folder(QPainter *p, const QColor &c)
{
    QPainterPath path;
    path.moveTo(3, 18.5);
    path.lineTo(3, 5.5);
    path.lineTo(9, 5.5);
    path.lineTo(11.5, 8);
    path.lineTo(21, 8);
    path.lineTo(21, 18.5);
    path.closeSubpath();
    p->setPen(stroke(c, 1.8));
    p->drawPath(path);
}

} // namespace

// Всё рисуется в квадрате 24×24.
void paintGlyph(QPainter *p, const QRectF &rect, Glyph glyph, const QColor &c, const QColor &a)
{
    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    p->translate(rect.topLeft());
    p->scale(rect.width() / 24.0, rect.height() / 24.0);
    p->setBrush(Qt::NoBrush);
    p->setPen(stroke(c));

    switch (glyph) {
    case Glyph::AddFile: // крупный плюс
        p->setPen(QPen(c, 4.2, Qt::SolidLine, Qt::FlatCap));
        plus(p, {12, 12}, 8.5);
        break;
    case Glyph::AddMagnet: // звенья ссылки
        p->save();
        p->translate(12, 12);
        p->rotate(-45);
        p->setPen(QPen(c, 2.3, Qt::SolidLine, Qt::RoundCap));
        // Два звена с разрывом там, где одно проходит под другим.
        p->drawArc(QRectF(-11, -3.9, 7.8, 7.8), 90 * 16, 180 * 16);
        p->drawLine(QPointF(-7.1, -3.9), QPointF(-1.5, -3.9));
        p->drawLine(QPointF(-7.1, 3.9), QPointF(-1.5, 3.9));
        p->drawArc(QRectF(3.2, -3.9, 7.8, 7.8), -90 * 16, 180 * 16);
        p->drawLine(QPointF(7.1, -3.9), QPointF(1.5, -3.9));
        p->drawLine(QPointF(7.1, 3.9), QPointF(1.5, 3.9));
        p->drawLine(QPointF(-4.2, 0), QPointF(4.2, 0));
        p->restore();
        break;
    case Glyph::Create: { // тёмный лист со стрелкой наружу: своя раздача
        QPainterPath page;
        page.moveTo(4.5, 2.5);
        page.lineTo(14, 2.5);
        page.lineTo(19.5, 8);
        page.lineTo(19.5, 21.5);
        page.lineTo(4.5, 21.5);
        page.closeSubpath();
        QPainterPath fold;
        fold.addPolygon(QPolygonF({{13.6, 3.6}, {18.4, 8.4}, {13.6, 8.4}}));
        fold.closeSubpath();
        QPainterPath arrowUp;
        arrowUp.addPolygon(QPolygonF({{12, 10.6}, {16, 14.8}, {13.4, 14.8}, {13.4, 18.8}, {10.6, 18.8}, {10.6, 14.8}, {8, 14.8}}));
        arrowUp.closeSubpath();
        p->fillPath(page.subtracted(fold).subtracted(arrowUp), c);
        break;
    }
    case Glyph::Remove:
    case Glyph::Trash: {
        QPainterPath lid;
        lid.addRoundedRect(QRectF(3.5, 4.4, 17, 2.6), 0.8, 0.8);
        lid.addRect(QRectF(9, 2.4, 6, 2));
        QPainterPath can;
        can.addPolygon(QPolygonF({{5, 8.4}, {19, 8.4}, {18, 21.6}, {6, 21.6}}));
        can.closeSubpath();
        QPainterPath slits;
        for (qreal x : {8.7, 11.3, 13.9})
            slits.addRect(QRectF(x, 10.8, 1.4, 8.2));
        p->fillPath(lid, c);
        p->fillPath(can.subtracted(slits), c);
        break;
    }
    case Glyph::Start: // стрелка к черте: начать
    case Glyph::ForceStart:
        p->setPen(QPen(c, 2.6, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin));
        p->drawLine(QPointF(12, 2.5), QPointF(12, 15));
        p->drawPolyline(QPolygonF({{6, 9.8}, {12, 15.8}, {18, 9.8}}));
        p->drawLine(QPointF(4, 20.6), QPointF(20, 20.6));
        break;
    case Glyph::Pause:
        p->setPen(Qt::NoPen);
        p->setBrush(c);
        p->drawRoundedRect(QRectF(6, 4.5, 4.4, 15), 1.2, 1.2);
        p->drawRoundedRect(QRectF(13.6, 4.5, 4.4, 15), 1.2, 1.2);
        break;
    case Glyph::Stop:
        p->setPen(Qt::NoPen);
        p->setBrush(c);
        p->drawRect(QRectF(4, 4, 16, 16));
        break;
    case Glyph::Up:
        p->setPen(QPen(c, 3, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin));
        p->drawPolyline(QPolygonF({{4.5, 15.8}, {12, 8.3}, {19.5, 15.8}}));
        break;
    case Glyph::Down:
        p->setPen(QPen(c, 3, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin));
        p->drawPolyline(QPolygonF({{4.5, 8.2}, {12, 15.7}, {19.5, 8.2}}));
        break;
    case Glyph::Top:
        p->drawLine(QPointF(5, 3.5), QPointF(19, 3.5));
        arrow(p, 12, 21, 7.5, 5);
        break;
    case Glyph::Bottom:
        p->drawLine(QPointF(5, 20.5), QPointF(19, 20.5));
        arrow(p, 12, 3, 16.5, 5);
        break;
    case Glyph::Settings: // три ползунка
        p->setPen(stroke(c, 1.9));
        for (const auto &[y, x] : {std::pair{5.5, 15.5}, std::pair{12.0, 8.0}, std::pair{18.5, 14.0}}) {
            p->setPen(stroke(c, 1.9));
            p->setBrush(Qt::NoBrush);
            p->drawLine(QPointF(3, y), QPointF(x - 3, y));
            p->drawLine(QPointF(x + 3, y), QPointF(21, y));
            p->drawEllipse(QPointF(x, y), 2.5, 2.5);
        }
        break;
    case Glyph::Search:
        p->drawEllipse(QPointF(10.5, 10.5), 6.5, 6.5);
        p->drawLine(QPointF(15.5, 15.5), QPointF(20.5, 20.5));
        break;
    case Glyph::All:
        for (qreal y : {6.0, 12.0, 18.0}) {
            p->setPen(stroke(c, 2));
            p->drawLine(QPointF(9, y), QPointF(20.5, y));
            p->setPen(stroke(a, 3));
            p->drawPoint(QPointF(4.5, y));
        }
        break;
    case Glyph::Downloading: p->setPen(stroke(a, 2.6)); arrow(p, 12, 4, 19.5, 6); break;
    case Glyph::Seeding: p->setPen(stroke(a, 2.6)); arrow(p, 12, 20, 4.5, 6); break;
    case Glyph::Completed:
        p->setPen(stroke(a, 2.6));
        p->drawPolyline(QPolygonF({{4.5, 12.5}, {10, 18}, {20, 6.5}}));
        break;
    case Glyph::Active:
    case Glyph::Inactive: { // два круговых хода; у неактивных — бледные и со знаком запрета
        const bool off = glyph == Glyph::Inactive;
        const QColor ring = off ? QColor(0xD2, 0xD4, 0xD5) : c;
        p->setPen(stroke(ring, 2.2));
        p->drawArc(QRectF(4, 4, 16, 16), 20 * 16, 140 * 16);
        p->drawArc(QRectF(4, 4, 16, 16), 200 * 16, 140 * 16);
        p->drawPolyline(QPolygonF({{4.2, 3.6}, {4.6, 9.2}, {10, 8.6}}));
        p->drawPolyline(QPolygonF({{19.8, 20.4}, {19.4, 14.8}, {14, 15.4}}));
        if (off) {
            p->setPen(stroke(colors::error, 2));
            p->setBrush(Qt::white);
            p->drawEllipse(QPointF(17, 17), 4.6, 4.6);
            p->drawLine(QPointF(13.9, 13.9), QPointF(20.1, 20.1));
        }
        break;
    }
    case Glyph::Torrents: { // вверх и вниз — все торренты
        const bool plain = c == QColor(Qt::white);
        p->setPen(stroke(plain ? c : colors::up, 2.6));
        arrow(p, 7.5, 14.5, 3.5, 4);
        p->setPen(stroke(plain ? c : colors::down, 2.6));
        arrow(p, 16.5, 9.5, 20.5, 4);
        break;
    }
    case Glyph::Error:
        p->setPen(stroke(a, 2));
        p->drawPolygon(QPolygonF({{12, 3.5}, {21.5, 20}, {2.5, 20}}));
        p->drawLine(QPointF(12, 9.5), QPointF(12, 14));
        p->setPen(stroke(a, 2.6));
        p->drawPoint(QPointF(12, 17));
        break;
    case Glyph::Label: {
        QPainterPath tag;
        tag.addPolygon(QPolygonF({{3.5, 3.5}, {12, 3.5}, {21, 12.5}, {12.5, 21}, {3.5, 12}}));
        tag.closeSubpath();
        QPainterPath hole;
        hole.addEllipse(QPointF(8, 8), 1.9, 1.9);
        p->setPen(stroke(c, 1.4));
        p->drawPolygon(QPolygonF({{3.5, 3.5}, {12, 3.5}, {21, 12.5}, {12.5, 21}, {3.5, 12}}));
        p->fillPath(tag.subtracted(hole), c);
        break;
    }
    case Glyph::Folder: folder(p, c); break;
    case Glyph::File: {
        QPainterPath path;
        path.moveTo(13.5, 3);
        path.lineTo(5.5, 3);
        path.lineTo(5.5, 21);
        path.lineTo(18.5, 21);
        path.lineTo(18.5, 8);
        path.closeSubpath();
        path.moveTo(13.5, 3);
        path.lineTo(13.5, 8);
        path.lineTo(18.5, 8);
        p->setPen(stroke(c, 1.7));
        p->drawPath(path);
        break;
    }
    case Glyph::Link: {
        p->setPen(stroke(c, 2));
        p->save();
        p->translate(12, 12);
        p->rotate(-45);
        p->drawRoundedRect(QRectF(-11, -3.4, 11.5, 6.8), 3.4, 3.4);
        p->drawRoundedRect(QRectF(-0.5, -3.4, 11.5, 6.8), 3.4, 3.4);
        p->restore();
        break;
    }
    case Glyph::Tracker:
        p->setPen(stroke(c, 1.8));
        p->drawArc(QRectF(2.5, 2.5, 19, 19), 125 * 16, 110 * 16);
        p->drawArc(QRectF(2.5, 2.5, 19, 19), -55 * 16, 110 * 16);
        p->drawArc(QRectF(6.5, 6.5, 11, 11), 125 * 16, 110 * 16);
        p->drawArc(QRectF(6.5, 6.5, 11, 11), -55 * 16, 110 * 16);
        p->setPen(stroke(a, 3.6));
        p->drawPoint(QPointF(12, 12));
        break;
    case Glyph::Peers:
        p->setPen(stroke(c, 1.8));
        p->drawEllipse(QPointF(9, 8), 3.6, 3.6);
        p->drawArc(QRectF(2.5, 14, 13, 13), 15 * 16, 150 * 16);
        p->setPen(stroke(a, 1.8));
        p->drawArc(QRectF(12, 4.8, 7, 7), -70 * 16, 160 * 16);
        p->drawArc(QRectF(10.5, 14, 11, 12), 10 * 16, 70 * 16);
        break;
    case Glyph::Pieces:
        for (int i = 0; i < 9; ++i) {
            p->setPen(Qt::NoPen);
            p->setBrush(i == 5 || i == 7 || i == 8 ? QColor(c.red(), c.green(), c.blue(), 70) : (i % 2 ? a : c));
            p->drawRoundedRect(QRectF(3.5 + (i % 3) * 6, 3.5 + (i / 3) * 6, 5, 5), 1, 1);
        }
        break;
    case Glyph::Graph:
        p->setPen(stroke(c, 1.8));
        p->drawPolyline(QPolygonF({{3.5, 3.5}, {3.5, 20.5}, {20.5, 20.5}}));
        p->setPen(stroke(a, 2));
        p->drawPolyline(QPolygonF({{6.5, 16}, {10.5, 10}, {14, 13}, {20, 5.5}}));
        break;
    case Glyph::Log:
        p->setPen(stroke(c, 1.8));
        for (qreal y : {5.0, 10.0, 15.0})
            p->drawLine(QPointF(4, y), QPointF(20, y));
        p->drawLine(QPointF(4, 20), QPointF(13, 20));
        break;
    case Glyph::Info:
        p->setPen(stroke(a, 1.8));
        p->drawEllipse(QPointF(12, 12), 9, 9);
        p->drawLine(QPointF(12, 11), QPointF(12, 16.5));
        p->setPen(stroke(a, 2.6));
        p->drawPoint(QPointF(12, 7.5));
        break;
    case Glyph::Exit:
        p->setPen(stroke(c, 1.8));
        p->drawPolyline(QPolygonF({{12, 3.5}, {4, 3.5}, {4, 20.5}, {12, 20.5}}));
        p->drawLine(QPointF(9, 12), QPointF(20, 12));
        p->drawPolyline(QPolygonF({{16, 8}, {20, 12}, {16, 16}}));
        break;
    case Glyph::Recheck:
        p->setPen(stroke(c, 2));
        p->drawArc(QRectF(4, 4, 16, 16), 40 * 16, 280 * 16);
        p->drawPolyline(QPolygonF({{13.2, 7.6}, {18.4, 7.0}, {18.8, 2.4}}));
        break;
    case Glyph::Move:
        folder(p, c);
        p->setPen(stroke(a, 2));
        p->drawLine(QPointF(7.5, 13.5), QPointF(16, 13.5));
        p->drawPolyline(QPolygonF({{13.2, 10.8}, {16, 13.5}, {13.2, 16.2}}));
        break;
    case Glyph::Close:
        p->drawLine(QPointF(6, 6), QPointF(18, 18));
        p->drawLine(QPointF(18, 6), QPointF(6, 18));
        break;
    case Glyph::Wait:
        p->setPen(stroke(c, 1.9));
        p->drawEllipse(QPointF(12, 12), 8.5, 8.5);
        p->drawPolyline(QPolygonF({{12, 7}, {12, 12}, {15.5, 14}}));
        break;
    case Glyph::Collapse: // двойная галочка вниз
        p->setPen(stroke(c, 2.6));
        p->drawPolyline(QPolygonF({{6, 5}, {12, 11}, {18, 5}}));
        p->drawPolyline(QPolygonF({{6, 13}, {12, 19}, {18, 13}}));
        break;
    case Glyph::Plus:
        p->setPen(stroke(c, 2.2));
        plus(p, {12, 12}, 7);
        break;
    case Glyph::Play:
        p->setPen(QPen(c, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p->setBrush(c);
        p->drawPolygon(QPolygonF({{6, 3.8}, {20, 12}, {6, 20.2}}));
        break;
    case Glyph::Previous:
    case Glyph::Next: {
        if (glyph == Glyph::Previous) {
            p->translate(24, 0);
            p->scale(-1, 1);
        }
        p->setPen(QPen(c, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p->setBrush(c);
        p->drawPolygon(QPolygonF({{5.5, 5}, {15.5, 12}, {5.5, 19}}));
        p->drawRect(QRectF(17.2, 5, 1.8, 14));
        break;
    }
    case Glyph::Volume:
    case Glyph::Muted:
        p->setPen(QPen(c, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p->setBrush(c);
        p->drawPolygon(QPolygonF({{3, 9.2}, {6.8, 9.2}, {11.6, 5}, {11.6, 19}, {6.8, 14.8}, {3, 14.8}}));
        p->setBrush(Qt::NoBrush);
        p->setPen(stroke(c, 1.9));
        if (glyph == Glyph::Muted) {
            p->drawLine(QPointF(15.4, 9.4), QPointF(20.6, 14.6));
            p->drawLine(QPointF(20.6, 9.4), QPointF(15.4, 14.6));
        } else {
            p->drawArc(QRectF(9.4, 7.8, 8.4, 8.4), -50 * 16, 100 * 16);
            p->drawArc(QRectF(6.2, 4.4, 15.2, 15.2), -50 * 16, 100 * 16);
        }
        break;
    case Glyph::FullScreen:
    case Glyph::Windowed:
        p->setPen(QPen(c, 2.2, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
        for (int i = 0; i < 4; ++i) { // уголки наружу или внутрь
            p->save();
            p->translate(12, 12);
            p->rotate(90 * i);
            if (glyph == Glyph::FullScreen)
                p->drawPolyline(QPolygonF({{-7.8, -3.4}, {-7.8, -7.8}, {-3.4, -7.8}}));
            else
                p->drawPolyline(QPolygonF({{-8.4, -3.6}, {-3.6, -3.6}, {-3.6, -8.4}}));
            p->restore();
        }
        break;
    case Glyph::Film:
        p->setPen(stroke(c, 1.8));
        p->drawRoundedRect(QRectF(3, 4.5, 18, 15), 1.6, 1.6);
        p->setPen(Qt::NoPen);
        p->setBrush(a);
        p->drawPolygon(QPolygonF({{9.6, 8.2}, {16, 12}, {9.6, 15.8}}));
        break;
    case Glyph::Note: // музыка
        p->setPen(stroke(c, 2));
        p->drawPolyline(QPolygonF({{9, 17.4}, {9, 5.6}, {19, 3.6}, {19, 15.4}}));
        p->drawLine(QPointF(9, 9), QPointF(19, 7));
        p->setPen(Qt::NoPen);
        p->setBrush(c);
        p->drawEllipse(QPointF(6.6, 17.6), 2.8, 2.3);
        p->drawEllipse(QPointF(16.6, 15.6), 2.8, 2.3);
        break;
    case Glyph::Shield: { // проверено антивирусом
        QPainterPath path;
        path.moveTo(12, 2.6);
        path.lineTo(20, 5.4);
        path.cubicTo(20, 13.4, 17.4, 18.4, 12, 21.6);
        path.cubicTo(6.6, 18.4, 4, 13.4, 4, 5.4);
        path.closeSubpath();
        p->setPen(stroke(c, 1.8));
        p->drawPath(path);
        p->setPen(stroke(a, 2.2));
        p->drawPolyline(QPolygonF({{8.2, 11.8}, {11, 14.8}, {16, 8.8}}));
        break;
    }
    }
    p->restore();
}

namespace {

// Значки вкладок: сплошные, одним цветом. Тоже в квадрате 24×24.
void paintTab(QPainter *p, const QRect &rect, Glyph glyph, const QColor &c)
{
    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    p->translate(rect.topLeft());
    p->scale(rect.width() / 24.0, rect.height() / 24.0);
    QPainterPath solid, cut;
    const auto bar = [&](qreal x, qreal y, qreal w, qreal h) { cut.addRoundedRect(QRectF(x, y, w, h), h / 2, h / 2); };
    switch (glyph) {
    case Glyph::Folder: // папка с двумя строками
        solid.moveTo(2, 20.5);
        solid.lineTo(2, 4);
        solid.lineTo(10, 4);
        solid.lineTo(12.5, 7);
        solid.lineTo(22, 7);
        solid.lineTo(22, 20.5);
        solid.closeSubpath();
        bar(6, 11, 12, 1.9);
        bar(6, 15, 12, 1.9);
        break;
    case Glyph::Info:
        solid.addEllipse(QPointF(12, 12), 10.2, 10.2);
        cut.addEllipse(QPointF(12, 7.2), 1.7, 1.7);
        cut.addRoundedRect(QRectF(10.5, 10.2, 3, 8), 1, 1);
        break;
    case Glyph::Peers: { // двое
        const auto person = [&](qreal x, qreal y, qreal k) {
            solid.addEllipse(QPointF(x, y), 3.6 * k, 4.2 * k);
            QPainterPath body;
            body.moveTo(x - 6.6 * k, y + 13 * k);
            body.cubicTo(x - 6.6 * k, y + 7 * k, x - 3 * k, y + 5.4 * k, x, y + 5.4 * k);
            body.cubicTo(x + 3 * k, y + 5.4 * k, x + 6.6 * k, y + 7 * k, x + 6.6 * k, y + 13 * k);
            body.closeSubpath();
            solid.addPath(body);
        };
        person(7.6, 7.2, 1.0);
        person(17.6, 9.2, 0.86);
        break;
    }
    case Glyph::Tracker: // мишень
        p->setPen(QPen(c, 2));
        p->setBrush(Qt::NoBrush);
        p->drawEllipse(QPointF(12, 12), 9.2, 9.2);
        solid.addEllipse(QPointF(12, 12), 4.6, 4.6);
        break;
    case Glyph::Pieces: // части: есть и ещё нет
        for (int row = 0; row < 3; ++row)
            for (int col = 0; col < 3; ++col) {
                const QRectF cell(2.5 + col * 6.8, 2.5 + row * 6.8, 5.4, 5.4);
                solid.addRect(cell);
                if ((row * 3 + col) % 4 == 2)
                    cut.addRect(cell.adjusted(1.5, 1.5, -1.5, -1.5));
            }
        break;
    case Glyph::Graph: {
        solid.addRect(QRectF(2, 3.5, 20, 17));
        QPainterPath line;
        line.addPolygon(QPolygonF({{5, 16}, {9.5, 10.5}, {13.5, 13.5}, {19, 7}}));
        QPainterPathStroker pen;
        pen.setWidth(1.9);
        pen.setJoinStyle(Qt::RoundJoin);
        pen.setCapStyle(Qt::RoundCap);
        cut = pen.createStroke(line);
        break;
    }
    default: // журнал: лист со строками
        solid.addRect(QRectF(3.5, 2.5, 17, 19));
        bar(6.5, 6.4, 11, 1.8);
        bar(6.5, 11.1, 11, 1.8);
        bar(6.5, 15.8, 7, 1.8);
        break;
    }
    solid.setFillRule(Qt::WindingFill);
    p->fillPath(solid.simplified().subtracted(cut.simplified()), c);
    p->restore();
}

class GlyphEngine : public QIconEngine {
public:
    GlyphEngine(Glyph g, const QColor &main, const QColor &accent, bool tab = false) : m_glyph(g), m_main(main), m_accent(accent), m_tab(tab) {}

    void paint(QPainter *p, const QRect &rect, QIcon::Mode mode, QIcon::State state) override
    {
        const bool muted = mode == QIcon::Disabled;
        const QColor off(0xBE, 0xC2, 0xC5);
        const int side = qMin(rect.width(), rect.height());
        QRect r(0, 0, side, side);
        r.moveCenter(rect.center());
        if (m_tab) {
            paintTab(p, r, m_glyph, state == QIcon::On ? m_main : m_accent);
            return;
        }
        const bool onAccent = mode == QIcon::Selected; // на синей строке цветные линии не видны
        paintGlyph(p, r, m_glyph, onAccent ? QColor(Qt::white) : (muted ? off : m_main), onAccent ? QColor(Qt::white) : (muted ? off : m_accent));
    }
    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override
    {
        QPixmap pm(size);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        paint(&p, QRect(QPoint(0, 0), size), mode, state);
        return pm;
    }
    QIconEngine *clone() const override { return new GlyphEngine(*this); }

private:
    Glyph m_glyph;
    QColor m_main, m_accent;
    bool m_tab;
};

QColor accentOf(Glyph g)
{
    switch (g) {
    case Glyph::AddFile:
    case Glyph::AddMagnet:
    case Glyph::Create:
    case Glyph::Start:
    case Glyph::ForceStart:
    case Glyph::Seeding:
    case Glyph::Completed:
    case Glyph::Info:
    case Glyph::Film:
    case Glyph::Shield:
        return colors::up;
    case Glyph::Error: return colors::error;
    default: return colors::down;
    }
}

} // namespace

QIcon icon(Glyph glyph) { return QIcon(new GlyphEngine(glyph, colors::dark, accentOf(glyph))); }
QIcon tabIcon(Glyph glyph) { return QIcon(new GlyphEngine(glyph, colors::brand.darker(106), colors::tabOff, true)); }
QIcon icon(Glyph glyph, const QColor &color) { return QIcon(new GlyphEngine(glyph, color, color)); }

QPixmap pixmap(Glyph glyph, const QColor &color, int size, qreal dpr)
{
    QPixmap pm(QSize(size, size) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    paintGlyph(&p, QRectF(0, 0, size, size), glyph, color, color);
    return pm;
}

// Значок программы: буква N, где левая стойка — стрелка вниз, правая — стрелка вверх.
QPixmap appPixmap(int size)
{
    QPixmap pm(size, size);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    const qreal k = size / 64.0;
    p.scale(k, k);

    QLinearGradient bg(0, 0, 0, 64);
    bg.setColorAt(0, QColor(0x3E, 0x4B, 0x58));
    bg.setColorAt(1, QColor(0x26, 0x2F, 0x38));
    p.setPen(Qt::NoPen);
    p.setBrush(bg);
    const qreal inset = size <= 24 ? 1 : 2;
    p.drawRoundedRect(QRectF(inset, inset, 64 - 2 * inset, 64 - 2 * inset), 13, 13);

    const qreal w = size <= 24 ? 8.5 : 7;
    const QColor blue(0x5A, 0x9B, 0xFF), green(0x7F, 0xD1, 0x52);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(0xE9, 0xEE, 0xF2), w, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin));
    p.drawLine(QPointF(20, 17), QPointF(44, 47));
    p.setPen(QPen(blue, w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawLine(QPointF(20, 16), QPointF(20, 46));
    p.drawPolyline(QPolygonF({{11.5, 39}, {20, 48}, {28.5, 39}}));
    p.setPen(QPen(green, w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawLine(QPointF(44, 48), QPointF(44, 18));
    p.drawPolyline(QPolygonF({{35.5, 25}, {44, 16}, {52.5, 25}}));
    return pm;
}

QIcon appIcon()
{
    static const QIcon icon = [] {
        QIcon i;
        for (int s : {16, 20, 24, 32, 40, 48, 64, 128, 256})
            i.addPixmap(appPixmap(s));
        return i;
    }();
    return icon;
}

// Значок файла .torrent: лист с загнутым углом и знаком программы.
QPixmap documentPixmap(int size)
{
    QPixmap pm(size, size);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.scale(size / 64.0, size / 64.0);

    QPainterPath page;
    page.moveTo(42, 2);
    page.lineTo(13, 2);
    page.quadTo(9, 2, 9, 6);
    page.lineTo(9, 58);
    page.quadTo(9, 62, 13, 62);
    page.lineTo(51, 62);
    page.quadTo(55, 62, 55, 58);
    page.lineTo(55, 15);
    page.closeSubpath();
    p.setPen(QPen(QColor(0x8E, 0x97, 0x9F), size <= 24 ? 3 : 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::white);
    p.drawPath(page);
    p.setBrush(QColor(0xDD, 0xE3, 0xE8));
    p.drawPolygon(QPolygonF({{42, 2}, {42, 15}, {55, 15}}));

    // Знак рисуем в точном размере, чтобы он не размылся.
    const int side = qMax(8, qRound(size * (size <= 24 ? 0.56 : 0.50)));
    const QPixmap mark = appPixmap(side);
    p.resetTransform();
    p.drawPixmap(qRound((size - side) / 2.0), qRound(size * 0.36), mark);
    return pm;
}

bool writeIco(const QString &path, QPixmap (*draw)(int size))
{
    const QList<int> sizes = {16, 20, 24, 32, 40, 48, 64, 128, 256};
    QList<QByteArray> images;
    for (int s : sizes) {
        QByteArray png;
        QBuffer buf(&png);
        buf.open(QIODevice::WriteOnly);
        if (!draw(s).save(&buf, "PNG"))
            return false;
        images << png;
    }
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    QDataStream out(&f);
    out.setByteOrder(QDataStream::LittleEndian);
    out << quint16(0) << quint16(1) << quint16(sizes.size());
    quint32 offset = 6 + 16 * quint32(sizes.size());
    for (int i = 0; i < sizes.size(); ++i) {
        const quint8 side = sizes[i] >= 256 ? 0 : quint8(sizes[i]);
        out << side << side << quint8(0) << quint8(0) << quint16(1) << quint16(32) << quint32(images[i].size()) << offset;
        offset += quint32(images[i].size());
    }
    for (const QByteArray &png : std::as_const(images))
        out.writeRawData(png.constData(), int(png.size()));
    return true;
}

} // namespace nord::ui
