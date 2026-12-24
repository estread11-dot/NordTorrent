#pragma once
#include <QWidget>

namespace nord::ui {

// Расписание на неделю: 7 строк по 24 часа. Щелчок меняет режим клетки, протаскивание
// закрашивает соседние, щелчок по названию дня — всю строку.
class ScheduleGrid : public QWidget {
    Q_OBJECT
public:
    explicit ScheduleGrid(QWidget *parent = nullptr);
    QString value() const { return m_value; }
    void setValue(const QString &v); // 168 цифр, см. Settings::planGrid

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

    static QColor modeColor(int mode);
    static QString modeName(int mode);

signals:
    void changed();
    void hovered(const QString &text); // «Вт, 14:00–15:00 — только раздача»

protected:
    void paintEvent(QPaintEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;

private:
    QRect field() const;
    QRect cell(int day, int hour) const;
    int at(const QPoint &p) const; // номер клетки или -1
    void put(int index, int mode);
    void announce(int index);
    QString m_value;
    int m_brush = 0;
    int m_current = 0; // клетка, которой управляет клавиатура
};

// Пояснение к цветам расписания.
class ScheduleLegend : public QWidget {
    Q_OBJECT
public:
    explicit ScheduleLegend(QWidget *parent = nullptr);
};

} // namespace nord::ui
