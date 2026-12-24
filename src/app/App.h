#pragma once
#include <QObject>
#include <QThread>

#include <memory>

#include "core/Engine.h"
#include "core/Settings.h"

namespace nord {

namespace ui {
class MainWindow;
}

// Связывает движок, окно и порядок завершения работы.
class App : public QObject {
    Q_OBJECT
public:
    App(const Profile &profile, const Settings &settings);
    ~App() override;

    void run(const QStringList &args, bool minimized);
    ui::MainWindow *window() const { return m_window.get(); }
    Engine *engine() const { return m_engine; }
    void exitGracefully();

signals:
    void leaving(); // программа завершается, новых файлов уже не примет

private:
    void exitNow(); // Windows завершает сеанс: ждать нельзя
    Profile m_profile;
    QThread m_thread;
    Engine *m_engine;
    std::unique_ptr<ui::MainWindow> m_window;
    bool m_exiting = false;
};

} // namespace nord
