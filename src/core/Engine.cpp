#include "core/EngineImpl.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHostInfo>
#include <QThread>
#include <QThreadPool>

#include <algorithm>
#include <cmath>
#include <utility>

#include "core/Advanced.h"
#include "core/AtomicFile.h"
#include "core/Format.h"
#include "core/Log.h"
#include "core/PathGuard.h"
#include "core/Redact.h"
#include "core/TorrentMeta.h"
#include "core/Version.h"

#pragma warning(push, 0)
#include <libtorrent/alert_types.hpp>
#include <libtorrent/bdecode.hpp>
#include <libtorrent/bencode.hpp>
#include <libtorrent/fingerprint.hpp>
#include <libtorrent/ip_filter.hpp>
#include <libtorrent/load_torrent.hpp>
#include <libtorrent/pread_disk_io.hpp>
#include <libtorrent/read_resume_data.hpp>
#include <libtorrent/session_params.hpp>
#include <libtorrent/session_stats.hpp>
#include <libtorrent/write_resume_data.hpp>
#pragma warning(pop)

#include <windows.h>

namespace nord {

using bridge::qs;
using bridge::ss;

namespace {

constexpr int kMaxParallelChecks = 1;
constexpr int kLogLinesPerTask = 400;
constexpr int kSaveEverySec = 45;
constexpr int kSaveRetrySec = 30;
constexpr int kSlowGraceSec = 60;
constexpr int kSlowRate = 1024;
constexpr qint64 kReserveBytes = 24LL * 1024 * 1024; // столько места на диске не занимаем никогда

int dictInt(const lt::bdecode_node &n, const char *key, int def) { return int(n.dict_find_int_value(key, def)); }

// Размер дискового кэша, если пользователь не задал свой: 1/128 памяти, но в разумных границах.
int autoCacheMb()
{
    MEMORYSTATUSEX m{sizeof m};
    return GlobalMemoryStatusEx(&m) ? int(std::clamp<qint64>(qint64(m.ullTotalPhys >> 27), 32, 256)) : 64;
}

// Сколько секунд пользователь не трогал мышь и клавиатуру.
qint64 idleSeconds()
{
    LASTINPUTINFO i{sizeof i};
    return GetLastInputInfo(&i) ? (GetTickCount() - i.dwTime) / 1000 : INT_MAX;
}

} // namespace

// ---------------------------------------------------------------- Общие помощники

qint64 nowSec() { return QDateTime::currentSecsSinceEpoch(); }
qint64 nowMs() { return QDateTime::currentMSecsSinceEpoch(); }

QString normDir(const QString &dir)
{
    QString p = QDir::fromNativeSeparators(dir.trimmed());
    if (p.startsWith(QLatin1String("//?/UNC/"), Qt::CaseInsensitive))
        p = QStringLiteral("//") + p.mid(8);
    else if (p.startsWith(QLatin1String("//?/")))
        p = p.mid(4);
    p = QDir::cleanPath(p);
    if (p.size() == 2 && p.at(1) == QLatin1Char(':'))
        p += QLatin1Char('/');
    return p;
}

QString joinPath(const QString &dir, const QString &rel)
{
    return dir.endsWith(QLatin1Char('/')) ? dir + rel : dir + QLatin1Char('/') + rel;
}

qint64 fileSizeOnDisk(const QString &p)
{
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(paths::native(p).c_str(), GetFileExInfoStandard, &d) || (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        return -1;
    return (qint64(d.nFileSizeHigh) << 32) | d.nFileSizeLow;
}

ErrorKind classifyError(const lt::error_code &ec)
{
    if (ec == boost::system::errc::no_space_on_device)
        return ErrorKind::NoSpace;
    if (ec.category() == boost::system::system_category()) {
        switch (ec.value()) {
        case ERROR_DISK_FULL:
        case ERROR_HANDLE_DISK_FULL:
        case ERROR_DISK_QUOTA_EXCEEDED:
            return ErrorKind::NoSpace;
        case ERROR_VIRUS_INFECTED:
        case ERROR_VIRUS_DELETED:
            return ErrorKind::Threat;
        case ERROR_ACCESS_DENIED:
        case ERROR_WRITE_PROTECT:
        case ERROR_PRIVILEGE_NOT_HELD:
        case ERROR_SHARING_VIOLATION:
        case ERROR_LOCK_VIOLATION:
            return ErrorKind::AccessDenied;
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND:
        case ERROR_INVALID_DRIVE:
        case ERROR_NOT_READY:
        case ERROR_DEV_NOT_EXIST:
        case ERROR_BAD_NETPATH:
        case ERROR_BAD_NET_NAME:
        case ERROR_NETNAME_DELETED:
        case ERROR_NETWORK_UNREACHABLE:
        case ERROR_DEVICE_NOT_CONNECTED:
        case ERROR_NO_SUCH_DEVICE:
        case ERROR_DEVICE_REMOVED:
        case ERROR_FILE_INVALID:
        case ERROR_NO_MEDIA_IN_DRIVE:
        case ERROR_WRONG_DISK:
        case ERROR_UNRECOGNIZED_VOLUME:
            return ErrorKind::MissingFolder;
        default: break;
        }
    }
    if (ec == boost::system::errc::no_such_file_or_directory)
        return ErrorKind::MissingFolder;
    if (ec == boost::system::errc::permission_denied || ec == boost::system::errc::operation_not_permitted)
        return ErrorKind::AccessDenied;
    return ErrorKind::Other;
}

qint64 ratioBase(qint64 downloaded, qint64 done)
{
    // Для собственных раздач и данных, скачанных другим клиентом, отсчёт ведётся от размера данных.
    return downloaded < done / 100 ? done : downloaded;
}

void Task::applyTitle()
{
    if (title.isEmpty() || title == meta->name)
        return;
    auto m = std::make_shared<TorrentMeta>(*meta);
    m->name = title;
    meta = std::move(m);
}

void Task::recountWanted()
{
    wantedSize = 0;
    for (const FileEntry &f : meta->files)
        if (priorities.value(f.index, PrioNormal) > 0)
            wantedSize += f.size;
}

Engine::Engine(const Profile &profile, const Settings &settings) : d(std::make_unique<Impl>(this, profile, settings))
{
    qRegisterMetaType<QVector<nord::TaskInfo>>();
    qRegisterMetaType<nord::SessionStats>();
    qRegisterMetaType<nord::DetailsData>();
    qRegisterMetaType<nord::MetaProgress>();
    qRegisterMetaType<nord::TorrentMetaPtr>();
    qRegisterMetaType<nord::DeletePlan>();
    qRegisterMetaType<nord::DeleteReport>();
    qRegisterMetaType<nord::LogLine>();
    qRegisterMetaType<QVector<nord::LogLine>>();
    qRegisterMetaType<QVector<nord::TrackerEntry>>();
    qRegisterMetaType<QHash<QString, nord::DiskInfo>>();
    qRegisterMetaType<nord::StreamInfo>();
    qRegisterMetaType<nord::StreamState>();
}

Engine::~Engine() = default;

void Engine::Impl::log(Task &t, LogLevel level, const QString &text)
{
    const LogLine line{nowMs(), level, text};
    if (!t.log.empty() && t.log.back().text == text && line.time - t.log.back().time < 2000)
        return; // одинаковые сообщения подряд
    t.log.push_back(line);
    while (t.log.size() > kLogLinesPerTask)
        t.log.pop_front();
    Log::instance().write(level, QStringLiteral("[%1] %2").arg(t.meta->name.left(60), text));
    emit q->logAppended(t.id, line);
}

// ---------------------------------------------------------------- Сеанс

// DHT работает по UDP, а его из всех прокси пропускает только SOCKS5.
bool Engine::Impl::dhtWorks() const
{
    // Без выбранного подключения DHT тоже молчит: даже адреса его узлов узнавать было бы лишним.
    return settings.dht && !dhtOff && !offlimits() && (!settings.proxied() || settings.proxyType == Settings::ProxySocks5);
}

lt::settings_pack Engine::Impl::buildPack() const
{
    using sp = lt::settings_pack;
    sp p;
    p.set_str(sp::user_agent, "NordTorrent/" NORD_VERSION " libtorrent/" + std::string(lt::version()));
    p.set_str(sp::peer_fingerprint, lt::generate_fingerprint("NT", NORD_VERSION_MAJOR, NORD_VERSION_MINOR, NORD_VERSION_PATCH, 0));
    p.set_int(sp::alert_mask, int(static_cast<std::uint32_t>(lt::alert_category::error | lt::alert_category::status
                                                             | lt::alert_category::storage | lt::alert_category::tracker
                                                             | lt::alert_category::port_mapping)));
    p.set_int(sp::alert_queue_size, 20000);

    const std::string port = std::to_string(settings.port);
    std::string listen, outgoing = ss(settings.bindAddress);
    if (!settings.bindAdapter.isEmpty()) {
        // Только через выбранное подключение. Пока его нет, не слушаем ничего, а исходящим
        // соединениям указываем устройство, которого не существует: в обход не уйдёт ни одно.
        const bool ip = !bound.device.startsWith(QLatin1Char('{'));
        listen = offlimits() ? std::string() : (ip && bound.device.contains(QLatin1Char(':')) ? "[" + ss(bound.device) + "]" : ss(bound.device)) + ":" + port;
        outgoing = offlimits() ? std::string("{00000000-0000-0000-0000-000000000000}") : ss(bound.device);
    } else if (settings.bindAddress.isEmpty())
        listen = "0.0.0.0:" + port + ",[::]:" + port;
    else if (settings.bindAddress.contains(QLatin1Char(':')))
        listen = "[" + ss(settings.bindAddress) + "]:" + port;
    else
        listen = ss(settings.bindAddress) + ":" + port;
    p.set_str(sp::listen_interfaces, listen);
    p.set_str(sp::outgoing_interfaces, outgoing);

    // Прокси. Через SOCKS5 идёт и UDP; остальным прокси доступны только TCP-соединения,
    // а лишнее libtorrent не выпускает в обход — просто не отправляет.
    const bool proxied = settings.proxied();
    const bool hidden = proxied && (settings.proxyNoLeaks || settings.proxyStrict);
    const bool peersProxied = settings.proxyPeers || settings.proxyStrict;
    int proxy = sp::none;
    if (proxied && !offlimits()) { // без выбранного подключения не обращаемся и к прокси
        const bool login = settings.proxyAuth && !settings.proxyUser.isEmpty();
        proxy = settings.proxyType == Settings::ProxySocks4   ? int(sp::socks4)
                : settings.proxyType == Settings::ProxySocks5 ? int(login ? sp::socks5_pw : sp::socks5)
                                                              : int(login ? sp::http_pw : sp::http);
        p.set_str(sp::proxy_hostname, ss(settings.proxyHost));
        p.set_int(sp::proxy_port, settings.proxyPort);
        p.set_str(sp::proxy_username, settings.proxyAuth ? ss(settings.proxyUser) : std::string());
        p.set_str(sp::proxy_password, settings.proxyAuth ? ss(settings.proxyPassword) : std::string());
    }
    p.set_int(sp::proxy_type, proxy);
    p.set_bool(sp::proxy_hostnames, settings.proxyHostnames || settings.proxyNoLocalDns);
    p.set_bool(sp::proxy_peer_connections, peersProxied);
    p.set_bool(sp::proxy_tracker_connections, true);
    p.set_bool(sp::anonymous_mode, proxied && settings.proxyNoLeaks);
    p.set_str(sp::announce_ip, hidden ? std::string() : ss(settings.announceIp));

    p.set_bool(sp::enable_upnp, settings.upnp && !(proxied && peersProxied));
    p.set_bool(sp::enable_natpmp, settings.natpmp && !(proxied && peersProxied));
    p.set_bool(sp::enable_dht, dhtWorks());
    p.set_bool(sp::enable_lsd, settings.lsd && !hidden);
    if (!settings.dhtBootstrap.isEmpty()) {
        // Изолированная проверка: только указанные узлы, все на одном компьютере.
        p.set_str(sp::dht_bootstrap_nodes, ss(settings.dhtBootstrap));
        p.set_bool(sp::dht_restrict_routing_ips, false);
        p.set_bool(sp::dht_restrict_search_ips, false);
        p.set_bool(sp::dht_ignore_dark_internet, false);
    } else {
        // Имена узлов libtorrent выясняет сам, поэтому при запрете местных DNS-запросов их нет.
        p.set_str(sp::dht_bootstrap_nodes, proxied && settings.proxyNoLocalDns
                      ? std::string()
                      : "dht.libtorrent.org:25401,router.bittorrent.com:6881,dht.transmissionbt.com:6881,router.utorrent.com:6881");
        p.set_bool(sp::dht_restrict_routing_ips, true);
        p.set_bool(sp::dht_restrict_search_ips, true);
        p.set_bool(sp::dht_ignore_dark_internet, true);
    }

    p.set_int(sp::connections_limit, settings.maxConnections);
    p.set_bool(sp::rate_limit_ip_overhead, settings.limitOverhead);
    p.set_bool(sp::enable_outgoing_utp, settings.utp);
    p.set_bool(sp::enable_incoming_utp, settings.utp);

    // Очередью управляет сама программа, см. schedule().
    p.set_int(sp::active_limit, 100000);
    p.set_int(sp::active_tracker_limit, 100000);
    p.set_int(sp::active_dht_limit, 100000);
    p.set_int(sp::active_lsd_limit, 100000);

    const int policy = settings.encryption == 0 ? int(sp::pe_disabled) : (settings.encryption == 2 ? int(sp::pe_forced) : int(sp::pe_enabled));
    p.set_int(sp::out_enc_policy, policy);
    p.set_int(sp::in_enc_policy, settings.plainIncoming ? int(sp::pe_enabled) : int(sp::pe_forced));
    p.set_int(sp::allowed_enc_level, settings.encryption == 2 && !settings.plainIncoming ? int(sp::pe_rc4) : int(sp::pe_both));

    p.set_bool(sp::allow_idna, true); // трекеры на кириллических доменах
    p.set_int(sp::stop_tracker_timeout, 3);
    p.set_int(sp::min_reconnect_time, 10);
    p.set_int(sp::max_failcount, maxFail);
    p.set_int(sp::hashing_threads, settings.hashThreads > 0 ? settings.hashThreads : std::clamp(QThread::idealThreadCount() / 4, 1, 4));
    p.set_int(sp::aio_threads, settings.diskThreads);
    p.set_int(sp::file_pool_size, settings.openFiles);
    p.set_int(sp::max_queued_disk_bytes, (settings.cacheOn ? settings.cacheMb : autoCacheMb()) * 1024 * 1024);
    for (const AdvancedOption &o : advancedOptions()) {
        const int id = lt::setting_by_name(o.setting), v = advancedValue(settings.advanced, o);
        if (id >= 0)
            o.kind == AdvancedOption::Bool ? p.set_bool(id, v != 0) : p.set_int(id, v);
    }
    // Опрашиваем каждый указанный трекер, как бы они ни были сгруппированы.
    p.set_bool(sp::announce_to_all_tiers, p.get_bool(sp::announce_to_all_trackers));
    return p;
}

void Engine::Impl::applyPeerClasses()
{
    // libtorrent по умолчанию не ограничивает скорость в локальной сети.
    // Пользователь ждёт, что лимит действует всегда, поэтому это настраивается.
    const auto addr = [](const char *s) { return lt::make_address(s); };
    const std::uint32_t global = 1u << static_cast<std::uint32_t>(lt::session::global_peer_class_id);
    const std::uint32_t local = 1u << static_cast<std::uint32_t>(lt::session::local_peer_class_id);
    lt::ip_filter f;
    f.add_rule(addr("0.0.0.0"), addr("255.255.255.255"), global);
    f.add_rule(addr("::"), addr("ffff:ffff:ffff:ffff:ffff:ffff:ffff:ffff"), global);
    if (!settings.limitLocalPeers) {
        f.add_rule(addr("10.0.0.0"), addr("10.255.255.255"), local);
        f.add_rule(addr("172.16.0.0"), addr("172.31.255.255"), local);
        f.add_rule(addr("192.168.0.0"), addr("192.168.255.255"), local);
        f.add_rule(addr("169.254.0.0"), addr("169.254.255.255"), local);
        f.add_rule(addr("127.0.0.0"), addr("127.255.255.255"), local);
        f.add_rule(addr("fc00::"), addr("fdff:ffff:ffff:ffff:ffff:ffff:ffff:ffff"), local);
        f.add_rule(addr("fe80::"), addr("febf:ffff:ffff:ffff:ffff:ffff:ffff:ffff"), local);
        f.add_rule(addr("::1"), addr("::1"), local);
    }
    ses->set_peer_class_filter(f);

    lt::peer_class_type_filter byType = ses->get_peer_class_type_filter();
    for (const auto socket : {lt::peer_class_type_filter::utp_socket, lt::peer_class_type_filter::ssl_utp_socket})
        settings.limitUtp ? byType.allow(socket, lt::session::global_peer_class_id) : byType.disallow(socket, lt::session::global_peer_class_id);
    ses->set_peer_class_type_filter(byType);
}

void Engine::Impl::startSession()
{
    lt::session_params params;
    QFile dht(profile.sessionFile());
    if (dht.open(QIODevice::ReadOnly)) {
        const QByteArray data = dht.readAll();
        try {
            params = lt::read_session_params(lt::span<const char>(data.constData(), data.size()), lt::session_handle::save_dht_state);
        } catch (const std::exception &) {
            params = lt::session_params(); // повреждённый список узлов не страшен: он соберётся заново
        }
    }
    params.settings = buildPack();
    params.disk_io_constructor = lt::pread_disk_io_constructor;
    ses = std::make_unique<lt::session>(std::move(params));
    applyPeerClasses();

    metricDhtNodes = lt::find_metric_idx("dht.dht_nodes");
    metricRecv = lt::find_metric_idx("net.recv_payload_bytes");
    metricSent = lt::find_metric_idx("net.sent_payload_bytes");
    metricAllRecv = {lt::find_metric_idx("net.recv_bytes"), lt::find_metric_idx("net.recv_ip_overhead_bytes")};
    metricAllSent = {lt::find_metric_idx("net.sent_bytes"), lt::find_metric_idx("net.sent_ip_overhead_bytes")};

    ses->set_alert_notify([this] {
        // Вызывается из сетевого потока libtorrent.
        if (!alertsPosted.exchange(true))
            QMetaObject::invokeMethod(q, [this] { handleAlerts(); }, Qt::QueuedConnection);
    });
}

void Engine::start()
{
    for (const QString &dir : {d->profile.dir, d->profile.tasksDir(), d->profile.metadataDir()})
        QDir().mkpath(dir);

    const bool unclean = QFile::exists(d->profile.runningMarker());
    {
        QFile marker(d->profile.runningMarker());
        if (marker.open(QIODevice::WriteOnly))
            marker.write(QByteArray::number(QCoreApplication::applicationPid()));
    }

    QStringList problems;
    d->loadTotals();
    if (!d->settings.bindAdapter.isEmpty())
        d->bound = net::adapterNamed(d->settings.bindAdapter);
    d->proxyAstray = !d->bound.name.isEmpty() && d->settings.proxied() && !d->proxyWithin(d->bound);
    d->updateHold();
    d->startSession();
    d->checkAdapter();
    d->applyLimits(true);
    logInfo(QStringLiteral("Запуск NordTorrent %1, порт %2").arg(QStringLiteral(NORD_VERSION)).arg(d->settings.port));

    d->loadTasks(problems);
    QSet<QString> suspicious;
    if (unclean) {
        // Прошлый раз программа завершилась не по своей воле. Последние части могли
        // не попасть на диск, поэтому незаконченные загрузки сверяем с хешами.
        for (auto &[id, t] : d->tasks) {
            if (t->completedAt == 0 && t->mode == RunMode::Running)
                suspicious.insert(id);
        }
        logWarn(QStringLiteral("Прошлый запуск завершился аварийно, перепроверяется задач: %1").arg(suspicious.size()));
        if (!suspicious.isEmpty())
            problems << QStringLiteral("Прошлый запуск завершился аварийно. Незаконченные загрузки перепроверяются: %1.").arg(suspicious.size());
    }

    QVector<TaskInfo> list;
    d->quiet = true; // о неполадках расскажет сам список, без россыпи уведомлений
    for (const QString &id : std::as_const(d->order)) {
        Task &t = *d->find(id);
        QString error;
        const bool distrust = suspicious.contains(id);
        if (distrust)
            t.forgetPieces();
        if (!d->bringOnline(t, &error) && t.err == ErrorKind::None)
            d->setError(t, ErrorKind::Other, error);
        if (distrust)
            d->log(t, LogLevel::Warning, QStringLiteral("Программа была закрыта аварийно — данные сверяются с хешами"));
    }
    d->renumber();
    for (const QString &id : std::as_const(d->order)) {
        Task &t = *d->find(id);
        t.shown = d->describe(t);
        list.push_back(t.shown);
    }
    d->quiet = false;
    if (!list.isEmpty())
        emit tasksAdded(list);

    d->probe = new DiskProbe(this);
    connect(d->probe, &DiskProbe::probed, this, [this](const QHash<QString, DiskInfo> &r) { d->onDisks(r); });
    d->updateProbeTargets();
    d->probe->start(QThread::LowPriority);

    d->tick = new QTimer(this);
    d->tick->setInterval(1000);
    connect(d->tick, &QTimer::timeout, this, [this] { d->onTick(); });
    d->tick->start();
    d->netWatcher = std::make_unique<net::Watcher>([this] { // не ждём следующей секунды
        if (!d->netChanged.exchange(true))
            post([](Engine &e) {
                e.d->netChanged = false;
                if (!e.d->closing && !e.d->settings.bindAdapter.isEmpty())
                    e.d->checkAdapter();
            });
    });
    d->scheduleSoon();
    emit started(problems);
}

static bool hasFilesAt(const Task &t, const QString &folder)
{
    return std::any_of(t.meta->files.begin(), t.meta->files.end(), [&](const FileEntry &f) { return fileSizeOnDisk(joinPath(folder, f.path)) >= 0; });
}

void Engine::Impl::loadTasks(QStringList &problems)
{
    QHash<QString, int> saved;
    QFile orderFile(profile.dir + QStringLiteral("/queue.txt"));
    if (orderFile.open(QIODevice::ReadOnly)) {
        int n = 0;
        for (const QByteArray &line : orderFile.readAll().split('\n'))
            if (!line.trimmed().isEmpty())
                saved.insert(QString::fromLatin1(line.trimmed()), n++);
    }

    QDir dir(profile.tasksDir());
    QSet<QString> names;
    for (const QString &f : dir.entryList({QStringLiteral("*.task"), QStringLiteral("*.task.bak")}, QDir::Files))
        names.insert(f.endsWith(QLatin1String(".bak")) ? f.chopped(4) : f);

    for (const QString &name : std::as_const(names)) {
        const QString path = dir.filePath(name);
        auto t = std::make_unique<Task>();
        QString movingTo;
        bool seen = false;
        const auto decode = [&](const QByteArray &data) {
            lt::error_code ec;
            lt::bdecode_node root;
            if (lt::bdecode(data.constData(), data.constData() + data.size(), root, ec) != 0)
                return false;
            try {
                t->atp = lt::read_resume_data(root, ec);
            } catch (const std::exception &) {
                return false;
            }
            if (ec || !t->atp.ti)
                return false;
            bridge::applySafeNames(t->atp);
            t->meta = bridge::metaOf(t->atp);
            if (!t->meta)
                return false;
            if (const lt::bdecode_node n = root.dict_find_dict("nord")) {
                t->mode = RunMode(std::clamp(dictInt(n, "mode", 0), 0, 2));
                t->forced = dictInt(n, "forced", 0);
                t->label = qs(n.dict_find_string_value("label"));
                t->addedAt = n.dict_find_int_value("added", 0);
                t->completedAt = n.dict_find_int_value("completed", 0);
                t->title = qs(n.dict_find_string_value("title"));
                TorrentOptions &o = t->opt;
                o.downLimit = std::max(0, dictInt(n, "down_limit", 0));
                o.upLimit = std::max(0, dictInt(n, "up_limit", 0));
                o.uploadSlots = std::max(0, dictInt(n, "slots", 0));
                o.ownGoal = dictInt(n, "own_goal", 0);
                o.ratioGoal = std::max(0, dictInt(n, "goal_ratio", 2000)) / 1000.0;
                o.seedTimeGoalMin = std::max(0, dictInt(n, "goal_time", 0));
                o.seedsGoal = std::max(0, dictInt(n, "goal_seeds", 0));
                o.superSeed = dictInt(n, "super_seed", 0);
                o.dht = dictInt(n, "dht", 1);
                o.pex = dictInt(n, "pex", 1);
                o.lsd = dictInt(n, "lsd", 1);
                o.runOnDone = qs(n.dict_find_string_value("run"));
                t->limitReached = dictInt(n, "limit_reached", 0);
                t->limitWaived = dictInt(n, "limit_waived", 0);
                t->ownContent = dictInt(n, "own", 0);
                t->torrentCopy = qs(n.dict_find_string_value("torrent_copy"));
                t->finishPending = dictInt(n, "finish_pending", 0);
                movingTo = qs(n.dict_find_string_value("moving_to"));
                seen = dictInt(n, "content_seen", 0);
                t->scan.state = std::clamp(dictInt(n, "scan", 0), int(ScanInfo::None), int(ScanInfo::Failed));
                t->scan.at = n.dict_find_int_value("scan_at", 0);
                t->scan.engine = qs(n.dict_find_string_value("scan_engine"));
                t->scan.text = qs(n.dict_find_string_value("scan_text"));
                t->preexisting.clear();
                const QString pre = qs(n.dict_find_string_value("preexisting"));
                for (const QString &s : pre.split(QLatin1Char(','), Qt::SkipEmptyParts))
                    t->preexisting.insert(s.toInt());
            }
            return true;
        };
        bool usedBackup = false;
        const QByteArray ok = readWithBackup(path, decode, &usedBackup);
        if (ok.isEmpty()) {
            problems << QStringLiteral("Не удалось прочитать сохранённую задачу %1. Файл отложен с расширением .broken, скачанные данные не тронуты.").arg(name);
            logError(QStringLiteral("Файл задачи %1 повреждён").arg(name));
            QFile::remove(path + QStringLiteral(".broken"));
            QFile::rename(path, path + QStringLiteral(".broken"));
            removeWithBackup(path);
            continue;
        }
        t->id = t->meta->id;
        if (find(t->id))
            continue;
        t->applyTitle();
        t->savePath = normDir(qs(t->atp.save_path));
        if (!movingTo.isEmpty()) { // программу закрыли во время переноса; файлы переходят по одному
            logWarn(QStringLiteral("[%1] Перенос в %2 был прерван").arg(t->meta->name.left(60), movingTo));
            movingTo = normDir(movingTo);
            if (probeDisk(t->savePath).rootExists && !hasFilesAt(*t, t->savePath) && hasFilesAt(*t, movingTo))
                t->savePath = movingTo; // успел закончиться
            else
                t->resumeMove = movingTo;
            t->forgetPieces(); // последний файл мог скопироваться не целиком
            t->checkWanted = t->metaDirty = true;
        }
        if (t->addedAt == 0)
            t->addedAt = t->atp.added_time > 0 ? qint64(t->atp.added_time) : nowSec();
        t->priorities = QVector<int>(t->meta->fileCountRaw, PrioNormal);
        for (size_t i = 0; i < t->atp.file_priorities.size() && i < size_t(t->priorities.size()); ++i)
            t->priorities[int(i)] = static_cast<std::uint8_t>(t->atp.file_priorities[i]);
        t->recountWanted();
        t->contentSeen = t->hasData() || seen || !movingTo.isEmpty(); // состояние сохраняется только после записи данных на диск
        t->trackerCount = int(t->atp.trackers.size());
        if (t->scan.state == ScanInfo::Threat && t->mode == RunMode::Stopped) { // предупреждение остаётся и после перезапуска
            t->err = ErrorKind::Threat;
            t->errText = QStringLiteral("Антивирус нашёл угрозу: %1").arg(t->scan.text);
        }
        if (usedBackup) {
            problems << QStringLiteral("Задача «%1» восстановлена из резервной копии и будет перепроверена.").arg(t->meta->name);
            t->forgetPieces();
        }
        order.push_back(t->id);
        tasks.emplace(t->id, std::move(t));
    }
    std::sort(order.begin(), order.end(), [&](const QString &a, const QString &b) {
        const int pa = saved.value(a, INT_MAX), pb = saved.value(b, INT_MAX);
        return pa != pb ? pa < pb : find(a)->addedAt < find(b)->addedAt;
    });
}

lt::torrent_flags_t Engine::Impl::sourceFlags(const Task &t) const
{
    using namespace lt::torrent_flags;
    if (t.meta->isPrivate) // приватные задачи узнают участников только от трекера
        return disable_dht | disable_pex | disable_lsd;
    lt::torrent_flags_t f{};
    if (!t.opt.dht)
        f |= disable_dht;
    if (!t.opt.pex || !settings.pex)
        f |= disable_pex;
    if (!t.opt.lsd)
        f |= disable_lsd;
    return f;
}

void Engine::Impl::applyOptions(Task &t)
{
    if (!t.online())
        return;
    using namespace lt::torrent_flags;
    const auto orUnlimited = [](int v) { return v > 0 ? v : -1; };
    t.h.set_download_limit(orUnlimited(t.opt.downLimit));
    int up = t.opt.upLimit;
    if (t.goalMet && settings.goalLimitOn && settings.goalUpLimit > 0) // цель раздачи достигнута
        up = up > 0 ? std::min(up, settings.goalUpLimit) : settings.goalUpLimit;
    t.h.set_upload_limit(orUnlimited(up));
    t.h.set_max_uploads(slotsFor(t));
    t.h.set_flags(sourceFlags(t), disable_dht | disable_pex | disable_lsd);
    // Супер-сид имеет смысл, только когда все данные уже есть.
    t.h.set_flags(t.opt.superSeed && t.complete() ? super_seeding : lt::torrent_flags_t{}, super_seeding);
}

// Есть ли на диске то, что задача уже скачала. Достаточно одного из её файлов или папок верхнего уровня.
bool Engine::Impl::contentPresent(const Task &t) const
{
    QSet<QString> seen;
    for (const FileEntry &f : t.meta->files) {
        const QString top = f.path.section(QLatin1Char('/'), 0, 0);
        if (seen.contains(top))
            continue;
        seen.insert(top);
        if (GetFileAttributesW(paths::native(joinPath(t.savePath, top)).c_str()) != INVALID_FILE_ATTRIBUTES)
            return true;
    }
    return GetFileAttributesW(paths::native(joinPath(t.savePath, partsFile(t))).c_str()) != INVALID_FILE_ATTRIBUTES;
}

// Хватит ли места на всё недостающее, да ещё с запасом. Проверяем до начала загрузки: иначе быстрая
// загрузка успела бы забить диск до нуля. Файлы могут быть уже размечены (например, другим
// клиентом), поэтому, когда места впритык, смотрим, сколько они занимают на самом деле.
bool Engine::Impl::fitsOnDisk(const Task &t, qint64 free, qint64 *need) const
{
    *need = t.bytesLeft();
    if (*need <= 0 || free < 0 || free >= *need + kReserveBytes)
        return true;
    qint64 missing = 0;
    for (const FileEntry &f : t.meta->files) {
        if (t.priorities.value(f.index, PrioNormal) <= 0)
            continue;
        DWORD high = 0;
        SetLastError(NO_ERROR);
        const DWORD low = GetCompressedFileSizeW(paths::native(joinPath(t.savePath, f.path)).c_str(), &high);
        const bool absent = low == INVALID_FILE_SIZE && GetLastError() != NO_ERROR;
        missing += std::max<qint64>(0, f.size - (absent ? 0 : (qint64(high) << 32) | low));
    }
    *need = std::min(*need, missing);
    return *need == 0 || free >= *need + kReserveBytes;
}

// Проверки перед любым обращением к диску: папка на месте и никуда не уводит.
bool Engine::Impl::preflight(Task &t)
{
    const DiskInfo info = probeDisk(t.savePath);
    disks.insert(t.savePath, info);
    const QString shownPath = QDir::toNativeSeparators(t.savePath);
    if (!info.rootExists) {
        setError(t, ErrorKind::MissingFolder, QStringLiteral("Диск или сетевая папка недоступны: %1").arg(shownPath));
        return false;
    }
    if (t.hasData() || t.contentSeen) { // данные уже были: на пустом месте заново не начинаем
        if (!info.folderExists) {
            setError(t, ErrorKind::MissingFolder, QStringLiteral("Папка не найдена: %1").arg(shownPath));
            return false;
        }
        if (t.contentSeen && !contentPresent(t)) {
            setError(t, ErrorKind::MissingFolder, QStringLiteral("В папке %1 нет файлов этой задачи").arg(shownPath));
            return false;
        }
    }
    QString culprit;
    if (paths::checkAll(t.savePath, relPaths(t), &culprit) != paths::Verdict::Ok) {
        setError(t, ErrorKind::UnsafePath,
                 QStringLiteral("Путь «%1» уводит за пределы папки задачи (ссылка или точка соединения). Запись запрещена")
                     .arg(QDir::toNativeSeparators(culprit)));
        return false;
    }
    if (qint64 need = 0; !fitsOnDisk(t, info.freeBytes, &need)) {
        setError(t, ErrorKind::NoSpace, QStringLiteral("На диске свободно %1, а нужно ещё %2").arg(fmt::bytes(info.freeBytes), fmt::bytes(need)));
        return false;
    }
    return true;
}

// Передаёт задачу в сеанс libtorrent. Всегда приостановленной: запускает её schedule().
bool Engine::Impl::bringOnline(Task &t, QString *error)
{
    if (t.online())
        return true;
    if (!t.resumeMove.isEmpty() && !probeDisk(t.resumeMove).rootExists) { // часть файлов уже там
        setError(t, ErrorKind::MissingFolder, QStringLiteral("Диск или сетевая папка недоступны: %1").arg(QDir::toNativeSeparators(t.resumeMove)));
        return false;
    }
    if (!preflight(t))
        return false;
    if (std::exchange(t.sidestep, false))
        if (const QVector<int> moved = sidestepFiles(t, t.savePath); !moved.isEmpty()) {
            for (const int i : moved)
                t.preexisting.remove(i);
            t.forgetPieces(); // края соседних частей теперь в другом месте
            t.checkWanted = true;
            log(t, LogLevel::Info, QStringLiteral("В папке есть ваши файлы с теми же именами, которые вы не выбрали (%1). Они останутся нетронутыми").arg(moved.size()));
        }
    lt::add_torrent_params p = t.atp;
    p.save_path = ss(QDir::toNativeSeparators(t.savePath));
    p.part_file_dir.clear(); // скрытый файл частей лежит рядом с данными, пока выбраны не все файлы
    p.storage_mode = lt::storage_mode_sparse;
    p.file_priorities = ltPriorities(t.priorities);
    p.piece_priorities.clear(); // выводятся из приоритетов файлов
    p.max_connections = settings.maxConnectionsPerTask;
    t.extraSlots = 0;
    p.max_uploads = slotsFor(t);
    p.download_limit = t.opt.downLimit > 0 ? t.opt.downLimit : -1;
    p.upload_limit = t.opt.upLimit > 0 ? t.opt.upLimit : -1;
    using namespace lt::torrent_flags;
    const bool trusted = t.trustFiles || bool(t.atp.flags & seed_mode);
    p.flags = paused | update_subscribe | duplicate_is_error | apply_ip_filter | sourceFlags(t);
    if (trusted)
        p.flags |= seed_mode; // каждая часть проверится перед первой отдачей

    lt::error_code ec;
    lt::torrent_handle h;
    try {
        h = ses->add_torrent(std::move(p), ec);
    } catch (const std::exception &e) {
        if (error) *error = QString::fromUtf8(e.what());
        return false;
    }
    if (ec || !h.is_valid()) {
        if (error) *error = bridge::errorText(ec);
        return false;
    }
    t.h = h;
    t.haveStatus = false;
    t.ltRunning = false;
    t.ltStopWhenReady = false;
    byHandle[h.id()] = &t;
    if (!t.resumeMove.isEmpty()) { // доводим до конца; недописанную копию заменит целый файл из старой папки
        t.moving = true;
        t.movingTo = t.resumeMove;
        h.move_storage(ss(QDir::toNativeSeparators(t.resumeMove)), lt::move_flags_t::always_replace_files);
    }
    return true;
}

void Engine::Impl::returnOnline(Task &t)
{
    takeOffline(t);
    if (QString error; !bringOnline(t, &error) && t.err == ErrorKind::None)
        setError(t, ErrorKind::Other, error);
}

// Забирает задачу из сеанса. Вернёт её bringOnline().
void Engine::Impl::takeOffline(Task &t)
{
    if (!t.online())
        return;
    t.atp = t.h.get_resume_data(lt::torrent_handle::save_info_dict);
    byHandle.erase(t.h.id());
    ses->remove_torrent(t.h);
    savesOutstanding = std::max(0, savesOutstanding - std::exchange(t.savesPending, 0));
    t.h = {};
    t.haveStatus = t.ltRunning = t.allowed = false;
}

// ---------------------------------------------------------------- Сохранение

void Engine::Impl::writeTask(Task &t, const lt::add_torrent_params &atp)
{
    lt::add_torrent_params copy = atp;
    copy.save_path = ss(QDir::toNativeSeparators(t.savePath));
    copy.file_priorities = ltPriorities(t.priorities);
    lt::entry e = lt::write_resume_data(copy);

    lt::entry n(lt::entry::dictionary_t);
    n["mode"] = int(t.mode);
    n["forced"] = int(t.forced);
    n["label"] = ss(t.label);
    n["added"] = t.addedAt;
    n["completed"] = t.completedAt;
    n["title"] = ss(t.title);
    n["down_limit"] = t.opt.downLimit;
    n["up_limit"] = t.opt.upLimit;
    n["slots"] = t.opt.uploadSlots;
    n["own_goal"] = int(t.opt.ownGoal);
    n["goal_ratio"] = int(std::lround(t.opt.ratioGoal * 1000));
    n["goal_time"] = t.opt.seedTimeGoalMin;
    n["goal_seeds"] = t.opt.seedsGoal;
    n["super_seed"] = int(t.opt.superSeed);
    n["dht"] = int(t.opt.dht);
    n["pex"] = int(t.opt.pex);
    n["lsd"] = int(t.opt.lsd);
    n["run"] = ss(t.opt.runOnDone);
    n["limit_reached"] = int(t.limitReached);
    n["limit_waived"] = int(t.limitWaived);
    n["own"] = int(t.ownContent);
    n["torrent_copy"] = ss(t.torrentCopy);
    n["finish_pending"] = int(t.finishPending);
    n["moving_to"] = ss(t.moving ? t.movingTo : t.resumeMove);
    n["content_seen"] = int(t.contentSeen);
    n["scan"] = t.scan.state == ScanInfo::Running ? int(ScanInfo::None) : t.scan.state;
    n["scan_at"] = t.scan.at;
    n["scan_engine"] = ss(t.scan.engine);
    n["scan_text"] = ss(t.scan.text);
    QList<int> pre(t.preexisting.cbegin(), t.preexisting.cend());
    std::sort(pre.begin(), pre.end());
    QStringList list;
    for (int i : std::as_const(pre))
        list << QString::number(i);
    n["preexisting"] = ss(list.join(QLatin1Char(',')));
    e["nord"] = n;

    std::vector<char> buf;
    lt::bencode(std::back_inserter(buf), e);
    QString err;
    if (!atomicWrite(profile.tasksDir() + QLatin1Char('/') + t.id + QStringLiteral(".task"), QByteArray(buf.data(), qsizetype(buf.size())), &err)) {
        logError(QStringLiteral("Не удалось сохранить задачу: %1").arg(err));
        emit q->notice(QStringLiteral("Не удалось сохранить состояние задачи: %1").arg(err));
        t.saveRetryAt = nowSec() + kSaveRetrySec;
        return;
    }
    t.saveRetryAt = 0;
    if (!t.removeWhenSaved.isEmpty())
        QFile::remove(std::exchange(t.removeWhenSaved, {}));
}

void Engine::Impl::save(Task &t, bool force)
{
    const bool must = force || t.metaDirty;
    t.metaDirty = false;
    if (!t.online()) {
        if (must)
            writeTask(t, t.atp);
        return;
    }
    if (t.savesPending > 0 && !must)
        return;
    ++t.savesPending;
    ++savesOutstanding;
    const auto flags = lt::torrent_handle::save_info_dict | lt::torrent_handle::flush_disk_cache;
    t.h.save_resume_data(must ? flags : flags | lt::torrent_handle::only_if_modified);
}

void Engine::Impl::saveOrder()
{
    QByteArray out;
    for (const QString &id : std::as_const(order))
        out += id.toLatin1() + '\n';
    atomicWrite(profile.dir + QStringLiteral("/queue.txt"), out);
}

void Engine::Impl::saveDht()
{
    if (!settings.dht)
        return;
    const auto buf = lt::write_session_params_buf(ses->session_state(lt::session_handle::save_dht_state), lt::session_handle::save_dht_state);
    atomicWrite(profile.sessionFile(), QByteArray(buf.data(), qsizetype(buf.size())));
}

void Engine::saveNow()
{
    for (auto &[id, t] : d->tasks)
        d->save(*t, true);
    d->saveOrder();
}

void Engine::shutdown()
{
    if (d->closing)
        return;
    if (!d->ses) { // не успели запуститься
        emit stopped();
        return;
    }
    while (!d->streams.empty())
        d->dropStream(d->streams.begin()->first, {});
    d->readings.clear();
    d->closing = true;
    d->netWatcher.reset();
    d->scanCancel = true;
    d->tick->stop();
    d->probe->stop();
    logInfo(QStringLiteral("Завершение работы"));

    for (auto &[token, f] : d->fetches)
        if (f->h.is_valid())
            d->ses->remove_torrent(f->h);
    d->fetchByHandle.clear();
    d->fetches.clear();

    d->saveOrder();
    for (auto &[id, t] : d->tasks)
        d->save(*t, true);
    QElapsedTimer timer;
    timer.start();
    qint64 limit = 20000;
    const auto moving = [this] { return std::any_of(d->tasks.begin(), d->tasks.end(), [](const auto &p) { return p.second->moving; }); };
    while (d->savesOutstanding > 0 || moving()) {
        if (moving())
            limit = 38000; // переносу нужно больше, но не дольше, чем ждёт App::exitGracefully()
        if (timer.elapsed() >= limit)
            break;
        d->ses->wait_for_alert(std::chrono::milliseconds(300));
        d->handleAlerts();
    }
    const bool allSaved = d->savesOutstanding == 0 && std::none_of(d->tasks.begin(), d->tasks.end(), [](const auto &p) { return p.second->saveRetryAt > 0; });
    if (!allSaved)
        logWarn(QStringLiteral("Не все задачи успели сохраниться"));
    d->saveDht();
    d->saveTotals();

    d->ses->set_alert_notify({});
    {
        const lt::session_proxy proxy = d->ses->abort();
        d->ses.reset();
    } // здесь ждём, пока закроются файлы и трекеры узнают об остановке
    for (auto &[id, t] : d->tasks)
        t->h = {};
    QThreadPool::globalInstance()->waitForDone(15000); // удаление файлов, если оно ещё идёт
    d->scanPool.waitForDone(5000);
    if (allSaved)
        QFile::remove(d->profile.runningMarker());
    QDir(d->profile.metadataDir()).removeRecursively();
    logInfo(QStringLiteral("Работа завершена"));
    emit stopped();
}

// ---------------------------------------------------------------- Ошибки

void Engine::Impl::setError(Task &t, ErrorKind kind, const QString &text)
{
    const bool repeat = t.err == kind && t.errText == text;
    t.err = kind;
    t.errText = text;
    t.errAt = nowSec();
    t.allowed = false;
    setRunning(t, false);
    if (!repeat) {
        log(t, LogLevel::Error, text);
        if (!quiet)
            emit q->taskFailed(t.id, t.meta->name, text);
    }
}

void Engine::Impl::clearError(Task &t)
{
    if (t.err == ErrorKind::None)
        return;
    t.err = ErrorKind::None;
    t.errText.clear();
    t.errClearedMs = nowMs();
    if (t.online()) {
        t.h.unset_flags(lt::torrent_flags::upload_mode);
        t.h.clear_error();
    }
}

// ---------------------------------------------------------------- Очередь

void Engine::Impl::scheduleSoon()
{
    if (schedulePending || closing)
        return;
    schedulePending = true;
    QTimer::singleShot(0, q, [this] {
        schedulePending = false;
        schedule();
        publish();
    });
}

void Engine::Impl::setRunning(Task &t, bool run, bool stopWhenReady)
{
    if (!t.online())
        return;
    if (run) {
        if (t.ltStopWhenReady != stopWhenReady) {
            t.h.set_flags(stopWhenReady ? lt::torrent_flags::stop_when_ready : lt::torrent_flags_t{}, lt::torrent_flags::stop_when_ready);
            t.ltStopWhenReady = stopWhenReady;
        }
        if (!t.ltRunning) {
            t.h.resume();
            t.runningSince = nowSec();
            t.lastFastAt = t.runningSince;
            if (t.sourcesStale && !t.checking())
                findSourcesAgain(t);
        }
    } else if (t.ltRunning) {
        t.h.pause();
        t.runningSince = 0;
        t.smoothDown = 0;
    }
    t.ltRunning = run;
}

void Engine::Impl::schedule()
{
    if (closing)
        return;
    updateHold();
    int downloads = 0, seeds = 0, checks = 0;
    const qint64 now = nowSec();
    const auto fits = [](int used, int limit) { return limit == 0 || used < limit; };

    // Уже идущие проверки занимают место первыми, чтобы не прерывать их.
    for (const QString &id : std::as_const(order)) {
        const Task &t = *find(id);
        if (t.online() && t.ltRunning && t.haveStatus && t.st.state == lt::torrent_status::checking_files)
            ++checks;
    }

    // Обычно места сначала получают загрузки. Раздачи, достигшие цели, уступают остальным.
    QVector<Task *> loading, ready, fulfilled;
    for (const QString &id : std::as_const(order)) {
        Task *t = find(id);
        if (!t->online() || t->moving)
            continue;
        if (!t->haveStatus || t->st.state == lt::torrent_status::checking_resume_data)
            continue; // libtorrent сверяет сохранённые данные; это происходит и на паузе
        (!t->complete() ? loading : (t->goalMet ? fulfilled : ready)) << t;
    }
    ready += fulfilled;

    for (Task *p : settings.seedsFirst ? ready + loading : loading + ready) {
        Task &t = *p;
        bool allow = false;
        t.waitWhy.clear();
        const bool checkingNow = t.st.state == lt::torrent_status::checking_files;
        if (t.err != ErrorKind::None) {
            // ждёт действий пользователя либо появления места или папки
        } else if (checkingNow) {
            if (t.mode == RunMode::Running || t.checkWanted) {
                allow = t.ltRunning || t.forced || checks < kMaxParallelChecks;
                if (allow && !t.ltRunning)
                    ++checks;
            }
        } else {
            const bool done = t.complete();
            int &used = done ? seeds : downloads;
            const int limit = done ? settings.maxActiveSeeds : settings.maxActiveDownloads;
            if (t.mode == RunMode::Paused) {
                ++used; // пауза сохраняет место за задачей
            } else if (t.mode == RunMode::Running && !held(t)) {
                if (t.forced || needsData(t)) {
                    allow = true;
                } else if (!fits(used, limit)) {
                    t.waitWhy = done ? QStringLiteral("Достигнут предел одновременных раздач (%1).").arg(limit)
                                     : QStringLiteral("Достигнут предел одновременных загрузок (%1). Начнётся, когда освободится место.").arg(limit);
                } else if (!fits(downloads + seeds, settings.maxActive)) {
                    t.waitWhy = QStringLiteral("Достигнут предел активных торрентов (%1). Начнётся, когда освободится место.").arg(settings.maxActive);
                } else {
                    allow = true;
                    const bool slow = settings.ignoreSlow && t.ltRunning && now - t.runningSince > kSlowGraceSec
                                      && now - t.lastFastAt > kSlowGraceSec;
                    if (!slow)
                        ++used;
                }
            }
        }

        if (allow && !t.ltRunning && !preflight(t))
            allow = false;
        t.allowed = allow;
        setRunning(t, allow, checkingNow && t.mode != RunMode::Running);
    }
    applyLimits();
}

// Относится ли к задаче общая остановка: расписание, лимит трафика и так далее.
bool Engine::Impl::held(const Task &t) const
{
    return (hold == Hold::All || (hold == Hold::Downloads && !t.complete())) && (!(t.forced || needsData(t)) || holdForced);
}

// Смотрят файл, который ещё не загружен. Ради готового обмен не нужен.
bool Engine::Impl::needsData(const Task &t) const
{
    return t.watching && std::any_of(streams.begin(), streams.end(), [&](const auto &p) { return p.second->task == t.id && p.second->active && !p.second->complete(); });
}

// Ограничения, которые касаются всех задач сразу: расписание, лимит трафика и работа
// пользователя за компьютером.
void Engine::Impl::updateHold()
{
    const Settings::PlanMode plan = settings.planAt(QDateTime::currentDateTime());
    hold = Hold::None;
    holdForced = false;
    holdShort.clear();
    QString why;
    if (settings.stopOnActivity && idleSeconds() < settings.activityIdleSec) {
        hold = Hold::All;
        holdShort = QStringLiteral("Вы за компьютером");
        why = QStringLiteral("Обмен приостановлен, пока вы работаете за компьютером.");
    }
    if (plan == Settings::PlanSeedOnly && hold == Hold::None) {
        hold = Hold::Downloads;
        holdShort = QStringLiteral("Ждёт по расписанию");
        why = QStringLiteral("По расписанию сейчас разрешена только раздача.");
    }
    if (plan == Settings::PlanStop) {
        hold = Hold::All;
        holdShort = QStringLiteral("Ждёт по расписанию");
        why = QStringLiteral("По расписанию обмен сейчас остановлен.");
    }
    if (settings.trafficCapOn) {
        const auto [down, up] = trafficFor(settings.trafficCapDays);
        const qint64 used = settings.trafficCapKind == Settings::CapUpload ? up : (settings.trafficCapKind == Settings::CapDownload ? down : down + up);
        if (used >= settings.trafficCapBytes()) {
            hold = Hold::All;
            holdForced = true; // за лишний трафик, возможно, придётся платить
            holdShort = QStringLiteral("Лимит трафика");
            why = QStringLiteral("Достигнут лимит трафика: %1 за %2.").arg(fmt::bytes(settings.trafficCapBytes()), fmt::plural(settings.trafficCapDays, "день", "дня", "дней"));
        }
    }
    if (adapterMissing()) { // важнее всего остального, в том числе принудительного запуска
        hold = Hold::All;
        holdForced = true;
        holdShort = settings.bindIsVpn ? QStringLiteral("Ждёт VPN") : QStringLiteral("Нет подключения");
        why = settings.bindIsVpn ? QStringLiteral("VPN «%1» отключён, поэтому обмен стоит. Включите VPN — всё продолжится само.").arg(settings.bindAdapter)
                                 : QStringLiteral("Подключения «%1» нет, поэтому обмен стоит. Когда оно появится, всё продолжится само.").arg(settings.bindAdapter);
    } else if (proxyAstray) {
        hold = Hold::All;
        holdForced = true;
        holdShort = QStringLiteral("Прокси недоступен");
        why = proxyAt.isEmpty() ? QStringLiteral("Адрес прокси %1 пока не удаётся узнать, поэтому обмен стоит.").arg(settings.proxyHost)
                                : QStringLiteral("К прокси %1 можно попасть только в обход «%2», поэтому обмен стоит. Выключите прокси или выберите другое подключение.").arg(settings.proxyHost, settings.bindAdapter);
    }
    if (stats.hold != why) {
        stats.hold = why;
        logInfo(why.isEmpty() ? QStringLiteral("Обмен снова разрешён") : why);
    }
    const bool off = plan == Settings::PlanStop && settings.planNoDht;
    if (off != dhtOff) {
        dhtOff = off;
        if (ses)
            ses->apply_settings(buildPack());
    }
}

// На месте ли подключение, через которое разрешено работать. Его пропажа — не повод выпустить
// обмен в обход: сеанс замирает целиком, вместе с поиском участников и трекерами.
void Engine::Impl::checkAdapter()
{
    const net::Adapter now = settings.bindAdapter.isEmpty() ? net::Adapter() : net::adapterNamed(settings.bindAdapter);
    stats.adapter = settings.bindAdapter;
    const bool changed = now != bound, moved = now.name != bound.name || now.device != bound.device;
    if (moved) {
        stats.listening = false;
        stats.portMapping.clear();
    }
    if (changed) {
        bound = now;
        logInfo(now.name.isEmpty() ? QStringLiteral("Подключения «%1» нет, обмен остановлен").arg(settings.bindAdapter)
                                   : QStringLiteral("Работаем только через «%1»: %2").arg(now.name, now.addresses.join(QStringLiteral(", "))));
    }
    stats.adapterAddresses = bound.addresses;
    if (!ses)
        return;
    if (moved)
        proxyHost.clear(); // через другое подключение имя прокси могло бы значить другой адрес
    proxyAstray = !bound.name.isEmpty() && settings.proxied() && !proxyWithin(bound);
    const bool pause = offlimits(), turned = pause != sessionPaused;
    stats.offlimits = pause;
    if (changed || turned)
        ses->apply_settings(buildPack()); // сначала закрываем сокеты, потом останавливаем: прощаться с трекерами уже нечем
    if (pause != sessionPaused) {
        sessionPaused = pause;
        pause ? ses->pause() : ses->resume();
    } else if (moved && !pause && !settings.bindAdapter.isEmpty()) {
        reconnect();
    }
    if (changed || turned) {
        updateHold();
        scheduleSoon();
        emit q->statsUpdated(stats);
    }
}

// Свои соединения с прокси libtorrent к подключению не привязывает. Поэтому проверяем, куда их
// направит Windows, и если мимо — обмен стоит.
bool Engine::Impl::proxyWithin(const net::Adapter &via)
{
    if (proxyHost != settings.proxyHost) {
        proxyHost = settings.proxyHost;
        const QHostAddress literal(proxyHost);
        proxyAt = literal.isNull() ? QList<QHostAddress>() : QList<QHostAddress>{literal};
        if (literal.isNull())
            QHostInfo::lookupHost(proxyHost, q, [this, host = proxyHost](const QHostInfo &i) {
                if (host != proxyHost || closing)
                    return;
                proxyAt = i.addresses();
                if (proxyAt.isEmpty()) // VPN только что включился, а имена ещё не узнаются: спросим снова
                    QTimer::singleShot(5000, q, [this, host] {
                        if (host == proxyHost && proxyAt.isEmpty())
                            proxyHost.clear();
                    });
                checkAdapter();
            });
    }
    return !proxyAt.isEmpty() && std::all_of(proxyAt.begin(), proxyAt.end(), [&](const QHostAddress &a) { return net::leadsThrough(a, via); });
}

// Новый адрес libtorrent берёт только для новых соединений, а прежние TCP-соединения продолжали бы
// работать через старое подключение, в обход выбранного. Пауза их закрывает. Длится она дольше, чем
// libtorrent ждёт знакомства с участником: те, с кем оно как раз шло, тоже должны отпасть.
void Engine::Impl::reconnect()
{
    ses->pause();
    QTimer::singleShot(11000, q, [this, n = ++reconnects] {
        if (n == reconnects && ses && !closing && !sessionPaused)
            ses->resume();
    });
}

// Сколько принято и отдано за последние дни, считая сегодняшний.
std::pair<qint64, qint64> Engine::Impl::trafficFor(int days) const
{
    qint64 down = 0, up = 0;
    for (auto it = stats.days.lowerBound(QDate::currentDate().toJulianDay() - days + 1); it != stats.days.end(); ++it) {
        down += it->first;
        up += it->second;
    }
    return {down, up};
}

// Пределы для всей программы с учётом расписания. Когда качать нечего, отдачу можно
// ограничить иначе, чем во время загрузок.
void Engine::Impl::applyLimits(bool force)
{
    int down = settings.downLimit, up = settings.upLimit;
    if (settings.seedOnlyLimitOn) {
        const bool downloading = std::any_of(tasks.begin(), tasks.end(), [](const auto &p) { return p.second->allowed && !p.second->complete(); });
        if (!downloading)
            up = settings.seedOnlyUpLimit;
    }
    if (settings.planAt(QDateTime::currentDateTime()) == Settings::PlanLimited) {
        down = settings.planDownLimit;
        up = settings.planUpLimit;
    }
    if (down == appliedDown && up == appliedUp && !force)
        return;
    appliedDown = stats.downLimit = down;
    appliedUp = stats.upLimit = up;
    lt::settings_pack p;
    p.set_int(lt::settings_pack::download_rate_limit, down);
    p.set_int(lt::settings_pack::upload_rate_limit, up);
    ses->apply_settings(p);
}

int Engine::Impl::slotsFor(const Task &t) const
{
    const int base = t.opt.uploadSlots > 0 ? t.opt.uploadSlots : settings.uploadSlots;
    return base > 0 ? std::max(2, base + t.extraSlots) : -1;
}

// Если канал отдачи занят меньше чем на 90 %, торренты с занятыми слотами получают ещё по одному.
void Engine::Impl::adjustSlots()
{
    const bool spare = appliedUp <= 0 || stats.upRate < appliedUp / 10 * 9;
    const bool full = appliedUp > 0 && stats.upRate >= appliedUp / 100 * 98;
    for (auto &[id, t] : tasks) {
        if (!t->online())
            continue;
        const int current = slotsFor(*t);
        int extra = 0;
        if (settings.extraSlots && current > 0 && t->allowed) {
            extra = t->extraSlots;
            if (spare && t->st.num_uploads >= current && extra < 60)
                ++extra;
            else if (full && extra > 0)
                --extra;
        }
        if (extra == t->extraSlots)
            continue;
        t->extraSlots = extra;
        t->h.set_max_uploads(slotsFor(*t));
    }
}

// Задачи, которые сейчас не работают, к трекеру не обращаются. Чтобы в таблице было видно,
// есть ли у них источники, раз в полчаса спрашиваем только число участников.
void Engine::Impl::scrapeIdle()
{
    if (!settings.scrape || hold == Hold::All)
        return;
    int asked = 0;
    for (const QString &id : std::as_const(order)) {
        Task &t = *find(id);
        if (!t.online() || t.allowed || t.trackerCount == 0 || t.err != ErrorKind::None || t.checking() || nowSec() - t.scrapedAt < 1800)
            continue;
        t.scrapedAt = nowSec();
        t.h.scrape_tracker();
        if (++asked == 3)
            break; // остальные — через минуту
    }
}

// ---------------------------------------------------------------- Состояние

void Engine::Impl::acceptStatus(Task &t, lt::torrent_status &&st)
{
    const bool wasChecking = t.haveStatus && isCheckingState(t.st.state);
    const bool wasFinished = t.haveStatus && !wasChecking && t.st.is_finished;
    t.st = std::move(st);
    t.stAt = nowSec();
    t.haveStatus = true;
    const int rate = t.st.download_payload_rate;
    t.smoothDown = t.smoothDown <= 0 ? rate : t.smoothDown * 0.8 + rate * 0.2;
    if (t.st.download_payload_rate > kSlowRate || t.st.upload_payload_rate > kSlowRate)
        t.lastFastAt = t.stAt;

    // Снимок мог быть сделан до того, как libtorrent снял ошибку по нашей команде.
    const bool staleError = nowMs() - t.errClearedMs < 1500;
    // libtorrent мог приостановить задачу сам: после ошибки или stop_when_ready.
    const bool paused = bool(t.st.flags & lt::torrent_flags::paused);
    if (paused && t.ltRunning && ((t.st.errc && !staleError) || (t.ltStopWhenReady && wasChecking && !isCheckingState(t.st.state))))
        t.ltRunning = false;
    if (t.st.errc && !staleError && t.err == ErrorKind::None)
        setError(t, classifyError(t.st.errc), QStringLiteral("Ошибка: %1").arg(bridge::errorText(t.st.errc)));

    if (t.checking())
        return;
    if (t.st.total_payload_download > 0 || t.st.total_payload_upload > 0)
        t.autoRetries = 0;
    if (wasFinished && !t.st.is_finished)
        t.sourcesStale = true;
    if (!t.complete()) {
        t.wasIncomplete = true;
        if (t.completedAt != 0) { // выбрали дополнительные файлы или данные пропали
            t.completedAt = 0;
            t.metaDirty = true;
            t.sourcesStale = true;
        }
    } else if (t.completedAt == 0) {
        t.completedAt = nowSec();
        t.metaDirty = true;
        if (t.wasIncomplete)
            onCompleted(t);
        t.wasIncomplete = false;
        scheduleSoon();
    }
    if (t.sourcesStale && t.ltRunning)
        findSourcesAgain(t);
    if (t.finishPending && t.complete() && t.scan.state != ScanInfo::Running && !t.moving && !t.finishing) // прошлый раз не успели
        afterCompleted(t.id);
    if (t.opt.superSeed && t.complete() && !(t.st.flags & lt::torrent_flags::super_seeding))
        t.h.set_flags(lt::torrent_flags::super_seeding);
}

// Когда скачаны все файлы до единого, файл частей больше не нужен, но libtorrent
// оставляет его, если часть лежала на границе двух файлов.
void Engine::Impl::dropPartsFile(Task &t)
{
    if (t.partsDropped || !t.complete() || t.wantedSize != t.meta->totalSize || nowSec() - t.completedAt < 5)
        return;
    t.partsDropped = true;
    const QString rel = partsFile(t);
    QThreadPool::globalInstance()->start([root = t.savePath, rel] { paths::removeFile(root, rel, false, 2000, nullptr); });
}

// Завершённая задача отключается от сидов: им нечем обмениваться. Если теперь снова нужны
// данные (выбраны новые файлы), libtorrent сам этих участников уже не вспомнит.
void Engine::Impl::findSourcesAgain(Task &t)
{
    t.sourcesStale = false;
    // Смена max_failcount — единственный открытый способ заставить libtorrent
    // пересчитать список участников, к которым можно подключиться.
    lt::settings_pack p;
    maxFail = maxFail == 3 ? 4 : 3;
    p.set_int(lt::settings_pack::max_failcount, maxFail);
    ses->apply_settings(p);
    t.h.set_max_connections(settings.maxConnectionsPerTask + (maxFail == 3)); // и сразу попробовать подключиться
    t.h.force_reannounce(0, -1, lt::torrent_handle::ignore_min_interval);
    if (!t.meta->isPrivate && dhtWorks())
        t.h.force_dht_announce();
}

bool Engine::Impl::goalMet(const Task &t) const
{
    const double ratioGoal = t.opt.ownGoal ? t.opt.ratioGoal : settings.ratioGoal;
    const int minutes = t.opt.ownGoal ? t.opt.seedTimeGoalMin : settings.seedTimeGoalMin;
    const int seeds = t.opt.ownGoal ? t.opt.seedsGoal : settings.seedsGoal;
    if (ratioGoal <= 0 && minutes <= 0)
        return false; // цель не задана: раздаём, пока не остановят
    const qint64 base = ratioBase(t.st.all_time_download, t.st.total_done);
    const double ratio = base > 0 ? double(t.st.all_time_upload) / double(base) : 0;
    const qint64 seeded = t.st.finished_duration.count() + (t.allowed ? nowSec() - t.stAt : 0);
    return (ratioGoal <= 0 || ratio >= ratioGoal) && (minutes <= 0 || seeded >= qint64(minutes) * 60)
           && (seeds <= 0 || std::max(t.st.num_seeds, t.st.num_complete) >= seeds);
}

void Engine::Impl::checkGoal(Task &t)
{
    const bool met = t.online() && t.haveStatus && !t.checking() && t.complete() && t.mode == RunMode::Running && !t.limitWaived && goalMet(t);
    if (met != t.goalMet) {
        t.goalMet = met;
        applyOptions(t);
        if (met)
            log(t, LogLevel::Info, QStringLiteral("Цель раздачи достигнута"));
        scheduleSoon();
    }
    // Своя цель, заданная в свойствах, останавливает раздачу всегда; общая — если так настроено.
    const bool stop = settings.goalLimitOn ? settings.goalUpLimit == 0 : t.opt.ownGoal;
    if (!met || !stop || !t.allowed || t.forced)
        return;
    t.mode = RunMode::Stopped;
    t.limitReached = true;
    t.metaDirty = true;
    log(t, LogLevel::Info, QStringLiteral("Раздача остановлена"));
    scheduleSoon();
}

TaskInfo Engine::Impl::describe(Task &t)
{
    TaskInfo i;
    i.id = t.id;
    i.meta = t.meta;
    i.name = t.meta->name;
    i.savePath = t.savePath;
    i.label = t.label;
    i.hashV1 = t.meta->hashV1;
    i.hashV2 = t.meta->hashV2;
    i.comment = t.meta->comment;
    i.mode = t.mode;
    i.error = t.err;
    i.errorText = t.errText;
    i.forced = t.forced;
    i.watching = t.watching;
    i.isPrivate = t.meta->isPrivate;
    i.online = t.online();
    i.queuePos = t.queuePos;
    i.orderKey = t.orderKey;
    i.addedAt = t.addedAt;
    i.completedAt = t.completedAt;
    i.options = t.opt;
    i.fileCount = int(t.meta->files.size());
    i.pieceCount = t.meta->pieceCount;
    i.pieceLength = t.meta->pieceLength;
    i.totalSize = t.meta->totalSize;
    i.wantedSize = t.wantedSize;
    i.priorities = t.priorities;
    i.torrentCopy = t.torrentCopy;
    i.hashFails = t.hashFails;
    i.scan = t.scan;
    i.complete = t.complete();

    const bool live = t.online() && t.haveStatus;
    const bool fileCheck = live && t.st.state == lt::torrent_status::checking_files;
    const bool checking = t.checking();

    // Счётчики
    if (live) {
        const lt::torrent_status &s = t.st;
        i.downloaded = s.all_time_download;
        i.uploaded = s.all_time_upload;
        // Часы идут и между обновлениями libtorrent.
        const qint64 drift = t.allowed ? std::max<qint64>(0, nowSec() - t.stAt) : 0;
        i.activeSec = s.active_duration.count() + drift;
        i.seedingSec = s.finished_duration.count() + (i.complete && !checking ? drift : 0);
        i.wasted = s.total_failed_bytes + s.total_redundant_bytes;
        // Средний приём считаем по времени загрузки, средняя отдача — по всему времени работы.
        const qint64 loading = std::max<qint64>(1, i.activeSec - i.seedingSec);
        i.avgDown = i.downloaded > 0 ? int(std::min<qint64>(i.downloaded / loading, INT_MAX)) : 0;
        i.avgUp = i.activeSec > 0 ? int(std::min<qint64>(i.uploaded / i.activeSec, INT_MAX)) : 0;
    } else {
        i.downloaded = t.atp.total_downloaded;
        i.uploaded = t.atp.total_uploaded;
        i.activeSec = t.atp.active_time;
        i.seedingSec = t.atp.finished_time;
    }

    // Готовность
    if (live && !checking) {
        const lt::torrent_status &s = t.st;
        i.piecesHave = s.num_pieces;
        i.totalDone = s.total_done;
        i.wantedDone = i.complete ? i.wantedSize : std::min<qint64>(s.total_wanted_done, i.wantedSize);
        i.progress = i.wantedSize > 0 ? double(i.wantedDone) / double(i.wantedSize) : 0;
        if (!i.complete)
            i.progress = std::min(i.progress, 0.9999);
        if (t.allowed) {
            i.seedsConnected = s.num_seeds;
            i.peersConnected = std::max(0, s.num_peers - s.num_seeds);
            // libtorrent сглаживает скорость: без подключений она ещё полминуты «догорает».
            i.downRate = s.num_peers > 0 ? s.download_payload_rate : 0;
            i.upRate = s.num_peers > 0 ? s.upload_payload_rate : 0;
            if (!i.complete && t.smoothDown > 64)
                i.etaSec = qint64(double(i.wantedSize - i.wantedDone) / t.smoothDown);
        }
        i.seedsKnown = s.list_seeds;
        i.seedsScraped = std::max(0, s.num_complete);
        i.peersKnown = std::max(0, s.list_peers - s.list_seeds);
        i.peersScraped = std::max(0, s.num_incomplete);
        i.seedsTotal = std::max(i.seedsConnected, s.num_complete >= 0 ? s.num_complete : s.list_seeds);
        i.peersTotal = std::max(i.peersConnected, s.num_incomplete >= 0 ? s.num_incomplete : std::max(0, s.list_peers - s.list_seeds));
    } else if (fileCheck) {
        i.progress = s_progress(t.st);
        i.totalDone = t.st.total_done;
        i.wantedDone = std::min<qint64>(t.st.total_wanted_done, i.wantedSize);
        i.piecesHave = t.st.num_pieces;
    } else {
        i.piecesHave = t.atp.have_pieces.count();
        if (i.complete)
            i.progress = 1.0;
        else if (t.meta->pieceCount > 0)
            i.progress = double(i.piecesHave) / t.meta->pieceCount;
        i.totalDone = i.wantedDone = qint64(i.progress * double(i.wantedSize));
    }
    const qint64 base = ratioBase(i.downloaded, i.complete ? i.wantedSize : i.totalDone);
    i.ratio = base > 0 ? std::floor(double(i.uploaded) / double(base) * 1000) / 1000 : 0;

    // Состояние
    if (t.moving)
        i.state = TaskState::Moving;
    else if (t.err == ErrorKind::MissingFolder)
        i.state = TaskState::Missing;
    else if (t.err == ErrorKind::NoSpace)
        i.state = TaskState::NoSpace;
    else if (t.err != ErrorKind::None)
        i.state = TaskState::Error;
    else if (fileCheck && (t.mode == RunMode::Running || t.checkWanted))
        i.state = t.ltRunning ? TaskState::Checking : TaskState::CheckQueued;
    else if (t.mode == RunMode::Paused)
        i.state = TaskState::Paused;
    else if (t.mode == RunMode::Stopped)
        i.state = TaskState::Stopped;
    else if (checking)
        i.state = TaskState::Checking; // быстрая сверка сохранённых данных
    else if (i.complete)
        i.state = t.allowed ? TaskState::Seeding : TaskState::QueuedSeed;
    else if (!t.allowed)
        i.state = TaskState::QueuedDownload;
    else if (i.downRate >= 100 || i.seedsConnected + i.peersConnected > 0 || nowSec() - t.runningSince < 4)
        i.state = TaskState::Downloading;
    else
        i.state = TaskState::Stalled;
    if ((i.state == TaskState::QueuedDownload || i.state == TaskState::QueuedSeed) && held(t))
        i.hold = holdShort;
    i.reason = reasonFor(t, i);
    return i;
}

// Одна понятная фраза: почему данные не идут.
QString Engine::Impl::reasonFor(const Task &t, const TaskInfo &i) const
{
    switch (i.state) {
    case TaskState::Missing:
        return t.errText + QStringLiteral(". Подключите диск или укажите папку заново.");
    case TaskState::NoSpace:
        return t.errText + QStringLiteral(". Освободите место или выберите меньше файлов — загрузка продолжится сама.");
    case TaskState::Error:
        return t.errText + QLatin1Char('.');
    case TaskState::CheckQueued:
        return QStringLiteral("Ждёт, пока закончится проверка другой задачи.");
    case TaskState::Moving:
        return QStringLiteral("Файлы переносятся в %1").arg(QDir::toNativeSeparators(t.movingTo));
    case TaskState::QueuedDownload:
    case TaskState::QueuedSeed:
        return i.hold.isEmpty() ? t.waitWhy : stats.hold;
    case TaskState::Paused:
        return QStringLiteral("Приостановлено вами. Место в очереди сохранено.");
    case TaskState::Stopped:
        return t.limitReached ? QStringLiteral("Раздача завершена: цель достигнута.") : QStringLiteral("Остановлено вами.");
    case TaskState::Checking:
        return {};
    default: break;
    }
    if (i.complete) {
        if (i.upRate > 0)
            return {};
        if (i.peersConnected > 0)
            return QStringLiteral("Участники подключены, но сейчас ничего не запрашивают.");
        return QStringLiteral("Раздача включена. Сейчас никто не скачивает.");
    }
    if (t.noneWanted())
        return QStringLiteral("Не выбран ни один файл. Отметьте нужные на вкладке «Файлы».");
    const DiskInfo di = disks.value(t.savePath);
    const qint64 left = i.wantedSize - i.wantedDone;
    if (di.freeBytes >= 0 && di.freeBytes < left)
        return QStringLiteral("На диске свободно %1, а скачать осталось %2: места не хватит.").arg(fmt::bytes(di.freeBytes), fmt::bytes(left));
    if (i.downRate > 100)
        return t.watching ? QStringLiteral("Сначала загружаются части, нужные для просмотра.") : QString();
    if (i.seedsConnected + i.peersConnected > 0) {
        if (i.seedsConnected == 0)
            return QStringLiteral("Источников с полным набором нет, а у подключённых участников нет недостающих частей.");
        return QStringLiteral("Источники подключены, ждём, когда они начнут отдавать данные.");
    }
    if (!t.lastTrackerError.isEmpty() && !t.trackerWorking)
        return QStringLiteral("Нет источников. Трекер не отвечает: %1.").arg(t.lastTrackerError);
    if (t.trackerCount == 0 && !t.meta->isPrivate && (!dhtWorks() || !t.opt.dht))
        return QStringLiteral("Нет источников: у задачи нет трекеров, а DHT выключен.");
    return QStringLiteral("Нет источников: никто из участников сейчас не доступен.");
}

double Engine::Impl::s_progress(const lt::torrent_status &s) { return s.progress_ppm / 1e6; }

// Номер показываем только тем, кто ещё качается: у готовых своя очередь на раздачу.
void Engine::Impl::renumber()
{
    int n = 0, key = 0;
    for (const QString &id : std::as_const(order)) {
        Task &t = *find(id);
        t.orderKey = ++key;
        t.queuePos = t.complete() ? 0 : ++n;
    }
}

void Engine::Impl::publish()
{
    renumber();
    QVector<TaskInfo> changed;
    for (const QString &id : std::as_const(order)) {
        Task &t = *find(id);
        TaskInfo now = describe(t);
        if (now == t.shown)
            continue;
        const int before = std::exchange(t.programState, programState(t));
        if (now.state != t.shown.state && !settings.runOnState.isEmpty() && !closing)
            runProgram(t, settings.runOnState, before);
        t.shown = now;
        changed.push_back(std::move(now));
    }
    if (!changed.isEmpty())
        emit q->tasksUpdated(changed);
}

void Engine::Impl::onTick()
{
    ++ticks;
    if (!settings.bindAdapter.isEmpty())
        checkAdapter();
    ses->post_torrent_updates(lt::torrent_handle::query_accurate_download_counters);
    ses->post_session_stats();
    for (auto &[id, t] : tasks)
        checkGoal(*t);
    schedule();
    publish();
    publishDetails();

    for (auto &[token, f] : fetches) {
        if (f->ready || !f->h.is_valid())
            continue;
        const lt::torrent_status s = f->h.status({});
        MetaProgress p;
        p.token = token;
        p.peers = s.num_peers;
        p.knownPeers = s.list_peers;
        p.dhtNodes = stats.dhtNodes;
        p.dhtEnabled = dhtWorks();
        p.trackerMessage = f->trackerMessage;
        emit q->metadataProgress(p);
    }

    if (ticks % 60 == 5)
        scrapeIdle();
    if (ticks % 5 == 0) {
        adjustSlots();
        updateProbeTargets();
        for (auto &[id, t] : tasks)
            if (t->online() && !t->moving && !t->checking())
                dropPartsFile(*t);
    }
    for (auto &[id, t] : tasks) {
        const bool retry = t->saveRetryAt > 0 && nowSec() >= t->saveRetryAt;
        if (retry)
            t->saveRetryAt = 0;
        if (retry || t->metaDirty || ticks % kSaveEverySec == 0)
            save(*t, retry);
    }
    if (ticks % 5 == 0)
        scanWatchFolder();
    if (ticks % kSaveEverySec == 0)
        saveTotals();
    if (ticks % 600 == 0)
        saveDht();
}

// ---------------------------------------------------------------- Диски

void Engine::Impl::updateProbeTargets()
{
    if (!probe)
        return;
    QStringList folders = extraDisks;
    for (const auto &[id, t] : tasks) {
        folders << t->savePath;
        if (!t->resumeMove.isEmpty())
            folders << t->resumeMove;
    }
    folders.removeDuplicates();
    folders.sort();
    probe->setFolders(folders);
}

void Engine::setExtraDisks(const QStringList &folders)
{
    d->extraDisks.clear();
    for (const QString &f : folders)
        if (!f.trimmed().isEmpty())
            d->extraDisks << normDir(f);
    d->updateProbeTargets();
}

void Engine::Impl::onDisks(const QHash<QString, DiskInfo> &result)
{
    if (closing)
        return;
    for (auto it = result.begin(); it != result.end(); ++it)
        disks.insert(it.key(), it.value());
    bool changed = false;
    for (const QString &id : std::as_const(order)) {
        Task &t = *find(id);
        const auto it = result.constFind(t.savePath);
        if (it == result.constEnd() || t.moving)
            continue;
        const DiskInfo &info = *it;
        const QString shownPath = QDir::toNativeSeparators(t.savePath);
        if (t.err == ErrorKind::MissingFolder) {
            // Если ошибка тут же повторяется, дело не в папке: после трёх попыток ждём пользователя.
            const bool back = (t.hasData() || t.contentSeen ? info.folderExists && contentPresent(t) : info.rootExists) // как в preflight()
                              && (t.resumeMove.isEmpty() || disks.value(t.resumeMove).rootExists);
            if (back && t.autoRetries < 3 && nowSec() - t.errAt >= 3) {
                ++t.autoRetries;
                log(t, LogLevel::Info, QStringLiteral("Папка снова доступна"));
                clearError(t);
                QString error;
                if (!t.online() && !bringOnline(t, &error) && t.err == ErrorKind::None)
                    setError(t, ErrorKind::Other, error);
                changed = true;
            }
        } else if (t.err == ErrorKind::NoSpace) {
            if (qint64 need = 0; nowSec() - t.errAt > 5 && fitsOnDisk(t, info.freeBytes, &need)) {
                log(t, LogLevel::Info, QStringLiteral("Место на диске появилось, задача продолжается"));
                clearError(t);
                changed = true;
            }
        } else if (t.err == ErrorKind::None && t.online() && t.haveStatus && !t.checking()) {
            const bool present = info.folderExists && contentPresent(t);
            t.contentSeen |= present && t.hasData();
            if (t.hasData() && (!info.folderExists || (t.contentSeen && !present))) {
                setError(t, ErrorKind::MissingFolder,
                         info.rootExists ? QStringLiteral("Файлы задачи не найдены в папке %1").arg(shownPath)
                                         : QStringLiteral("Диск или сетевая папка недоступны: %1").arg(shownPath));
                changed = true;
            } else if (t.allowed && !t.complete() && info.freeBytes >= 0 && info.freeBytes < kReserveBytes && info.freeBytes < t.bytesLeft()) {
                setError(t, ErrorKind::NoSpace, QStringLiteral("На диске осталось %1, нужно ещё %2").arg(fmt::bytes(info.freeBytes), fmt::bytes(t.bytesLeft())));
                changed = true;
            }
        }
    }
    emit q->disksProbed(disks);
    if (changed)
        scheduleSoon();
}

// ---------------------------------------------------------------- События libtorrent

void Engine::Impl::handleAlerts()
{
    alertsPosted = false;
    if (!ses)
        return;
    std::vector<lt::alert *> alerts;
    ses->pop_alerts(&alerts);
    for (lt::alert *a : alerts) {
        try {
            handleAlert(a);
        } catch (const std::exception &e) {
            logError(QStringLiteral("Внутренняя ошибка: %1").arg(QString::fromLocal8Bit(e.what())));
        }
    }
}

// Метаданные по magnet-ссылке получены: запоминаем их и убираем временную задачу.
void Engine::Impl::finishFetch(Fetch &f, lt::add_torrent_params &&params)
{
    const quint64 token = f.token;
    fetchByHandle.erase(f.h.id());
    ses->remove_torrent(f.h);
    f.h = {};
    f.atp = std::move(params);
    f.ready = true;
    bridge::applySafeNames(f.atp);
    const TorrentMetaPtr meta = bridge::metaOf(f.atp);
    QString problem;
    if (!meta)
        problem = QStringLiteral("получено повреждённое описание");
    else
        for (const FileEntry &e : meta->files)
            if (QString why; !paths::isSafeRelative(e.path, &why)) {
                problem = QStringLiteral("торрент содержит опасный путь (%1)").arg(why);
                break;
            }
    if (!problem.isEmpty()) {
        fetches.erase(token);
        emit q->metadataFailed(token, problem, {});
        return;
    }
    emit q->metadataReady(token, meta);
}

void Engine::Impl::handleAlert(lt::alert *a)
{
    using lt::alert_cast;

    if (auto *r = alert_cast<lt::read_piece_alert>(a)) {
        if (Task *t = find(r->handle))
            pieceRead(*t, static_cast<int>(r->piece), r->buffer, r->size, r->error);
        return;
    }
    if (auto *u = alert_cast<lt::state_update_alert>(a)) {
        bool need = false;
        for (lt::torrent_status &s : u->status) {
            if (Task *t = find(s.handle)) {
                const bool first = !t->haveStatus;
                const auto stateBefore = t->st.state;
                const bool finishedBefore = t->st.is_finished;
                acceptStatus(*t, std::move(s));
                need |= first || stateBefore != t->st.state || finishedBefore != t->st.is_finished;
            }
        }
        if (need)
            scheduleSoon();
        return;
    }
    if (auto *s = alert_cast<lt::session_stats_alert>(a)) {
        const auto c = s->counters();
        const auto at = [&](int i) -> qint64 { return i >= 0 && i < int(c.size()) ? c[i] : 0; };
        stats.dhtEnabled = dhtWorks();
        stats.dhtNodes = int(at(metricDhtNodes));
        stats.downTotal = at(metricRecv);
        stats.upTotal = at(metricSent);
        qint64 recv = 0, sent = 0;
        for (int m : std::as_const(metricAllRecv))
            recv += at(m);
        for (int m : std::as_const(metricAllSent))
            sent += at(m);
        auto &today = stats.days[QDate::currentDate().toJulianDay()];
        today.first += std::max<qint64>(0, recv - std::exchange(lastRecv, recv));
        today.second += std::max<qint64>(0, sent - std::exchange(lastSent, sent));
        stats.downRate = stats.upRate = 0;
        stats.peers = 0;
        for (const auto &[id, t] : tasks) {
            if (t->online() && t->haveStatus && t->allowed && t->st.num_peers > 0) {
                stats.downRate += t->st.download_payload_rate;
                stats.upRate += t->st.upload_payload_rate;
                stats.peers += t->st.num_peers;
            }
        }
        fillTotals();
        emit q->statsUpdated(stats);
        return;
    }
    if (auto *r = alert_cast<lt::save_resume_data_alert>(a)) {
        if (Fetch *f = findFetch(r->handle)) {
            finishFetch(*f, std::move(r->params));
            return;
        }
        if (Task *t = find(r->handle)) {
            savesOutstanding = std::max(0, savesOutstanding - 1);
            t->savesPending = std::max(0, t->savesPending - 1);
            writeTask(*t, r->params);
        }
        return;
    }
    if (auto *r = alert_cast<lt::save_resume_data_failed_alert>(a)) {
        if (Task *t = find(r->handle)) {
            savesOutstanding = std::max(0, savesOutstanding - 1);
            t->savesPending = std::max(0, t->savesPending - 1);
        }
        return;
    }
    if (auto *m = alert_cast<lt::metadata_received_alert>(a)) {
        if (findFetch(m->handle))
            m->handle.save_resume_data(lt::torrent_handle::save_info_dict);
        return;
    }
    if (auto *m = alert_cast<lt::metadata_failed_alert>(a)) {
        if (Fetch *f = findFetch(m->handle))
            f->trackerMessage = QStringLiteral("Участник прислал повреждённое описание, пробуем других");
        return;
    }
    if (auto *c = alert_cast<lt::torrent_conflict_alert>(a)) {
        Fetch *f = findFetch(c->handle) ? findFetch(c->handle) : findFetch(c->conflicting_torrent);
        Task *t = find(c->conflicting_torrent) ? find(c->conflicting_torrent) : find(c->handle);
        if (f) {
            const quint64 token = f->token;
            q->cancelFetch(token);
            emit q->metadataFailed(token, QStringLiteral("такая задача уже есть"), t ? t->id : QString());
        }
        if (t && t->online())
            t->h.clear_error();
        return;
    }

    // Трекеры
    if (auto *e = alert_cast<lt::tracker_error_alert>(a)) {
        // Трекер опрашивают с каждого адреса компьютера. Что с адреса IPv6 нельзя попасть на трекер
        // IPv4, — не ошибка: с остальных адресов он ответит.
        if (e->error == lt::errors::announce_skipped)
            return;
        const QString reason = redactServerText(QString::fromUtf8(e->failure_reason()));
        QString text = e->error == lt::errors::tracker_failure && !reason.isEmpty() ? reason : bridge::errorText(e->error);
        if (text.isEmpty())
            text = reason;
        const QString url = QString::fromUtf8(e->tracker_url());
        if (Task *t = find(e->handle)) {
            t->trackerNotes[url].received = -1;
            t->lastTrackerError = text;
            t->trackerWorking = false;
            log(*t, LogLevel::Warning, QStringLiteral("Трекер %1: %2").arg(redactTracker(url), text));
        } else if (Fetch *f = findFetch(e->handle)) {
            f->trackerMessage = QStringLiteral("Трекер %1: %2").arg(redactTracker(url), text);
        }
        return;
    }
    if (auto *w = alert_cast<lt::tracker_warning_alert>(a)) {
        if (Task *t = find(w->handle)) {
            const QString url = QString::fromUtf8(w->tracker_url());
            const QString text = redactServerText(QString::fromUtf8(w->warning_message()));
            t->trackerNotes[url].warning = text;
            log(*t, LogLevel::Warning, QStringLiteral("Трекер %1 предупреждает: %2").arg(redactTracker(url), text));
        }
        return;
    }
    if (auto *r = alert_cast<lt::tracker_reply_alert>(a)) {
        const QString url = QString::fromUtf8(r->tracker_url());
        const QString text = QStringLiteral("Трекер %1 ответил, адресов: %2").arg(redactTracker(url)).arg(r->num_peers);
        if (Task *t = find(r->handle)) {
            TrackerNote &note = t->trackerNotes[url];
            note.received = r->num_peers;
            note.warning.clear();
            t->trackerWorking = true;
            t->lastTrackerError.clear();
            log(*t, LogLevel::Info, text);
        } else if (Fetch *f = findFetch(r->handle)) {
            f->trackerMessage = text;
        }
        return;
    }

    // Диск
    if (auto *f = alert_cast<lt::file_error_alert>(a)) {
        if (Task *t = find(f->handle)) {
            const ErrorKind kind = classifyError(f->error);
            const QString file = QDir::toNativeSeparators(QString::fromUtf8(f->filename()));
            QString text;
            if (kind == ErrorKind::NoSpace)
                text = QStringLiteral("На диске закончилось место");
            else if (kind == ErrorKind::MissingFolder)
                text = QStringLiteral("Файл или папка недоступны: %1").arg(file);
            else if (kind == ErrorKind::Threat)
                text = QStringLiteral("Антивирус заблокировал файл %1: в нём угроза").arg(file);
            else if (kind == ErrorKind::AccessDenied)
                text = QStringLiteral("Нет доступа к файлу %1. Возможно, он открыт в другой программе или защищён от записи").arg(file);
            else
                text = QStringLiteral("Ошибка диска: %1 (%2)").arg(bridge::errorText(f->error), file);
            t->ltRunning = !bool(f->handle.flags() & lt::torrent_flags::paused);
            setError(*t, kind, text);
            if (probe)
                probe->wakeNow();
            scheduleSoon();
        }
        return;
    }
    if (auto *r = alert_cast<lt::fastresume_rejected_alert>(a)) {
        if (Task *t = find(r->handle))
            log(*t, LogLevel::Warning, QStringLiteral("Файлы на диске отличаются от сохранённого состояния (%1), выполняется полная проверка").arg(bridge::errorText(r->error)));
        return;
    }
    if (auto *c = alert_cast<lt::torrent_checked_alert>(a)) {
        if (Task *t = find(c->handle)) {
            const bool deliberate = t->checkWanted || (t->haveStatus && t->st.state == lt::torrent_status::checking_files);
            t->checkWanted = false;
            acceptStatus(*t, c->handle.status(lt::torrent_handle::query_accurate_download_counters));
            if (!t->hasData())
                t->contentSeen = false;
            if (deliberate) {
                const double f = t->st.total_wanted > 0 ? double(t->st.total_wanted_done) / double(t->st.total_wanted) : 0;
                log(*t, LogLevel::Info, QStringLiteral("Проверка данных закончена: готово %1").arg(fmt::percent(t->st.is_finished && !t->noneWanted() ? 1.0 : f)));
                save(*t, true);
            }
            scheduleSoon();
        }
        return;
    }
    if (auto *p = alert_cast<lt::file_prio_alert>(a)) { // новый выбор файлов вступил в силу
        if (Task *t = find(p->handle)) {
            acceptStatus(*t, p->handle.status(lt::torrent_handle::query_accurate_download_counters));
            scheduleSoon();
        }
        return;
    }
    if (auto *m = alert_cast<lt::storage_moved_alert>(a)) {
        if (Task *t = find(m->handle)) {
            t->moving = false;
            t->savePath = normDir(QString::fromUtf8(m->storage_path()));
            log(*t, LogLevel::Info, QStringLiteral("Данные теперь в папке %1").arg(QDir::toNativeSeparators(t->savePath)));
            if (t->sidestep) {
                t->resumeMove.clear();
                returnOnline(*t);
            } else if (!std::exchange(t->resumeMove, {}).isEmpty()) {
                t->checkWanted = true;
                t->h.force_recheck();
                t->st.state = lt::torrent_status::checking_resume_data; // до прихода свежего состояния
            }
            if (std::exchange(t->runWhenMoved, false)) {
                t->finishPending = false;
                runOnDone(*t);
            }
            save(*t, true);
            updateProbeTargets();
            scheduleSoon();
        }
        return;
    }
    if (auto *m = alert_cast<lt::storage_moved_failed_alert>(a)) {
        if (Task *t = find(m->handle)) {
            t->moving = false;
            const QString file = QDir::toNativeSeparators(QString::fromUtf8(m->file_path()));
            const QString text = !m->error || m->error == boost::system::errc::file_exists
                ? QStringLiteral("Перенос отменён: в новой папке уже есть файл с таким именем (%1)").arg(QFileInfo(file).fileName())
                : QStringLiteral("Не удалось перенести данные: %1").arg(bridge::errorText(m->error))
                      + (t->resumeMove.isEmpty() ? QString() : QStringLiteral(". Часть файлов осталась в %1").arg(QDir::toNativeSeparators(t->resumeMove)));
            if (!t->resumeMove.isEmpty()) {
                // Половина файлов там, половина здесь. Пока перенос не закончен, задача стоит: иначе она
                // начала бы загружать заново то, что уже переехало.
                takeOffline(*t);
                setError(*t, m->error ? classifyError(m->error) : ErrorKind::Other, text);
                save(*t, true);
                scheduleSoon();
                return;
            }
            log(*t, LogLevel::Error, text);
            emit q->taskFailed(t->id, t->meta->name, text);
            if (std::exchange(t->runWhenMoved, false)) {
                t->finishPending = false;
                runOnDone(*t);
            }
            if (t->sidestep)
                returnOnline(*t);
            save(*t, true);
            scheduleSoon();
        }
        return;
    }

    // Сеть
    if (auto *l = alert_cast<lt::listen_succeeded_alert>(a)) {
        if (l->socket_type == lt::socket_type_t::tcp) {
            stats.listening = true;
            stats.listenPort = l->port;
            stats.listenError.clear();
        }
        return;
    }
    if (auto *l = alert_cast<lt::listen_failed_alert>(a)) {
        const QString text = QStringLiteral("Порт %1 недоступен: %2").arg(l->port).arg(bridge::errorText(l->error));
        if (!stats.listening)
            stats.listenError = text;
        logWarn(text);
        return;
    }
    if (auto *p = alert_cast<lt::portmap_alert>(a)) {
        stats.portMapping = QStringLiteral("Роутер открыл порт %1.").arg(p->external_port);
        logInfo(stats.portMapping);
        return;
    }
    if (auto *p = alert_cast<lt::portmap_error_alert>(a)) {
        const QString text = QStringLiteral("Роутер не открыл порт автоматически: %1").arg(bridge::errorText(p->error));
        if (!stats.portMapping.startsWith(QStringLiteral("Роутер открыл"))) // достаточно одного из двух способов
            stats.portMapping = text + QLatin1Char('.');
        logWarn(text);
        return;
    }
    if (auto *e = alert_cast<lt::torrent_error_alert>(a)) {
        if (Task *t = find(e->handle); t && t->err == ErrorKind::None && e->error) {
            t->ltRunning = false;
            setError(*t, classifyError(e->error), QStringLiteral("Ошибка: %1").arg(bridge::errorText(e->error)));
        }
        return;
    }
    if (auto *h = alert_cast<lt::hash_failed_alert>(a)) {
        if (Task *t = find(h->handle)) {
            ++t->hashFails;
            log(*t, LogLevel::Warning, QStringLiteral("Часть %1 пришла повреждённой и будет загружена заново").arg(static_cast<int>(h->piece_index) + 1));
        }
        return;
    }
    if (auto *s = alert_cast<lt::session_error_alert>(a)) {
        logError(QStringLiteral("Ошибка сеанса: %1").arg(bridge::errorText(s->error)));
        return;
    }
}

} // namespace nord
