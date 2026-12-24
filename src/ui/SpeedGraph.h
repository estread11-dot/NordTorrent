#pragma once
#include <QHash>
#include <QVector>
#include <QWidget>

namespace nord::ui {

struct SpeedSample {
    qint64 time = 0; // секунды Unix
    int down = 0;
    int up = 0;
};

// Последние полчаса скоростей по каждой задаче и по программе в целом.
class SpeedHistory {
public:
    static constexpr int kKeepSec = 1800;
    void add(const QString &id, int down, int up, qint64 now); // пустой id — вся программа
    void remove(const QString &id) { m_data.remove(id); }
    const QVector<SpeedSample> &of(const QString &id) const;

private:
    QHash<QString, QVector<SpeedSample>> m_data;
};

// График приёма и отдачи: две линии на одной оси, пунктиром — заданные пределы,
// подсказка под курсором.
class SpeedGraph : public QWidget {
    Q_OBJECT
public:
    static constexpr int kPoints = 120; // столько точек помещается по ширине

    explicit SpeedGraph(const SpeedHistory *history, QWidget *parent = nullptr);
    void setSource(const QString &id);
    void setStep(int seconds); // сколько секунд усредняет одна точка
    void refresh(int downLimit, int upLimit);
    QSize minimumSizeHint() const override { return {240, 90}; }

protected:
    void paintEvent(QPaintEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *e) override;

private:
    QRectF plotRect() const;
    QVector<SpeedSample> points(qint64 from, qint64 now) const;
    const SpeedHistory *m_history;
    QString m_id;
    int m_step = 2;
    int m_downLimit = 0;
    int m_upLimit = 0;
    int m_hoverX = -1;
};

} // namespace nord::ui
