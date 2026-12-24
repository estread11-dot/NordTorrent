#pragma once
#include <QMetaType>
#include <QString>
#include <QStringList>

#include "core/Types.h"

namespace nord {

// Настройки, влияющие на работу движка и программы. Положение окон и столбцов
// хранится отдельно (см. UiState), чтобы сбой в одном не задевал другое.
struct Settings {
    // Папки
    bool downloadDirOn = false; // иначе — системная папка «Загрузки»
    QString downloadDir;
    bool rememberLastDir = true;
    QString lastDir;
    bool moveDoneOn = false; // переносить завершённые загрузки
    QString moveDoneDir;
    bool moveDoneLabel = false;      // …в подпапку с названием метки
    bool moveDoneOnlyDefault = true; // …только из папки загрузок
    bool torrentCopyOn = false;      // хранить копии .torrent
    QString torrentCopyDir;
    bool torrentDoneOn = false; // копии завершённых задач — в отдельную папку
    QString torrentDoneDir;
    bool autoLoadOn = false; // подхватывать .torrent, появившиеся в папке
    QString autoLoadDir;
    bool autoLoadDelete = false;

    // Соединение
    int port = 0; // 0 — выбрать случайный при первом запуске
    bool randomPort = false; // новый порт при каждом запуске
    bool upnp = true;
    bool natpmp = true;
    QString bindAddress; // пусто — все сетевые интерфейсы
    bool vpnOffered = false; // уже предлагали работать только через VPN
    QString bindAdapter; // работать только через это подключение, например VPN; без него обмен стоит
    bool bindIsVpn = false; // это VPN: так его и называем, даже когда он отключён
    QString bindTitle() const { return (bindIsVpn ? QStringLiteral("VPN «%1»") : QStringLiteral("подключение «%1»")).arg(bindAdapter); }
    int maxConnections = 400;
    int maxConnectionsPerTask = 100;
    int uploadSlots = 4;    // скольким участникам одновременно отдаёт одна задача; 0 — без предела
    bool extraSlots = true; // добавлять слоты, пока канал отдачи занят меньше чем на 90 %
    int encryption = 1;  // исходящие: 0 — без шифрования, 1 — по возможности, 2 — только шифрованные
    bool plainIncoming = true; // принимать входящие без шифрования
    bool utp = true;

    // Прокси-сервер
    enum ProxyType { ProxyNone, ProxySocks4, ProxySocks5, ProxyHttp };
    int proxyType = ProxyNone;
    QString proxyHost;
    int proxyPort = 1080;
    bool proxyAuth = false;
    QString proxyUser;
    QString proxyPassword;        // на диске лежит зашифрованным под учётную запись Windows
    bool proxyHostnames = true;   // имена узлов определяет прокси
    bool proxyPeers = true;       // участники — тоже через прокси
    bool proxyNoLocalDns = false; // запретить любые местные DNS-запросы
    bool proxyNoLeaks = false;    // не сообщать сведения, по которым можно узнать компьютер
    bool proxyStrict = false;     // запретить соединения в обход прокси
    bool proxied() const { return proxyType != ProxyNone && !proxyHost.isEmpty(); }

    // Скорость, байт/с; 0 — без ограничения
    int downLimit = 0;
    int upLimit = 0;
    bool seedOnlyLimitOn = false; // другой предел отдачи, когда загрузок нет
    int seedOnlyUpLimit = 0;
    bool limitOverhead = true;   // учитывать служебный трафик
    bool limitUtp = true;        // ограничения действуют на соединения uTP
    bool limitLocalPeers = true; // ограничения действуют и в локальной сети
    bool stopOnActivity = false; // останавливать обмен, пока пользователь работает за компьютером
    int activityIdleSec = 60;    // через сколько секунд без мыши и клавиатуры продолжать

    // BitTorrent
    bool dht = true;
    bool dhtNew = true; // включать DHT у новых торрентов
    bool pex = true;
    bool lsd = true;
    bool scrape = true; // узнавать у трекера число участников для задач, которые сейчас не работают
    QString announceIp; // какой адрес сообщать трекеру; пусто — трекер определит сам

    // Лимит трафика
    bool trafficCapOn = false;
    int trafficCapValue = 200;
    enum CapUnit { CapMB, CapGB, CapTB };
    int trafficCapUnit = CapGB;
    int trafficCapDays = 31;
    enum CapKind { CapUpload, CapDownload, CapBoth };
    int trafficCapKind = CapBoth;
    qint64 trafficCapBytes() const;

    // Очередь; 0 — без предела
    int maxActive = 8; // загрузок и раздач вместе
    int maxActiveDownloads = 5;
    int maxActiveSeeds = 0;
    bool ignoreSlow = false; // не считать занятым место, если данные не идут

