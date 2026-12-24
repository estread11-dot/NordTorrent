#pragma once
// Простые структуры данных, которыми обмениваются движок и интерфейс.
// Здесь намеренно нет типов libtorrent: интерфейс от него не зависит.

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QMap>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVector>

#include <memory>
#include <optional>

namespace nord {

using TaskId = QString; // 40 шестнадцатеричных знаков: v1-хеш либо усечённый v2-хеш

// Что пользователь велел делать с задачей. Сохраняется между запусками.
enum class RunMode : int {
    Running = 0, // работать (с учётом очереди)
    Paused = 1,  // пауза: задача сохраняет своё место среди активных
    Stopped = 2, // остановлена: место занимает следующая в очереди
};

// Что с задачей происходит на самом деле.
enum class TaskState : int {
    CheckQueued,
    Checking,
    Downloading,
    Stalled, // загрузка запущена, но данные не идут
    QueuedDownload,
    Seeding,
    QueuedSeed,
    Paused,
    Stopped,
    Moving,
    NoSpace,
    Missing, // папка с данными недоступна
    Error,
};

enum class ErrorKind : int {
    None = 0,
    MissingFolder,
    NoSpace,
    AccessDenied,
    UnsafePath,
    Other,
    Threat, // антивирус нашёл угрозу
};

// Приоритеты файлов. Значения совпадают с принятыми в libtorrent.
enum FilePriority : int {
    PrioSkip = 0,
    PrioLow = 1,
    PrioNormal = 4,
    PrioHigh = 7,
};

struct FileEntry {
    QString path; // относительный путь с разделителем '/'
    qint64 size = 0;
    int index = 0;     // номер файла в торренте
    qint64 offset = 0; // где файл начинается в общем потоке данных
};

struct TrackerEntry {
    QString url;
    int tier = 0;
    bool operator==(const TrackerEntry &) const = default;
};

// Неизменяемое описание торрента.
struct TorrentMeta {
    TaskId id;
    QString hashV1;
    QString hashV2;
    QString name;
    QString comment;
    QString creator;
    QDateTime created;
    qint64 totalSize = 0;
    int pieceLength = 0;
    int pieceCount = 0;
    int fileCountRaw = 0; // вместе со служебными файлами выравнивания
    bool isPrivate = false;
    bool multiFile = false;
    bool hasMedia = false; // есть видео или музыка, см. Media.h
    QVector<FileEntry> files; // без служебных файлов выравнивания
    QVector<TrackerEntry> trackers;
    QStringList webSeeds;
};
using TorrentMetaPtr = std::shared_ptr<const TorrentMeta>;

// Настройки отдельного торрента (окно «Свойства торрента»).
struct TorrentOptions {
    int downLimit = 0; // байт/с, 0 — без ограничения
    int upLimit = 0;
    int uploadSlots = 0;       // 0 — как в настройках программы
    bool ownGoal = false;      // своя цель раздачи вместо общей; ноль — условие не учитывается
    double ratioGoal = 2.0;
    int seedTimeGoalMin = 0;
    int seedsGoal = 0;
    bool superSeed = false;
    bool dht = true;
    bool pex = true;
    bool lsd = true;
    QString runOnDone; // программа, запускаемая по окончании загрузки
    bool operator==(const TorrentOptions &) const = default;
};

// Что антивирус сказал о загруженных файлах.
struct ScanInfo {
    enum State : int {
        None,    // ещё не проверялись
        Running,
        Clean,
        Threat,
        OnGuard, // за файлами следит другой антивирус, проверить по команде нельзя
        Failed,
    };
    int state = None;
    qint64 at = 0; // секунды Unix
    QString engine;
    QString text; // что найдено или почему не удалось
    bool operator==(const ScanInfo &) const = default;
};

struct TaskInfo {
    TaskId id;
    TorrentMetaPtr meta;
    QString name;
    QString savePath;
    QString label;
    QString hashV1;
    QString hashV2;
    QString comment;

    RunMode mode = RunMode::Running;
    TaskState state = TaskState::Stopped;
    ErrorKind error = ErrorKind::None;
    QString errorText;
    QString reason; // почему задача простаивает — одной фразой
    QString hold;   // остановлена не очередью, а расписанием или лимитом трафика
    bool forced = false;
    bool watching = false; // файл из торрента сейчас смотрят
    bool complete = false; // все выбранные файлы скачаны
    bool isPrivate = false;
    bool online = true; // false — задача известна, но папка недоступна

