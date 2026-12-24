#pragma once
// Вкладка «Информация»: полосы «Загружено» и «Доступно», параметры передачи и общие сведения.

#include <QHash>
#include <QLabel>
#include <QScrollArea>
#include <QVector>
#include <QWidget>

#include "core/Types.h"

class QPushButton;

namespace nord::ui {

// Полоса, где по горизонтали отложены части торрента от первой до последней.
class PieceBar : public QWidget {
    Q_OBJECT
public:
    enum Kind { Have, Availability };
    explicit PieceBar(Kind kind, QWidget *parent = nullptr);
    void setPieces(const QByteArray &pieces);       // для Have
    void setAvailability(const QVector<int> &avail); // для Availability
    void setProgress(double fraction);              // тонкая линия общего хода над полосой
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return {60, sizeHint().height()}; }

protected:
    void paintEvent(QPaintEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;

private:
    Kind m_kind;
    QByteArray m_pieces;
    QVector<int> m_avail;
    double m_progress = 0;
};

// Пары «подпись — значение». Число колонок уменьшается, когда не хватает ширины,
// поэтому строки не наезжают друг на друга и не обрезаются при крупном шрифте.
class FieldGrid : public QWidget {
    Q_OBJECT
public:
    FieldGrid(const QString &title, int columns, QWidget *parent = nullptr);
    QLabel *add(const QString &name, bool wholeRow = false);
    void setTail(QWidget *button) { m_tail = button; } // кнопка в конце первой строки во всю ширину
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return {100, m_height}; }
    void arrange();

protected:
    void resizeEvent(QResizeEvent *e) override;

private:
    struct Field {
        QLabel *name;
        QLabel *value;
        bool wholeRow;
    };
    QLabel *m_title;
    QVector<Field> m_fields;
    QWidget *m_tail = nullptr;
    int m_columns;
    int m_height = 0;
};

class InfoTab : public QWidget {
    Q_OBJECT
public:
    explicit InfoTab(QWidget *parent = nullptr);
    void showTask(const TaskInfo *task); // nullptr — ничего не выбрано: подписи остаются, значений нет
    void showPieces(const QByteArray &pieces, const QVector<int> &availability, double copies);
    int fullHeight() const; // при какой высоте видно всё без прокрутки

signals:
    void relocateRequested();

protected:
    void resizeEvent(QResizeEvent *e) override;

private:
    void set(const char *key, const QString &text);
    void paint(const char *key, const QColor &color);
    QLabel *field(FieldGrid *grid, const char *key, const QString &name, bool wholeRow = false);

    PieceBar *m_have;
    PieceBar *m_avail;
    QLabel *m_haveText;
    QLabel *m_availText;
    QWidget *m_bars;
    QScrollArea *m_scroll;
    FieldGrid *m_transfer;
    FieldGrid *m_general;
    QPushButton *m_relocate;
    QHash<QString, QLabel *> m_values;
};

} // namespace nord::ui