    // Цель раздачи достигнута, когда выполнены все условия; ноль — условие не учитывается.
    double ratioGoal = 2.0;
    int seedTimeGoalMin = 0;
    int seedsGoal = 0;        // сколько других сидов должно быть доступно
    bool seedsFirst = false;  // раздачи занимают места в очереди раньше загрузок
    bool goalLimitOn = false; // по достижении цели ограничить отдачу…
    int goalUpLimit = 0;      // …до этой скорости, байт/с; 0 — остановить раздачу

    // Планировщик: 7 дней по 24 часа, начиная с понедельника
    enum PlanMode { PlanFull, PlanLimited, PlanSeedOnly, PlanStop };
    bool planOn = false;
    QString planGrid; // 168 цифр, значения PlanMode
    int planDownLimit = 0;
    int planUpLimit = 0;
    bool planNoDht = true; // выключать DHT на время остановки
    PlanMode planAt(const QDateTime &when) const;

    // Метки
    bool labelRulesOn = false;
    QStringList labelRules;   // «метка|расширения через пробел»
    QStringList labelFolders; // «метка|папка»
    QStringList labelsFixed;  // метки, которые видны всегда
    QString labelFor(const QVector<FileEntry> &files) const; // пусто — ни одно правило не подошло
    QString folderFor(const QString &label) const;

    // Программа
    bool startTasksImmediately = true;
    bool showAddDialog = true; // показывать окно с файлами внутри торрента
    bool minimizeToTray = false;
    bool closeToTray = true; // как в µTorrent: крестик прячет окно, программа работает дальше
    int revision = 1;        // поколение настроек, см. Settings::load
    bool trayAlways = true;
    bool startMinimized = false;
    bool notifyOnComplete = true;
    bool preventSleep = true; // не давать компьютеру уснуть, пока идёт загрузка
    bool markOfTheWeb = true; // помечать скачанные файлы как полученные из сети
    bool scanOnDone = true;   // проверять завершённые загрузки антивирусом Windows
    bool confirmRemove = false;
    bool confirmExit = false;
    bool speedInTitle = false;
    bool alternateRows = false;
    int doubleClickSeed = 0; // что делает двойной щелчок, см. DoubleClick
    int doubleClickDownload = 0;
    bool checkAssociations = true; // напоминать, если .torrent открывает другая программа

    enum DoubleClick { ClickProperties, ClickToggle, ClickOpenFolder, ClickDetails };

    QString player; // чем открывать видео и музыку; пусто — встроенным плеером, см. kSystemPlayer
    static inline const QString kSystemPlayer = QStringLiteral("system"); // программой, выбранной в Windows
    bool resumePlayback = true; // продолжать с места, где остановились
    bool playNext = true;       // после серии включать следующую
    QString runOnDone; // программа по завершении любого торрента
    QString runOnState; // программа при смене состояния торрента
    bool speedListsOn = false; // свой список скоростей во всплывающих меню, КБ/с
    QString speedListUp = QStringLiteral("0,5,10,15,20,30,40,50,100,150,200,300,400,500");
    QString speedListDown = QStringLiteral("0,5,10,15,20,30,40,50,100,150,200,300,400,500");
    QVector<int> speedChoices(bool down) const; // байт/с

    // Диск
    bool cacheOn = false; // иначе размер кэша подбирается по объёму памяти
    int cacheMb = 128;
    int openFiles = 100;
    int diskThreads = 10;
    int hashThreads = 0; // 0 — по числу ядер

    QStringList advanced; // «имя=значение», только изменённые; см. Advanced.h

    // Куда сохранять по умолчанию с учётом галочки «Помещать загружаемые файлы в».
    QString effectiveDownloadDir() const;

    // Только для проверок в изолированной сети: узлы для входа в DHT.
    QString dhtBootstrap;

    TorrentOptions newTorrentOptions() const
    {
        TorrentOptions o;
        o.dht = dhtNew;
        return o;
    }

    bool operator==(const Settings &) const = default;

    static Settings defaults();
    static Settings load(const QString &path, bool *damaged = nullptr);
    bool save(const QString &path, QString *error = nullptr) const;
    void sanitize();
};

int randomListenPort();

// Где программа хранит свои файлы.
struct Profile {
    QString dir;
    bool isDefault = true;

    static Profile standard();
    static Profile at(const QString &dir);

    QString settingsFile() const { return dir + QStringLiteral("/settings.json"); }
    QString uiStateFile() const { return dir + QStringLiteral("/window.ini"); }
    QString totalsFile() const { return dir + QStringLiteral("/statistics.json"); }
    QString tasksDir() const { return dir + QStringLiteral("/tasks"); }
    QString metadataDir() const { return dir + QStringLiteral("/metadata"); }
    QString sessionFile() const { return dir + QStringLiteral("/dht.dat"); }
    QString runningMarker() const { return dir + QStringLiteral("/running.flag"); }
    QString logFile() const { return dir + QStringLiteral("/logs/nordtorrent.log"); }
};

} // namespace nord

Q_DECLARE_METATYPE(nord::Settings)
