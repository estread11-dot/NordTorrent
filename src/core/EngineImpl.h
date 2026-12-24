#pragma once
// Внутреннее устройство движка. Подключать только из src/core/Engine*.cpp.

#include "core/Engine.h"

#include <QBitArray>
#include <QHostAddress>
#include <QHash>
#include <QSet>
#include <QStringList>
#include <QThreadPool>
#include <QTimer>

#include <atomic>
#include <deque>
#include <map>
#include <unordered_map>

#include "core/Antivirus.h"
#include "core/DiskProbe.h"
#include "core/LtBridge.h"
#include "core/NetAdapters.h"
#include "core/StreamPipe.h"
#include "core/StreamServer.h"

#pragma warning(push, 0)
#include <libtorrent/session.hpp>
#include <libtorrent/settings_pack.hpp>
#include <libtorrent/torrent_handle.hpp>
#include <libtorrent/torrent_status.hpp>
#include <boost/shared_array.hpp>
#pragma warning(pop)

namespace nord {

qint64 nowSec();
qint64 nowMs();
QString normDir(const QString &dir);
QString joinPath(const QString &dir, const QString &rel);
qint64 fileSizeOnDisk(const QString &path); // -1, если файла нет
ErrorKind classifyError(const lt::error_code &ec);
qint64 ratioBase(qint64 downloaded, qint64 done);

inline bool isCheckingState(lt::torrent_status::state_t s)
{
    return s == lt::torrent_status::checking_files || s == lt::torrent_status::checking_resume_data;
}

struct TrackerNote {
    int received = -1;
    QString warning;
};

struct Task {
    TaskId id;
    TorrentMetaPtr meta;
    lt::torrent_handle h;       // недействителен, пока папка недоступна
    lt::add_torrent_params atp; // данные для возобновления, пока задача вне сеанса

    // Сохраняется между запусками
    RunMode mode = RunMode::Running;
    bool forced = false;
    QString label;
    QString savePath;
    qint64 addedAt = 0;
    qint64 completedAt = 0;
    QString title; // имя, заданное пользователем
    TorrentOptions opt;
    bool limitReached = false; // остановлена по достижении цели раздачи
    bool limitWaived = false;  // пользователь запустил её снова: цель раздачи больше не действует
    bool ownContent = false;
    QString torrentCopy; // путь сохранённой копии .torrent
    QSet<int> preexisting; // номера файлов, лежавших в папке до добавления задачи
    bool sidestep = false; // перед возвращением в сеанс обойти чужие файлы, см. sidestepFiles()
    QVector<int> priorities;

    // Текущее состояние
    lt::torrent_status st;
    qint64 stAt = 0;
    bool haveStatus = false;
    bool ltRunning = false; // что мы последним велели libtorrent
    bool ltStopWhenReady = false;
    bool allowed = false; // очередь разрешила работать
    QString waitWhy;      // если не разрешила — почему
    bool watching = false; // качается ради просмотра: вне очереди и по порядку
    QSet<int> hurried;     // части, которым ради просмотра назначали срок
    bool goalMet = false; // цель раздачи достигнута
    int extraSlots = 0;   // см. adjustSlots()
    qint64 scrapedAt = 0;
    int programState = 0; // состояние, о котором знает программа пользователя
    bool checkWanted = false;
    bool moving = false;
    QString movingTo;
    QString resumeMove;      // перенос, который прервали на полпути: куда его нужно довести
    bool runWhenMoved = false; // запустить программу пользователя после переноса
    bool finishPending = false; // загрузка завершена, но ещё не проверена антивирусом и не перенесена
    bool finishing = false;     // этим уже занимаются
    bool scanAgain = false;     // идущая проверка началась раньше, чем загрузились все файлы
    ScanInfo scan;
    bool trustFiles = false;   // «Не проверять хеш»
    bool wasIncomplete = false;
    bool partsDropped = false; // служебный файл частей уже убран
    bool contentSeen = false;  // файлы задачи уже видели на диске: сначала данные копятся в кэше
    bool sourcesStale = false; // снова нужны данные, а сиды уже отключены: см. findSourcesAgain()
    ErrorKind err = ErrorKind::None;
    QString errText;
    qint64 errAt = 0;
    qint64 errClearedMs = 0;
    int autoRetries = 0;
    qint64 runningSince = 0;
    qint64 lastFastAt = 0;
    double smoothDown = 0;
    qint64 wantedSize = 0;
    bool metaDirty = false; // нужно сохранить, даже если libtorrent считает иначе
    qint64 saveRetryAt = 0; // прошлая запись не удалась: когда повторить
    QString removeWhenSaved; // файл автозагрузки: его можно убрать, когда задача точно записана
    int savesPending = 0;
    int trackerCount = 0;
    int hashFails = 0;
    int queuePos = 0; // см. renumber()
    int orderKey = 0;
    QHash<QString, TrackerNote> trackerNotes;
    QString lastTrackerError;
    bool trackerWorking = false;
    std::deque<LogLine> log;
    TaskInfo shown; // последнее, что видел интерфейс

