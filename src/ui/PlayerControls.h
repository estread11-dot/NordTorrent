#pragma once
// Нижняя панель плеера: полоса времени и кнопки.

#include <QPair>
#include <QVector>
#include <QWidget>

class QLabel;
class QMenu;
class QSlider;
class QToolButton;

namespace nord::ui {

QString clockText(qint64 ms); // 0:07, 12:31, 1:45:02

// Полоса времени. Светлым показано, что уже загружено: туда можно перемотать без ожидания.
class SeekBar : public QWidget {
    Q_OBJECT
public:
    explicit SeekBar(QWidget *parent = nullptr);
    void setDuration(qint64 ms);
    void setPosition(qint64 ms);
    void setReady(const QVector<QPair<double, double>> &parts); // доли файла от 0 до 1
    qint64 duration() const { return m_duration; }
    qint64 position() const { return m_drag >= 0 ? m_drag : m_position; }
    const QVector<QPair<double, double>> &ready() const { return m_ready; }
    QSize sizeHint() const override;

signals:
    void sought(qint64 ms);

protected:
    void paintEvent(QPaintEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *e) override;

private:
    QRectF track() const;
    qint64 timeAt(double x) const;
    qint64 m_duration = 0;
    qint64 m_position = 0;
    qint64 m_drag = -1;
    qint64 m_hover = -1;
    QVector<QPair<double, double>> m_ready;
};

class PlayerBar : public QWidget {
    Q_OBJECT
public:
    explicit PlayerBar(QWidget *parent = nullptr);

    SeekBar *seek;
    QToolButton *play;
    QToolButton *previous;
    QToolButton *next;
    QLabel *time;
    QLabel *status;
    QToolButton *files;
    QToolButton *audio;
    QToolButton *subtitles;
    QToolButton *rate;
    QToolButton *mute;
    QSlider *volume;
    QToolButton *full;

    void setPlaying(bool playing);
    void setMuted(bool muted);
    void setFullScreen(bool on);
    void setStatus(const QString &text, bool warning = false);

protected:
    void paintEvent(QPaintEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;

private:
    QToolButton *button(const char *name, const QString &tip);
    QToolButton *menuButton(const char *name, const QString &text, const QString &tip);
    void elide();
    QString m_status;
};

} // namespace nord::ui