    qint64 totalSize = 0;   // размер торрента целиком
    qint64 wantedSize = 0;  // размер выбранных файлов
    qint64 wantedDone = 0;
    qint64 totalDone = 0;
    double progress = 0.0; // 0..1 для выбранных файлов; при проверке — ход проверки

    int queuePos = 0; // место среди незавершённых, с единицы; у готовых — 0
    int orderKey = 0; // общий порядок всех задач
    int seedsConnected = 0;
    int seedsKnown = 0;    // сколько адресов сидов известно программе
    int seedsScraped = 0;  // сколько сидов назвал трекер
    int seedsTotal = 0;    // лучшая из этих оценок, для таблицы
    int peersConnected = 0;
    int peersKnown = 0;
    int peersScraped = 0;
    int peersTotal = 0;
    int downRate = 0;
    int upRate = 0;
    int avgDown = 0; // средняя скорость за всё время работы задачи
    int avgUp = 0;
    qint64 downloaded = 0;
    qint64 uploaded = 0;
    qint64 wasted = 0; // принято впустую: повреждённые и повторные данные
    int hashFails = 0;
    double ratio = 0.0;
    qint64 etaSec = -1;

    qint64 addedAt = 0;     // секунды Unix
    qint64 completedAt = 0; // 0 — ещё не завершена
    qint64 activeSec = 0;
    qint64 seedingSec = 0;

    TorrentOptions options;
    ScanInfo scan;

    int fileCount = 0;
    int pieceCount = 0;
    int pieceLength = 0;
    int piecesHave = 0;

    QVector<int> priorities; // по номеру файла в торренте
    QString torrentCopy;     // сохранённая копия .torrent, если включено в настройках

