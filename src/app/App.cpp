#include "app/App.h"

#include <QApplication>
#include <QSemaphore>
#include <QTimer>

#include "core/Log.h"
#include "ui/MainWindow.h"

namespace nord {

App::App(const Profile &profile, const Settings &settings) : m_profile(profile), m_engine(new Engine(profile, settings))
{
    Log::instance().open(profile.logFile());
    m_thread.setObjectName(QStringLiteral("engine"));
    m_engine->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_engine, &QObject::deleteLater);
    m_window = std::make_unique<ui::MainWindow>(m_engine, profile, settings);
    connect(m_window.get(), &ui::MainWindow::exitRequested, this, &App::exitGracefully);
    connect(m_window.get(), &ui::MainWindow::sessionEnding, this, &App::exitNow);
    connect(m_engine, &Engine::stopped, this, [] {
        QApplication::closeAllWindows(); // в том числе окна выбора файла, у которых свой цикл событий
        QCoreApplication::exit();        // quit() могло бы отменить любое окно
    });
}

App::~App()
{
    m_window.reset(); // окно обращается к движку, поэтому закрывается первым
    m_thread.quit();
    m_thread.wait();
}

void App::run(const QStringList &args, bool minimized)
{
    // Подписываемся до запуска движка: он может стартовать раньше, чем покажется окно.
    if (!args.isEmpty()) // после загрузки списка задач, чтобы распознать дубликаты
        connect(m_engine, &Engine::started, m_window.get(), [this, args] {
            m_window->bringToFront();
            m_window->openArguments(args);
        }, Qt::SingleShotConnection);
    m_thread.start();
    m_engine->post([](Engine &e) { e.start(); });
    m_window->showAtStart(minimized && args.isEmpty());
}

void App::exitGracefully()
{
    if (m_exiting)
        return;
    m_exiting = true;
    emit leaving();
    m_window->leave();
    m_window->closePlayer();
    m_window->saveUiState();
    m_window->hide();
    m_engine->post([](Engine &e) { e.shutdown(); });
    // Страховка: если диск или трекер не отвечают, не висим в памяти вечно.
    QTimer::singleShot(45000, qApp, [] {
        logError(QStringLiteral("Завершение заняло слишком много времени и было прервано"));
        _exit(1);
    });
}

void App::exitNow()
{
    if (m_exiting)
        return;
    m_exiting = true;
    m_window->closePlayer();
    QSemaphore done;
    m_engine->post([&done](Engine &e) {
        e.shutdown();
        done.release();
    });
    done.tryAcquire(1, 4500);
}

} // namespace nord
