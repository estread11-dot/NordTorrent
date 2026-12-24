#pragma once
// Небольшие окна из меню: помощник настройки, статистика, отсчёт перед выключением.

#include "core/Settings.h"
#include "core/Types.h"
#include "ui/Widgets.h"

class QCheckBox;
class QProgressBar;
class QPushButton;
class QSpinBox;

namespace nord {
class Engine;
}

namespace nord::ui {

// «Помощник настройки» (Ctrl+G): подбирает пределы по скорости канала и проверяет,
// открыт ли порт на компьютере и роутере.
class SetupDialog : public BaseDialog {
    Q_OBJECT
public:
    SetupDialog(Engine *engine, const Settings &settings, const SessionStats &stats, QWidget *parent);

signals:
    void applied(const nord::Settings &settings);

protected:
    void done(int result) override;

private:
    Settings collect() const;
    void showValues();
    void test();
    void onStats(const SessionStats &s);
    void report(const QString &text, bool good);
    Engine *m_engine;
    Settings m_before;
    bool m_tested = false; // движок сейчас работает с проверяемыми настройками
    int m_port = 0;        // какой порт проверяется
    int m_waited = -1;     // сколько секунд идёт проверка; -1 — не идёт
    QCheckBox *m_speedOn;
    QComboBox *m_channel;
    QVector<QLabel *> m_values;
    QProgressBar *m_bar;
    QCheckBox *m_netOn;
    QSpinBox *m_portEdit;
    QCheckBox *m_map;
    QLabel *m_result;
    QPushButton *m_testButton;
};

// «Статистика»: за всё время и за этот запуск.
class StatsDialog : public BaseDialog {
    Q_OBJECT
public:
    StatsDialog(Engine *engine, const SessionStats &now, QWidget *parent);

private:
    void fill(const SessionStats &s);
    QVector<QLabel *> m_values;
};

// Минута на размышление перед сном, выключением или выходом.
class CountdownDialog : public BaseDialog {
    Q_OBJECT
public:
    CountdownDialog(const QString &what, int seconds, QWidget *parent);

signals:
    void elapsed();

private:
    void tick();
    QString m_what;
    int m_left;
    QLabel *m_text;
    QProgressBar *m_bar;
};

} // namespace nord::ui
