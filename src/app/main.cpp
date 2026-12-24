#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QMessageBox>
#include <QThread>

#include "app/App.h"
#include "app/SingleInstance.h"
#include "core/Version.h"
#include "platform/Shell.h"
#include "ui/Icons.h"
#include "ui/MainWindow.h"
#include "ui/RuTranslator.h"
#include "ui/Theme.h"

#ifdef NORD_AUTOMATION
#include "testing/Automation.h"
#endif

#include <windows.h>

int main(int argc, char *argv[])
{
#ifdef NORD_AUTOMATION
    // Проверки идут на компьютере, за которым в это время работают. Их окна открываются на отдельном
    // рабочем столе Windows, которого не видно: ни поверх, ни под окнами пользователя их нет.
    if (wchar_t desktop[64] = {}; GetEnvironmentVariableW(L"NORD_TEST_DESKTOP", desktop, 64) > 0) {
        const HDESK hidden = CreateDesktopW(desktop, nullptr, nullptr, 0, GENERIC_ALL, nullptr);
        if (!hidden || !SetThreadDesktop(hidden))
            return 97; // лучше не запуститься, чем открыть окна у пользователя
    }
#endif
    // Библиотеки загружаются только из папки программы и системной папки.
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);

    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("NordTorrent"));
    QApplication::setApplicationVersion(QStringLiteral(NORD_VERSION));
    QApplication::setQuitOnLastWindowClosed(false);
    nord::ui::RuTranslator translator;
    QApplication::installTranslator(&translator);
    QLocale::setDefault(QLocale(QLocale::Russian, QLocale::Russia));
    nord::ui::applyTheme(app);
    QApplication::setWindowIcon(nord::ui::appIcon());

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Торрент-клиент NordTorrent"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption optProfile(QStringLiteral("profile"), QStringLiteral("Хранить настройки и список задач в указанной папке."), QStringLiteral("папка"));
    const QCommandLineOption optMinimized(QStringLiteral("minimized"), QStringLiteral("Запустить свёрнутой в область уведомлений."));
    const QCommandLineOption optRegister(QStringLiteral("associate"), QStringLiteral("Открывать в NordTorrent: torrent, magnet или torrent,magnet. Код 2 — нужно подтверждение в параметрах Windows."), QStringLiteral("что"));
    const QCommandLineOption optUnregister(QStringLiteral("unregister-associations"), QStringLiteral("Убрать программу из этого списка и выйти."));
    const QCommandLineOption optQuit(QStringLiteral("quit"), QStringLiteral("Завершить уже запущенную программу с сохранением состояния."));
    parser.addOptions({optProfile, optMinimized, optRegister, optUnregister, optQuit});
#ifdef NORD_AUTOMATION
    nord::testing::addOptions(parser);
#endif
    parser.addPositionalArgument(QStringLiteral("файл"), QStringLiteral("Файл .torrent или magnet-ссылка."), QStringLiteral("[файл…]"));
    parser.process(app);

    if (parser.isSet(optRegister)) { // вызывает установщик
        const QStringList what = parser.value(optRegister).split(QLatin1Char(','), Qt::SkipEmptyParts);
        const bool torrent = what.contains(QLatin1String("torrent")), magnet = what.contains(QLatin1String("magnet"));
        if (!nord::shell::makeDefault(QCoreApplication::applicationFilePath(), torrent, magnet))
            return 1;
        const bool done = (!torrent || nord::shell::isDefaultFor(QStringLiteral(".torrent"))) && (!magnet || nord::shell::isDefaultFor(QStringLiteral("magnet")));
        return done ? 0 : 2;
    }
    if (parser.isSet(optUnregister)) {
        nord::shell::unregisterAssociations();
        nord::shell::setAutostart(false, {});
        return 0;
    }

    const nord::Profile profile = parser.isSet(optProfile) ? nord::Profile::at(parser.value(optProfile)) : nord::Profile::standard();

    QStringList args;
    for (const QString &a : parser.positionalArguments())
        args << (a.startsWith(QLatin1String("magnet:"), Qt::CaseInsensitive) ? a : QFileInfo(a).absoluteFilePath());

    nord::SingleInstance instance(profile.dir);
    if (parser.isSet(optQuit)) { // вызывает установщик перед заменой файлов
        for (int i = 0; i < 250; ++i) {
            if (instance.tryBecomePrimary())
                return 0; // прежняя копия завершилась или её и не было
            // Не ответила — возможно, как раз завершается. Тогда скоро освободит место.
            if (i == 0 && !instance.sendToPrimary({QStringLiteral("--quit")}))
                i = 200;
            QThread::msleep(200);
        }
        return 1;
    }
    for (int i = 0, silent = 0; !instance.tryBecomePrimary(); ++i) {
        // Промолчала — второй раз не просим: если она только занята, то ответит на обе просьбы.
        if (!silent && instance.sendToPrimary(args, i ? 0 : 5000))
            return 0;
        silent += !instance.primaryLeaving();
        if (silent > 25 || i == 250) {
            QMessageBox::warning(nullptr, QStringLiteral("NordTorrent"),
                                 QStringLiteral("Программа уже запущена, но не отвечает. Подождите немного или завершите её в диспетчере задач."));
            return 1;
        }
        QThread::msleep(200); // прежняя копия как раз завершается: дождёмся и откроем файл сами
    }

    bool damaged = false;
    nord::Settings settings = nord::Settings::load(profile.settingsFile(), &damaged);
    if (settings.randomPort)
        settings.port = nord::randomListenPort();
    settings.save(profile.settingsFile());

    nord::App nordApp(profile, settings);
    QObject::connect(&nordApp, &nord::App::leaving, &instance, &nord::SingleInstance::leave);
    QObject::connect(&instance, &nord::SingleInstance::argumentsReceived, &nordApp, [&nordApp](const QStringList &received) {
        if (received == QStringList{QStringLiteral("--quit")}) {
            nordApp.exitGracefully();
            return;
        }
        nordApp.window()->bringToFront();
        nordApp.window()->openArguments(received);
    });
#ifdef NORD_AUTOMATION
    nord::testing::Automation automation(parser, &nordApp);
#endif
    nordApp.run(args, parser.isSet(optMinimized) || settings.startMinimized);
    return QApplication::exec();
}
