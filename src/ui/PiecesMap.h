#pragma once
#include <QByteArray>
#include <QVector>
#include <QWidget>

namespace nord::ui {

// Карта частей: получено, в работе, не хватает, не выбрано.
class PiecesMap : public QWidget {
    Q_OBJECT
public:
    explicit PiecesMap(QWidget *parent = nullptr);
    void setData(const QByteArray &pieces, const QVector<int> &availability, double copies, qint64 pieceLength);
    void clear() { setData({}, {}, 0, 0); }
    const QByteArray &pieces() const { return m_pieces; }
    QSize minimumSizeHint() const override { return {240, 80}; }

protected:
    void paintEvent(QPaintEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;

private:
    struct Cells {
        int cols = 0;
        int cell = 0;    // сторона клетки; 0 — рисовать нечего
        int perCell = 1; // сколько частей в одной клетке
        QRect area;
    };
    Cells layoutCells() const;

    QByteArray m_pieces;
    QVector<int> m_avail;
    double m_copies = 0;
    qint64 m_pieceLength = 0;
};

} // namespace nord::ui
