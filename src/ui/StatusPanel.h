#pragma once
#include <QFrame>
#include <QLabel>
#include <QQueue>

#include "core/Settings.h"
#include "core/Types.h"

class QMenu;
class QPushButton;

namespace nord::ui {

// Скорость с лимитом. Щелчок любой кнопкой открывает быстрый выбор ограничения.
class SpeedBadge : public QWidget {
    Q_OBJECT
public:
    SpeedBadge(bool down, QWidget *parent = nullptr);
    void setChoices(const QVector<int> &bytesPerSec) { m_choices = bytesPerSec; }
    void set(qint64 rate, int limit, qint64 total);
    QMenu *limitMenu(); // создаёт меню быстрого выбора

signals:
    void limitChosen(int bytesPerSec);
    void customRequested();

protected:
    void contextMenuEvent(QContextMenuEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;

private:
    bool m_down;
    int m_limit = 0;
    QVector<int> m_choices{0};
    QLabel *m_text;
};

// Строка состояния: связь, диск, скорости.
class StatusPanel : public QWidget {
    Q_OBJECT
public:
    explicit StatusPanel(QWidget *parent = nullptr);
    void setStats(const SessionStats &s, const Settings &settings);
    void setDisk(const QString &folder, const DiskInfo &info);
    void flash(const QString &text); // короткое сообщение слева

signals:
    void downLimitChosen(int bytesPerSec);
    void upLimitChosen(int bytesPerSec);
    void speedSettingsRequested();

private:
    void showHold();
    QString m_hold;
    QLabel *m_message;
    QLabel *m_dht;
    QLabel *m_port;
    QWidget *m_vpnBox; // вместе с чертой перед ним; виден, только если выбрано подключение
    QLabel *m_vpn;
    QLabel *m_disk;
    SpeedBadge *m_down;
    SpeedBadge *m_up;
    class QTimer *m_clear;
};

// Полоса сообщений над таблицей: не перекрывает работу и ждёт, пока её закроют.
class InfoBar : public QFrame {
    Q_OBJECT
public:
    struct Action {
        QString text;
        std::function<void()> run;
    };
    explicit InfoBar(QWidget *parent = nullptr);
    void post(const QString &text, bool warning, const QVector<Action> &actions = {});
    QString text() const { return m_text->text(); }

private:
    struct Message {
        QString text;
        bool warning;
        QVector<Action> actions;
    };
    void next();
    QQueue<Message> m_queue;
    bool m_busy = false;
    QLabel *m_icon;
    QLabel *m_text;
    QWidget *m_buttons;
};

} // namespace nord::ui