    bool isRunnable() const { return mode == RunMode::Running && error == ErrorKind::None; }
    bool operator==(const TaskInfo &) const = default;
};

struct PeerRow {
    QString address;
    int port = 0;
    QString client;
    QString flags;
    QString flagsHint;
    QString source;
    QString connection;
    int requestsOut = 0; // сколько блоков мы у него заказали
    int requestsIn = 0;  // сколько блоков ждёт от нас он
    double progress = 0;
    int downRate = 0;
    int upRate = 0;
    qint64 downloaded = 0;
    qint64 uploaded = 0;
    bool seed = false;
};

struct TrackerRow {
    QString url;
    int tier = -1;
    QString status;
    QString message; // ответ сервера или текст ошибки
    int seeds = -1;
    int peers = -1;
    int downloads = -1; // сколько раз раздачу скачали, по данным трекера
    qint64 nextAnnounceSec = -1;
    bool failing = false;
    bool working = false;
    bool builtin = false; // DHT, PEX, локальная сеть
};

enum PieceState : char {
    PieceMissing = 0,
    PieceHave = 1,
    PieceActive = 2,
    PieceSkipped = 3,
};

struct DetailsData {
    TaskId id;
    unsigned parts = 0; // какие поля заполнены, см. DetailPart
    QVector<PeerRow> peers;
    QVector<TrackerRow> trackers;
    QVector<qint64> fileDone;      // по номеру файла в торренте
    QVector<int> filePriorities;   // по номеру файла в торренте
    QByteArray pieces;             // PieceState на каждую часть
    QVector<int> availability;     // сколько участников имеют часть
    double distributedCopies = 0;
};

enum DetailPart : unsigned {
    PartPeers = 1u << 0,
    PartTrackers = 1u << 1,
    PartFiles = 1u << 2,
    PartPieces = 1u << 3,
};

struct SessionStats {
    qint64 downRate = 0;
    qint64 upRate = 0;
    qint64 downTotal = 0; // за этот запуск
    qint64 upTotal = 0;
    qint64 uptimeSec = 0;
    // За всё время, вместе с этим запуском
    qint64 allDown = 0;
    qint64 allUp = 0;
    qint64 allUptimeSec = 0;
    int runs = 0;
    int tasksAdded = 0;
    qint64 since = 0; // когда начат подсчёт
    bool dhtEnabled = false;
    int dhtNodes = 0;
    int peers = 0;
    bool listening = false;
    int listenPort = 0;
    QString listenError;
    QString portMapping; // что ответил роутер на просьбу открыть порт
    int downLimit = 0;   // пределы, действующие прямо сейчас (с учётом планировщика)
    int upLimit = 0;
    QString hold;        // почему обмен остановлен для всех: расписание, лимит трафика, нет VPN
    QString adapter;     // подключение, через которое разрешено работать; пусто — через любое
    QStringList adapterAddresses; // его адреса; пусто — сейчас его нет, и обмен стоит
    bool offlimits = false;       // обмен стоит, потому что разрешённой дороги в сеть нет
    QMap<qint64, QPair<qint64, qint64>> days; // юлианский день — принято и отдано вместе со служебным
};

enum class LogLevel : int { Info, Warning, Error };

struct LogLine {
    qint64 time = 0; // мс Unix
    LogLevel level = LogLevel::Info;
    QString text;
};

// Запрос на добавление задачи.
struct AddRequest {
    QByteArray torrentData;  // содержимое .torrent
    quint64 fetchToken = 0;  // либо метаданные, полученные по magnet-ссылке
    QString savePath;
    QVector<int> priorities; // по номеру файла в торренте; пусто — все обычные
    QString label;
    bool start = true;
    bool toTop = false;      // поставить в начало очереди
    bool subfolder = true;   // для нескольких файлов: сохранять в подпапке с именем торрента
    bool skipCheck = false;  // поверить, что файлы в папке уже верны
    QString title;           // своё имя вместо записанного в торренте
    TorrentOptions options;
    std::optional<QVector<TrackerEntry>> trackers; // если изменены до добавления
    std::optional<QStringList> webSeeds;
    bool ownContent = false; // раздача создана из файлов пользователя
};

struct MetaProgress {
    quint64 token = 0;
    int peers = 0;
    int knownPeers = 0;
    int dhtNodes = 0;
    bool dhtEnabled = false;
    QString trackerMessage;
};

// Что именно будет удалено вместе с задачами.
struct DeletePlan {
    struct Item {
        TaskId id;
        QString name;
        QString savePath;
        bool ownContent = false;
        QStringList files;   // полные пути
        QStringList folders; // папки задачи, от глубоких к мелким; удаляются только пустые
    };
    QVector<Item> items;
    int fileCount = 0;
    qint64 totalSize = 0;
    QStringList sharedFiles;  // используются другими задачами — останутся
    QStringList sharedWith;   // имена этих задач
    QStringList unsafeFiles;  // ведут за пределы папки — останутся
    QStringList foreignFiles; // лежали здесь раньше и к задаче не относятся
};

struct DeleteReport {
    int deleted = 0;
    qint64 bytes = 0;
    QStringList failed; // "путь — причина"
    bool toTrash = true;
};

class StreamPipe;

// Файл, открытый для просмотра во время загрузки.
struct StreamInfo {
    QString key; // обозначает этот просмотр в остальных командах
    std::shared_ptr<StreamPipe> pipe; // отсюда читает встроенный плеер
    QString url; // местный адрес для стороннего
    TaskId task;
    int file = -1; // номер файла в торренте
    QString name;
    qint64 size = 0;
    bool busy = false; // открыть пока нельзя: файлы проверяются, нужно повторить позже
};

// Что из этого файла уже загружено и чего ждёт плеер.
struct StreamState {
    QString key;
    TaskId task;
    int file = -1;
    qint64 size = 0;
    qint64 done = 0;                      // байт файла уже есть
    QVector<QPair<qint64, qint64>> ready; // готовые участки: первый байт и следующий за последним
    bool waiting = false;                 // плеер ждёт данных, которых ещё нет
    qint64 readPos = 0;                   // с какого места файла он будет читать дальше
    int speed = 0;                        // с какой скоростью загружается торрент, байт/с
    QString trouble;                      // почему данные не идут, одной фразой
    bool complete() const { return size > 0 && done >= size; }
};

// Сведения о диске, на котором лежит папка.
struct DiskInfo {
    bool rootExists = false;   // диск или сетевой ресурс на месте
    bool folderExists = false; // сама папка существует
    qint64 freeBytes = -1;
    qint64 totalBytes = -1;
};

} // namespace nord

Q_DECLARE_METATYPE(nord::TaskInfo)
Q_DECLARE_METATYPE(nord::DetailsData)
Q_DECLARE_METATYPE(nord::SessionStats)
Q_DECLARE_METATYPE(nord::LogLine)
Q_DECLARE_METATYPE(nord::MetaProgress)
Q_DECLARE_METATYPE(nord::TorrentMetaPtr)
Q_DECLARE_METATYPE(nord::DeletePlan)
Q_DECLARE_METATYPE(nord::DeleteReport)
Q_DECLARE_METATYPE(nord::DiskInfo)
Q_DECLARE_METATYPE(nord::StreamInfo)
Q_DECLARE_METATYPE(nord::StreamState)