    bool online() const { return h.is_valid(); }
    bool checking() const { return online() && (!haveStatus || isCheckingState(st.state)); }
    bool noneWanted() const { return wantedSize == 0 && meta->totalSize > 0; }
    bool complete() const
    {
        if (!online() || checking())
            return completedAt > 0;
        // Второе условие отсекает снимок, сделанный до выбора дополнительных файлов.
        return st.is_finished && st.total_wanted >= wantedSize && !noneWanted();
    }
    bool hasData() const
    {
        return online() && haveStatus && !checking() ? st.total_done > 0 : (completedAt > 0 || atp.have_pieces.count() > 0);
    }
    qint64 bytesLeft() const
    {
        return online() && haveStatus && !checking() ? std::max<qint64>(0, st.total_wanted - st.total_wanted_done) : 0;
    }
    // После этого libtorrent проверит файлы заново.
    void forgetPieces()
    {
        atp.have_pieces.clear();
        atp.verified_pieces.clear();
        atp.unfinished_pieces.clear();
    }
    void recountWanted();
    void applyTitle(); // подставляет в описание имя, заданное пользователем
};

// Временная задача, которая по magnet-ссылке получает только описание раздачи.
struct Fetch {
    quint64 token = 0;
    lt::torrent_handle h;
    lt::add_torrent_params atp;
    bool ready = false;
    QString trackerMessage;
};

// Файлы, которые не выбраны, а в папке уже лежат чужие с теми же именами, получают в торренте другое
// имя. Возвращает их номера. См. EngineCommands.cpp.
QVector<int> sidestepFiles(Task &t, const QString &folder);

struct Engine::Impl {
    // Файл, который сейчас смотрят. Номера частей — общие для торрента.
    struct Stream final : StreamSource {
        Impl *d = nullptr;
        QString key;
        quint64 token = 0; // с которым просмотр попросили открыть
        TaskId task;
        FileEntry file;
        int pieceLength = 0;
        std::shared_ptr<StreamPipe> pipe; // у встроенного плеера; сторонний читает через StreamServer
        bool external() const { return !pipe; }
        bool active = false; // торрент качается ради этого просмотра
        qint64 usedAt = 0;   // когда просили данные, мс
        qint64 pos = 0;      // место, до которого дочитал плеер
        int focus = -1;      // с этой части торрент загружается по порядку
        enum { NotRead, Reading, Read } index = NotRead; // заглядывал ли плеер в оглавление в конце файла
        int failures = 0;
        QList<QPair<qint64, qint64>> flow; // когда и сколько байт торрента было загружено, за последние секунды
        int speed = 0;                     // байт/с

        struct Piece {
            boost::shared_array<char> data;
            int size = 0;
        };
        QHash<int, Piece> cache;
        QList<int> recent; // порядок обращений: давние впереди
        QHash<int, int> asked; // каких частей ждём и сколько ответов на каждую ещё придёт
        QSet<int> urgent;  // недостающие части, которым назначен срок
        QBitArray have;    // счёт от firstPiece()

        int firstPiece() const { return int(file.offset / pieceLength); }
        int lastPiece() const { return int((file.offset + file.size - 1) / pieceLength); }
        int pieceAt(qint64 at) const { return int((file.offset + std::clamp<qint64>(at, 0, file.size - 1)) / pieceLength); }
        bool has(int piece) const { return have.testBit(piece - firstPiece()); }
        bool complete() const { return have.count(true) == have.size(); }

        qint64 size() const override { return file.size; }
        QByteArray type() const override;
        QByteArrayView read(quint64 reader, qint64 at) override;
    };
    // Небольшой файл, который интерфейс попросил прочитать целиком.
    struct Reading {
        quint64 token = 0;
        TaskId task;
        FileEntry file;
        QSet<int> need;
        QByteArray data;
        int failures = 0;
    };

    Engine *q;
    Profile profile;
    Settings settings;

    std::unique_ptr<lt::session> ses;
    std::unordered_map<QString, std::unique_ptr<Task>> tasks;
    QStringList order; // очередь: сюда входят все задачи
    std::unordered_map<std::uint32_t, Task *> byHandle;
    std::map<quint64, std::unique_ptr<Fetch>> fetches;
    std::unordered_map<std::uint32_t, Fetch *> fetchByHandle;

    QTimer *tick = nullptr;
    DiskProbe *probe = nullptr;
    QHash<QString, DiskInfo> disks;
    QStringList extraDisks;
    std::atomic<bool> alertsPosted{false};
    bool schedulePending = false;
    bool closing = false;
    bool quiet = false;
    int ticks = 0;
    int savesOutstanding = 0;
    int maxFail = 3; // см. findSourcesAgain()

    SessionStats stats;
    struct {
        qint64 down = 0, up = 0, uptime = 0, since = 0;
        int runs = 0, added = 0;
    } totals; // накоплено прошлыми запусками
    qint64 startedAt = 0;
    int appliedDown = -1, appliedUp = -1; // см. applyLimits()
    enum class Hold { None, Downloads, All } hold = Hold::None; // см. updateHold()
    bool holdForced = false;  // действует и на задачи, запущенные принудительно
    QString holdShort;
    bool dhtOff = false;      // DHT выключен на время остановки по расписанию
    qint64 lastRecv = 0, lastSent = 0; // весь трафик на прошлом шаге
    bool watchBusy = false;
    QHash<QString, qint64> watchSkipped; // файлы автозагрузки, которые не удалось разобрать
    int metricDhtNodes = -1;
    int metricRecv = -1;
    int metricSent = -1;
    QVector<int> metricAllRecv, metricAllSent;

    QString watched;
    unsigned watchedParts = 0;

    QThreadPool scanPool; // по одной проверке за раз
    std::atomic_bool scanCancel{false};

    net::Adapter bound;        // подключение, через которое идёт обмен; без имени — его сейчас нет
    bool sessionPaused = false;
    bool proxyAstray = false; // к прокси Windows пошла бы в обход выбранного подключения
    QString proxyHost;        // чьи адреса в proxyAt
    QList<QHostAddress> proxyAt;
    std::unique_ptr<net::Watcher> netWatcher;
    std::atomic_bool netChanged{false};

    StreamServer *server = nullptr;
    QTimer *streamTick = nullptr;
    std::map<QString, std::unique_ptr<Stream>> streams;
    std::vector<std::unique_ptr<Reading>> readings;

    Impl(Engine *e, const Profile &p, const Settings &s) : q(e), profile(p), settings(s) { scanPool.setMaxThreadCount(1); }

    Task *find(const QString &id)
    {
        const auto it = tasks.find(id);
        return it == tasks.end() ? nullptr : it->second.get();
    }
    Task *find(const lt::torrent_handle &h)
    {
        const auto it = byHandle.find(h.id());
        return it == byHandle.end() ? nullptr : it->second;
    }
    Fetch *findFetch(const lt::torrent_handle &h)
    {
        const auto it = fetchByHandle.find(h.id());
        return it == fetchByHandle.end() ? nullptr : it->second;
    }
    Task *findByHashes(const QString &v1, const QString &v2)
    {
        for (auto &[id, t] : tasks)
            if ((!v1.isEmpty() && t->meta->hashV1 == v1) || (!v2.isEmpty() && t->meta->hashV2 == v2))
                return t.get();
        return nullptr;
    }
    QVector<Task *> resolve(const QStringList &ids)
    {
        QVector<Task *> out;
        for (const QString &id : ids)
            if (Task *t = find(id))
                out.push_back(t);
        return out;
    }
    QStringList relPaths(const Task &t) const
    {
        QStringList out;
        out.reserve(t.meta->files.size() + 1);
        for (const FileEntry &f : t.meta->files)
            out.push_back(f.path);
        out.push_back(partsFile(t));
        return out;
    }
    // Служебный скрытый файл, где libtorrent хранит куски невыбранных файлов.
    QString partsFile(const Task &t) const
    {
        return QLatin1Char('.') + bridge::hexOf(t.atp.ti->info_hashes().get_best()) + QStringLiteral(".parts");
    }
    void dropPartsFile(Task &t);
    std::vector<lt::download_priority_t> ltPriorities(const QVector<int> &p) const
    {
        std::vector<lt::download_priority_t> out;
        out.reserve(size_t(p.size()));
        for (int v : p)
            out.push_back(lt::download_priority_t(std::uint8_t(std::clamp(v, 0, 7))));
        return out;
    }

    void log(Task &t, LogLevel level, const QString &text);

    lt::settings_pack buildPack() const;
    bool dhtWorks() const;
    bool held(const Task &t) const;
    bool needsData(const Task &t) const;
    void applyPeerClasses();
    lt::torrent_flags_t sourceFlags(const Task &t) const; // какие способы поиска участников запрещены
    void applyOptions(Task &t);
    int programState(const Task &t) const;
    void runProgram(Task &t, const QString &command, int previous = 0);
    void runOnDone(Task &t);
    void startSession();
    void loadTasks(QStringList &problems);
    bool bringOnline(Task &t, QString *error);
    void takeOffline(Task &t);
    void returnOnline(Task &t); // то и другое сразу
    void handleAlerts();
    void handleAlert(lt::alert *a);
    void finishFetch(Fetch &f, lt::add_torrent_params &&params);
    void onTick();

    void save(Task &t, bool force);
    void writeTask(Task &t, const lt::add_torrent_params &atp);
    void saveOrder();
    void saveDht();

    void setError(Task &t, ErrorKind kind, const QString &text);
    void clearError(Task &t);
    bool preflight(Task &t);
    bool contentPresent(const Task &t) const;
    bool fitsOnDisk(const Task &t, qint64 free, qint64 *need) const;

    void scheduleSoon();
    void schedule();
    void renumber(); // номера в очереди после любых перестановок
    void setRunning(Task &t, bool run, bool stopWhenReady = false);
    void acceptStatus(Task &t, lt::torrent_status &&st);
    void checkGoal(Task &t);
    bool goalMet(const Task &t) const;
    void updateHold();
    void checkAdapter();
    void reconnect(); // закрывает все соединения и устанавливает их заново
    int reconnects = 0;
    bool adapterMissing() const { return !settings.bindAdapter.isEmpty() && bound.name.isEmpty(); }
    // Разрешённой дороги в сеть сейчас нет: ни слушать, ни соединяться нельзя.
    bool offlimits() const { return adapterMissing() || proxyAstray; }
    bool proxyWithin(const net::Adapter &via);
    std::pair<qint64, qint64> trafficFor(int days) const;
    int slotsFor(const Task &t) const;
    void adjustSlots();
    void scrapeIdle();
    void onCompleted(Task &t);
    void afterCompleted(const QString &id);
    void startScan(Task &t);
    void scanDone(const QString &id, const antivirus::Result &r);
    void finishCompleted(Task &t);
    QString doneFolder(const Task &t) const;
    QString addTask(const AddRequest &request, QString *id, bool *duplicate); // возвращает текст ошибки
    void keepTorrentCopy(Task &t, const QByteArray &data);
    void scanWatchFolder();
    void loadFromWatchFolder(const QVector<std::pair<QString, QByteArray>> &found);
    void loadTotals();
    void saveTotals();
    void fillTotals();
    void applyLimits(bool force = false);
    void findSourcesAgain(Task &t);

    QVector<StreamServer::Reader> readersOf(const Stream &s) const;
    void feedPipe(Stream &s);
    void wantFile(Task &t, int file);
    void askPiece(Stream &s, int piece);
    void orderPiece(Task &t, Stream &s, int piece);
    void pieceRead(Task &t, int piece, const boost::shared_array<char> &data, int size, const lt::error_code &ec);
    void planStream(Stream &s);
    void recallPieces(Task &t, Stream &s);
    void restorePriorities(Task &t, const QSet<int> &pieces);
    void tickStreams();
    void refreshStream(Stream &s, const Task &t) const;
    StreamState stateOf(const Stream &s, Task &t) const;
    void updateWatching(Task &t);
    void dropStream(QString key, const QString &why); // ключ — копия: оригинал может исчезнуть вместе с просмотром
    void dropStreamsOf(const Task &t, const QString &why);
    void dropReadings(const TaskId &id);
    int piecePriority(const Task &t, int piece) const;

    static double s_progress(const lt::torrent_status &s);
    TaskInfo describe(Task &t);
    QString reasonFor(const Task &t, const TaskInfo &i) const;
    void publish(); // отправляет интерфейсу изменившиеся задачи
    void publishDetails();
    void updateProbeTargets();
    void onDisks(const QHash<QString, DiskInfo> &result);
};

} // namespace nord
