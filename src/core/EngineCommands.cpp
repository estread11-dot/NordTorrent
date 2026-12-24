// Команды пользователя: добавление, запуск, очередь, перенос, удаление,
// а также сведения для нижней панели.
#include "core/EngineImpl.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QThreadPool>

#include <algorithm>
#include <span>

#include "core/AtomicFile.h"
#include "core/Format.h"
#include "core/Log.h"
#include "core/PathGuard.h"
#include "core/Redact.h"

#pragma warning(push, 0)
#include <libtorrent/announce_entry.hpp>
#include <libtorrent/error_code.hpp>
#include <libtorrent/hasher.hpp>
#include <libtorrent/load_torrent.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/peer_info.hpp>
#include <libtorrent/write_resume_data.hpp>
#pragma warning(pop)

#include <windows.h>
#include <objbase.h>

namespace nord {

using bridge::qs;
using bridge::ss;

void Engine::applySettings(const Settings &settings)
{
    const Settings old = d->settings;
    d->settings = settings;
    if (!d->ses || d->closing)
        return;
    const bool readdressed = old.bindAddress != settings.bindAddress;
    if (old.port != settings.port || readdressed)
        d->stats.listening = false;
    if (old.bindAdapter != settings.bindAdapter || !settings.bindAdapter.isEmpty())
        d->checkAdapter(); // заодно проверит дорогу к прокси, прежде чем о нём узнает сеанс
    if (old.port != settings.port || readdressed || old.upnp != settings.upnp || old.natpmp != settings.natpmp)
        d->stats.portMapping.clear();
    d->updateHold();
    d->ses->apply_settings(d->buildPack());
    // Новый путь в сеть действует только для новых соединений, поэтому прежние закрываем.
    const auto proxy = [](const Settings &s) {
        return s.proxied() && (s.proxyPeers || s.proxyStrict) ? QStringLiteral("%1 %2 %3").arg(s.proxyType).arg(s.proxyPort).arg(s.proxyHost) : QString();
    };
    const bool rerouted = (readdressed && !settings.bindAddress.isEmpty()) || (!proxy(settings).isEmpty() && proxy(settings) != proxy(old));
    if (rerouted && !d->sessionPaused)
        d->reconnect();
    d->applyLimits(true);
    if (old.limitLocalPeers != settings.limitLocalPeers || old.limitUtp != settings.limitUtp)
        d->applyPeerClasses();
    for (auto &[id, t] : d->tasks) {
        if (t->online() && old.maxConnectionsPerTask != settings.maxConnectionsPerTask)
            t->h.set_max_connections(settings.maxConnectionsPerTask);
        d->applyOptions(*t);
    }
    emit statsUpdated(d->stats); // новые пределы видны сразу, а не через секунду
    d->scheduleSoon();
}

void Engine::resetTraffic()
{
    d->stats.days.clear();
    d->saveTotals();
    emit statsUpdated(d->stats);
    d->scheduleSoon();
}

// ---------------------------------------------------------------- Добавление

void Engine::add(const AddRequest &request, quint64 token)
{
    QString id;
    bool duplicate = false;
    const QString error = d->addTask(request, &id, &duplicate);
    emit addFinished(token, id, error, duplicate);
}

// Файлы, которых касается участок потока данных торрента. В описании они идут по порядку.
static std::span<const FileEntry> filesIn(const Task &t, qint64 from, qint64 to)
{
    const auto &all = t.meta->files;
    const auto first = std::partition_point(all.begin(), all.end(), [&](const FileEntry &f) { return f.offset + f.size <= from; });
    const auto last = std::partition_point(first, all.end(), [&](const FileEntry &f) { return f.offset < to; });
    return {first, last};
}

// Совпадает ли часть торрента с тем, что лежит на диске.
static bool pieceOnDisk(const Task &t, const QString &folder, qint64 piece)
{
    const qint64 from = piece * t.meta->pieceLength, size = std::min<qint64>(t.meta->pieceLength, t.atp.ti->total_size() - from);
    if (size <= 0)
        return false;
    QByteArray data(size, '\0');
    for (const FileEntry &f : filesIn(t, from, from + size)) {
        const qint64 begin = std::max(from, f.offset), end = std::min(from + size, f.offset + f.size);
        QFile file(joinPath(folder, f.path));
        if (begin < end && (!file.open(QIODevice::ReadOnly) || !file.seek(begin - f.offset) || file.read(data.data() + (begin - from), end - begin) != end - begin))
            return false;
    }
    return lt::hasher(lt::span<const char>(data.constData(), data.size())).final() == t.atp.ti->hash_for_piece(lt::piece_index_t(int(piece)));
}

// Можно ли доверить libtorrent невыбранный файл, который уже лежит в папке. Можно, если писать в
// него будет нечего: части, общие с выбранными соседями, уже на месте.
static bool isOurs(const Task &t, const QString &folder, const FileEntry &f, qint64 *budget)
{
    if (fileSizeOnDisk(joinPath(folder, f.path)) != f.size)
        return false;
    const qint64 length = t.meta->pieceLength, first = f.offset / length, last = (f.offset + f.size - 1) / length;
    if ((*budget -= 3 * length) < 0)
        return true; // таких файлов очень много, читать их все было бы слишком долго
    const auto safe = [&](qint64 piece) {
        const auto files = filesIn(t, piece * length, (piece + 1) * length);
        return std::none_of(files.begin(), files.end(), [&](const FileEntry &n) { return n.size > 0 && t.priorities.value(n.index, PrioNormal) > 0; })
               || pieceOnDisk(t, folder, piece);
    };
    if (safe(first) && (last == first || safe(last)))
        return true;
    // Сосед ещё не загружен. Песню или текст могли поправить, не изменив размера, а большой файл — это
    // видео или архив: если его середина из этой раздачи, то и края тоже.
    return f.size >= 50 * 1024 * 1024 && last - first >= 2 && pieceOnDisk(t, folder, first + 1);
}

// Файл не выбран для загрузки, а в папке уже лежит другой с таким же именем. Край соседней части
// libtorrent дописала бы прямо в него, поэтому у торрента этот файл получает свободное имя.
QVector<int> sidestepFiles(Task &t, const QString &folder)
{
    if (!t.meta->hashV2.isEmpty())
        return {}; // в новых торрентах общих частей у файлов нет
    qint64 budget = 512LL * 1024 * 1024;
    QSet<QString> taken;
    for (const FileEntry &f : t.meta->files)
        taken.insert(f.path.toCaseFolded());
    QVector<int> moved;
    for (const FileEntry &f : t.meta->files) {
        if (t.priorities.value(f.index, PrioNormal) > 0 || f.size <= 0)
            continue;
        bool begun = false; // эта задача его уже загружала: файл наш, хоть и не целый
        for (qint64 p = f.offset / t.meta->pieceLength; p <= (f.offset + f.size - 1) / t.meta->pieceLength && !begun; ++p)
            begun = p < t.atp.have_pieces.size() && t.atp.have_pieces[lt::piece_index_t(int(p))];
        if (begun || fileSizeOnDisk(joinPath(folder, f.path)) <= 0 || isOurs(t, folder, f, &budget))
            continue;
        const qsizetype slash = f.path.lastIndexOf(QLatin1Char('/')), dot = f.path.lastIndexOf(QLatin1Char('.'));
        const qsizetype stem = dot > slash + 1 ? dot : f.path.size();
        QString fresh;
        for (int n = 2; fresh.isEmpty() || taken.contains(fresh.toCaseFolded()) || QFileInfo::exists(joinPath(folder, fresh)); ++n)
            fresh = QStringLiteral("%1 (%2)").arg(f.path.left(stem)).arg(n) + f.path.mid(stem);
        taken.insert(fresh.toCaseFolded());
        t.atp.renamed_files[lt::file_index_t(f.index)] = ss(QString(fresh).replace(QLatin1Char('/'), QLatin1Char('\\')));
        moved << f.index;
    }
    if (!moved.isEmpty()) {
        t.meta = bridge::metaOf(t.atp);
        t.applyTitle();
    }
    return moved;
}

QString Engine::Impl::addTask(const AddRequest &request, QString *id, bool *duplicate)
{
    if (closing || !ses)
        return QStringLiteral("Программа завершает работу.");

    auto t = std::make_unique<Task>();
    if (request.fetchToken) {
        const auto it = fetches.find(request.fetchToken);
        if (it == fetches.end() || !it->second->ready)
            return QStringLiteral("Описание раздачи больше не доступно. Вставьте ссылку ещё раз.");
        t->atp = it->second->atp;
        t->forgetPieces();
        t->atp.piece_priorities.clear();
        t->atp.active_time = t->atp.finished_time = t->atp.seeding_time = 0;
        t->atp.completed_time = 0;
    } else {
        lt::error_code ec;
        try {
            t->atp = lt::load_torrent_buffer({request.torrentData.constData(), request.torrentData.size()}, ec, bridge::limits());
        } catch (const std::exception &e) {
            return QString::fromUtf8(e.what());
        }
        if (ec)
            return bridge::errorText(ec);
        bridge::applySafeNames(t->atp);
    }
    const QString title = request.title.trimmed();
    if (!request.subfolder || (!title.isEmpty() && title != qs(t->atp.ti ? t->atp.ti->name() : std::string())))
        bridge::arrangeFiles(t->atp, title, request.subfolder);
    t->meta = bridge::metaOf(t->atp);
    if (!t->meta)
        return QStringLiteral("В файле нет описания торрента.");
    t->id = t->meta->id;
    if (title != t->meta->name)
        t->title = title;
    t->applyTitle();

    if (Task *old = findByHashes(t->meta->hashV1, t->meta->hashV2)) {
        *id = old->id;
        *duplicate = true;
        if (request.fetchToken)
            q->cancelFetch(request.fetchToken);
        return QStringLiteral("Такая задача уже есть в списке.");
    }

    t->savePath = normDir(request.savePath);
    if (!QDir::isAbsolutePath(t->savePath))
        return QStringLiteral("Укажите полный путь к папке.");
    t->atp.added_time = nowSec();
    t->addedAt = nowSec();
    t->label = request.label.trimmed();
    t->ownContent = request.ownContent;
    t->mode = request.start ? RunMode::Running : RunMode::Stopped;
    t->opt = request.options;
    if (request.trackers) {
        t->atp.trackers.clear();
        t->atp.tracker_tiers.clear();
        for (const TrackerEntry &e : *request.trackers) {
            t->atp.trackers.push_back(ss(e.url));
            t->atp.tracker_tiers.push_back(e.tier);
        }
    }
    if (request.webSeeds) {
        t->atp.url_seeds.clear();
        for (const QString &u : *request.webSeeds)
            t->atp.url_seeds.push_back(ss(u));
    }
    t->trackerCount = int(t->atp.trackers.size());
    t->priorities = request.priorities.size() == t->meta->fileCountRaw ? request.priorities
                                                                       : QVector<int>(t->meta->fileCountRaw, PrioNormal);
    t->recountWanted();

    const QString shownPath = QDir::toNativeSeparators(t->savePath);
    const DiskInfo info = probeDisk(t->savePath);
    if (!info.rootExists)
        return QStringLiteral("Диск или сетевая папка недоступны: %1").arg(shownPath);
    const qsizetype spared = sidestepFiles(*t, t->savePath).size();
    if (!info.folderExists && !QDir().mkpath(t->savePath))
        return QStringLiteral("Не удалось создать папку %1. Проверьте права на запись.").arg(shownPath);
    QString culprit;
    switch (paths::checkAll(t->savePath, relPaths(*t), &culprit)) {
    case paths::Verdict::Ok: break;
    case paths::Verdict::BadPath:
        return QStringLiteral("Торрент содержит опасный путь и не может быть добавлен.");
    case paths::Verdict::LeadsOutside:
        return QStringLiteral("«%1» — ссылка, ведущая за пределы выбранной папки. Выберите другую папку.").arg(QDir::toNativeSeparators(culprit));
    }

    // Запоминаем, какие файлы здесь уже были: при удалении данных это поможет не тронуть чужое.
    for (const FileEntry &f : t->meta->files)
        if (fileSizeOnDisk(joinPath(t->savePath, f.path)) >= 0)
            t->preexisting.insert(f.index);
    t->checkWanted = !t->preexisting.isEmpty(); // есть что проверить даже без запуска
    if (request.skipCheck) {
        // Верим на слово, только если все файлы на месте и нужного размера.
        t->trustFiles = std::all_of(t->meta->files.begin(), t->meta->files.end(),
                                    [&](const FileEntry &f) { return fileSizeOnDisk(joinPath(t->savePath, f.path)) == f.size; });
        t->checkWanted = t->checkWanted && !t->trustFiles;
    }

    Task &ref = *t;
    tasks.emplace(ref.id, std::move(t));
    request.toTop ? order.push_front(ref.id) : order.push_back(ref.id);
    quiet = true;
    QString error;
    const bool ok = bringOnline(ref, &error);
    quiet = false;
    if (!ok) {
        if (error.isEmpty())
            error = ref.errText;
        order.removeAll(ref.id);
        tasks.erase(ref.id);
        return error;
    }
    if (request.fetchToken) {
        fetches.erase(request.fetchToken);
        // По magnet-ссылке файла .torrent не было — собираем его из полученного описания.
        if (settings.torrentCopyOn) {
            const std::vector<char> buf = lt::write_torrent_file_buf(ref.atp, lt::write_flags::allow_missing_piece_layer);
            keepTorrentCopy(ref, QByteArray(buf.data(), qsizetype(buf.size())));
        }
    } else {
        keepTorrentCopy(ref, request.torrentData);
    }
    ++totals.added;

    renumber();
    ref.shown = describe(ref);
    ref.programState = programState(ref);
    emit q->tasksAdded({ref.shown});
    log(ref, LogLevel::Info,
        request.ownContent ? QStringLiteral("Раздача создана из файлов в папке %1").arg(shownPath)
                           : QStringLiteral("Задача добавлена, папка %1").arg(shownPath));
    if (spared > 0)
        log(ref, LogLevel::Info, QStringLiteral("В папке есть ваши файлы с теми же именами, которые вы не выбрали (%1). Они останутся нетронутыми").arg(spared));
    if (ref.trustFiles)
        log(ref, LogLevel::Info, QStringLiteral("Файлы приняты без проверки хеша, как вы просили"));
    else if (!ref.preexisting.isEmpty())
        log(ref, LogLevel::Info, QStringLiteral("В папке уже есть файлы задачи (%1), проверяем их").arg(ref.preexisting.size()));
    save(ref, true);
    saveOrder();
    updateProbeTargets();
    scheduleSoon();
    *id = ref.id;
    return {};
}

void Engine::fetchMetadata(quint64 token, const QString &uri)
{
    if (d->closing || !d->ses)
        return;
    lt::error_code ec;
    lt::add_torrent_params p = lt::parse_magnet_uri(ss(uri), ec);
    if (ec) {
        emit metadataFailed(token, bridge::errorText(ec), {});
        return;
    }
    if (Task *old = d->findByHashes(bridge::hexOf(p.info_hashes.v1), bridge::hexOf(p.info_hashes.v2))) {
        emit metadataFailed(token, QStringLiteral("такая задача уже есть"), old->id);
        return;
    }
    QDir().mkpath(d->profile.metadataDir());
    p.save_path = ss(QDir::toNativeSeparators(d->profile.metadataDir()));
    using namespace lt::torrent_flags;
    // default_dont_download: содержимое не запрашивается, пока пользователь не выберет файлы.
    p.flags = default_dont_download | update_subscribe | duplicate_is_error | apply_ip_filter;
    if (!d->settings.pex)
        p.flags |= disable_pex;
    const lt::torrent_handle h = d->ses->add_torrent(std::move(p), ec);
    if (ec || !h.is_valid()) {
        emit metadataFailed(token, ec == lt::errors::duplicate_torrent ? QStringLiteral("эта ссылка уже открыта в другом окне") : bridge::errorText(ec), {});
        return;
    }
    auto f = std::make_unique<Fetch>();
    f->token = token;
    f->h = h;
    d->fetchByHandle[h.id()] = f.get();
    d->fetches.emplace(token, std::move(f));
}

void Engine::cancelFetch(quint64 token)
{
    const auto it = d->fetches.find(token);
    if (it == d->fetches.end())
        return;
    if (it->second->h.is_valid()) {
        d->fetchByHandle.erase(it->second->h.id());
        if (d->ses)
            d->ses->remove_torrent(it->second->h, lt::session_handle::delete_partfile);
    }
    d->fetches.erase(it);
}

// ---------------------------------------------------------------- Управление

void Engine::startTasks(const QStringList &ids, bool forced)
{
    for (Task *t : d->resolve(ids)) {
        if (t->mode == RunMode::Running && t->forced == forced && t->err == ErrorKind::None)
            continue;
        if (t->limitReached) {
            t->limitReached = false;
            t->limitWaived = true;
        }
        t->mode = RunMode::Running;
        t->forced = forced;
        t->metaDirty = true;
        t->autoRetries = 0;
        d->clearError(*t);
        QString error;
        if (t->online() ? !d->preflight(*t) : !d->bringOnline(*t, &error)) {
            if (t->err == ErrorKind::None)
                d->setError(*t, ErrorKind::Other, error);
            continue;
        }
        d->log(*t, LogLevel::Info, forced ? QStringLiteral("Принудительный запуск вне очереди") : QStringLiteral("Запущено"));
    }
    d->scheduleSoon();
}

void Engine::pauseTasks(const QStringList &ids)
{
    for (Task *t : d->resolve(ids)) {
        if (t->mode != RunMode::Running)
            continue;
        t->mode = RunMode::Paused;
        t->forced = false;
        t->checkWanted = false;
        t->metaDirty = true;
        d->log(*t, LogLevel::Info, QStringLiteral("Приостановлено"));
    }
    d->scheduleSoon();
}

void Engine::stopTasks(const QStringList &ids)
{
    for (Task *t : d->resolve(ids)) {
        if (t->mode == RunMode::Stopped)
            continue;
        t->mode = RunMode::Stopped;
        t->forced = false;
        t->checkWanted = false;
        t->metaDirty = true;
        d->log(*t, LogLevel::Info, QStringLiteral("Остановлено"));
    }
    d->scheduleSoon();
}

void Engine::recheck(const QStringList &ids)
{
    for (Task *t : d->resolve(ids)) {
        if (t->moving)
            continue;
        d->clearError(*t);
        QString error;
        if (t->online() ? !d->preflight(*t) : !d->bringOnline(*t, &error)) {
            if (t->err == ErrorKind::None)
                d->setError(*t, ErrorKind::Other, error);
            continue;
        }
        d->dropStreamsOf(*t, QStringLiteral("Файлы торрента проверяются заново."));
        d->setRunning(*t, false);
        t->checkWanted = true;
        t->atp.have_pieces.clear();
        t->h.force_recheck();
        t->st.state = lt::torrent_status::checking_resume_data; // до прихода свежего состояния
        d->log(*t, LogLevel::Info, QStringLiteral("Начата повторная проверка данных"));
    }
    d->scheduleSoon();
}

void Engine::reannounce(const QStringList &ids)
{
    for (Task *t : d->resolve(ids)) {
        if (!t->online() || !t->allowed)
            continue;
        t->h.force_reannounce(0, -1, lt::torrent_handle::ignore_min_interval);
        if (!t->meta->isPrivate && d->dhtWorks())
            t->h.force_dht_announce();
        d->log(*t, LogLevel::Info, QStringLiteral("Запрошено обновление у трекеров"));
    }
}

void Engine::moveInQueue(const QStringList &ids, QueueMove move)
{
    const QSet<QString> set(ids.begin(), ids.end());
    const auto chosen = [&](const QString &id) { return set.contains(id); };
    // Загрузки и раздачи стоят в двух независимых очередях.
    QStringList loading, ready;
    for (const QString &id : std::as_const(d->order))
        (d->find(id)->complete() ? ready : loading) << id;
    for (QStringList *o : {&loading, &ready}) {
        switch (move) {
        case QueueMove::Up:
            for (int i = 1; i < o->size(); ++i)
                if (chosen(o->at(i)) && !chosen(o->at(i - 1)))
                    o->swapItemsAt(i, i - 1);
            break;
        case QueueMove::Down:
            for (int i = int(o->size()) - 2; i >= 0; --i)
                if (chosen(o->at(i)) && !chosen(o->at(i + 1)))
                    o->swapItemsAt(i, i + 1);
            break;
        case QueueMove::Top:
            std::stable_partition(o->begin(), o->end(), chosen);
            break;
        case QueueMove::Bottom:
            std::stable_partition(o->begin(), o->end(), [&](const QString &id) { return !chosen(id); });
            break;
        }
    }
    d->order = loading + ready;
    d->saveOrder();
    d->scheduleSoon();
}

void Engine::setFilePriorities(const QString &id, const QVector<int> &priorities)
{
    Task *t = d->find(id);
    if (!t || priorities.size() != t->meta->fileCountRaw || priorities == t->priorities)
        return;
    t->priorities = priorities;
    t->partsDropped = false;
    t->recountWanted();
    t->metaDirty = true;
    // Галочку сняли с файла, который лежал здесь раньше: обходим его, как при добавлении.
    if (std::any_of(t->preexisting.cbegin(), t->preexisting.cend(), [&](int i) { return priorities.value(i) <= 0; })) {
        if (!t->online() || t->moving) {
            t->sidestep = true; // сейчас до файлов не добраться
        } else {
            Task probe;
            probe.atp = t->h.get_resume_data(lt::torrent_handle::save_info_dict);
            probe.meta = t->meta;
            probe.priorities = priorities;
            if (!sidestepFiles(probe, t->savePath).isEmpty()) {
                d->dropStreamsOf(*t, QStringLiteral("Файлы торрента проверяются заново."));
                t->sidestep = true;
                d->returnOnline(*t);
            }
        }
    }
    if (t->online())
        t->h.prioritize_files(d->ltPriorities(priorities)); // подтверждение — file_prio_alert
    int wanted = 0;
    for (const FileEntry &f : t->meta->files)
        wanted += priorities.value(f.index) > 0;
    d->log(*t, LogLevel::Info, QStringLiteral("Выбрано файлов: %1 из %2").arg(wanted).arg(t->meta->files.size()));
    QStringList given; // просмотр файла, от загрузки которого отказались
    for (const auto &[key, s] : d->streams)
        if (s->task == id && priorities.value(s->file.index) <= 0 && !s->complete())
            given << key;
    for (const QString &key : std::as_const(given))
        d->dropStream(key, QStringLiteral("Этот файл исключён из загрузки."));
    d->scheduleSoon();
}

void Engine::setLabel(const QStringList &ids, const QString &label)
{
    for (Task *t : d->resolve(ids)) {
        t->label = label.trimmed();
        t->metaDirty = true;
    }
    d->publish();
}

void Engine::setLimits(const QStringList &ids, int down, int up)
{
    for (Task *t : d->resolve(ids)) {
        TorrentOptions o = t->opt;
        o.downLimit = std::max(0, down);
        o.upLimit = std::max(0, up);
        setOptions({t->id}, o);
    }
}

void Engine::setOptions(const QStringList &ids, const TorrentOptions &options)
{
    for (Task *t : d->resolve(ids)) {
        const TorrentOptions old = t->opt;
        if (old == options)
            continue;
        t->opt = options;
        t->metaDirty = true;
        if (old.ownGoal != options.ownGoal || old.ratioGoal != options.ratioGoal || old.seedTimeGoalMin != options.seedTimeGoalMin
            || old.seedsGoal != options.seedsGoal)
            t->limitWaived = false;
        d->applyOptions(*t);
        if (old.downLimit != options.downLimit || old.upLimit != options.upLimit)
            d->log(*t, LogLevel::Info, QStringLiteral("Лимит скорости: приём %1, отдача %2").arg(fmt::limit(options.downLimit), fmt::limit(options.upLimit)));
    }
    d->publish();
}

void Engine::setWebSeeds(const QString &id, const QStringList &urls)
{
    Task *t = d->find(id);
    if (!t)
        return;
    t->metaDirty = true;
    t->atp.url_seeds.clear();
    for (const QString &u : urls)
        t->atp.url_seeds.push_back(ss(u));
    if (t->online()) {
        for (const std::string &u : t->h.url_seeds())
            if (!urls.contains(qs(u)))
                t->h.remove_url_seed(u);
        for (const std::string &u : t->atp.url_seeds)
            t->h.add_url_seed(u);
    }
    d->log(*t, LogLevel::Info, QStringLiteral("Список веб-сидов изменён, всего: %1").arg(urls.size()));
}

void Engine::setTrackers(const QString &id, const QVector<TrackerEntry> &trackers)
{
    Task *t = d->find(id);
    if (!t)
        return;
    t->trackerNotes.clear();
    t->lastTrackerError.clear();
    t->trackerWorking = false;
    t->trackerCount = int(trackers.size());
    t->metaDirty = true;
    t->atp.trackers.clear();
    t->atp.tracker_tiers.clear();
    std::vector<lt::announce_entry> list;
    for (const TrackerEntry &e : trackers) {
        lt::announce_entry ae(ss(e.url));
        ae.tier = std::uint8_t(std::clamp(e.tier, 0, 255));
        list.push_back(std::move(ae));
        t->atp.trackers.push_back(ss(e.url));
        t->atp.tracker_tiers.push_back(e.tier);
    }
    if (t->online()) {
        t->h.replace_trackers(list);
        if (t->allowed && !list.empty())
            t->h.force_reannounce();
    }
    d->log(*t, LogLevel::Info, QStringLiteral("Список трекеров изменён, всего: %1").arg(trackers.size()));
    if (d->watched == id)
        d->publishDetails();
}

void Engine::requestSources(const QString &id, quint64 token)
{
    QVector<TrackerEntry> trackers;
    QStringList webSeeds;
    if (Task *t = d->find(id)) {
        if (t->online()) {
            for (const lt::announce_entry &e : t->h.trackers())
                trackers.push_back({qs(e.url), e.tier});
            for (const std::string &u : t->h.url_seeds())
                webSeeds << qs(u);
        } else {
            for (size_t i = 0; i < t->atp.trackers.size(); ++i)
                trackers.push_back({qs(t->atp.trackers[i]), i < t->atp.tracker_tiers.size() ? t->atp.tracker_tiers[i] : 0});
            for (const std::string &u : t->atp.url_seeds)
                webSeeds << qs(u);
        }
    }
    emit sourcesReady(token, trackers, webSeeds);
}

// ---------------------------------------------------------------- Перенос

// Ключи файлов задачи для сравнения с файлами других задач.
static QSet<QString> fileKeys(const Task &t)
{
    const QString base = paths::resolvedDirKey(t.savePath);
    QSet<QString> out;
    out.reserve(t.meta->files.size());
    for (const FileEntry &f : t.meta->files)
        out.insert(joinPath(base, f.path.toCaseFolded()));
    return out;
}

void Engine::moveStorage(const QString &id, const QString &folder)
{
    Task *t = d->find(id);
    if (!t)
        return;
    const auto fail = [&](const QString &text) {
        d->log(*t, LogLevel::Error, text);
        emit taskFailed(t->id, t->meta->name, text);
    };
    const QString target = normDir(folder);
    if (!QDir::isAbsolutePath(target))
        return fail(QStringLiteral("Укажите полный путь к папке."));
    if (!t->online() || t->moving || t->checking())
        return fail(QStringLiteral("Сейчас перенос невозможен: дождитесь окончания проверки или доступа к данным."));
    if (paths::resolvedDirKey(target) == paths::resolvedDirKey(t->savePath))
        return;
    // Общие с другой раздачей файлы переносить нельзя: она их потеряет.
    const QSet<QString> mine = fileKeys(*t);
    for (const auto &[otherId, o] : d->tasks)
        if (o.get() != t && fileKeys(*o).intersects(mine))
            return fail(QStringLiteral("Перенос отменён: файлы используются также задачей «%1».").arg(o->meta->name));
    const DiskInfo info = probeDisk(target);
    const QString shownTarget = QDir::toNativeSeparators(target);
    if (!info.rootExists)
        return fail(QStringLiteral("Папка назначения недоступна: %1").arg(shownTarget));
    QString culprit;
    if (paths::checkAll(target, d->relPaths(*t), &culprit) != paths::Verdict::Ok
        || paths::checkAll(t->savePath, d->relPaths(*t), &culprit) != paths::Verdict::Ok)
        return fail(QStringLiteral("Перенос отменён: «%1» ведёт за пределы папки задачи.").arg(QDir::toNativeSeparators(culprit)));
    const bool sameDisk = target.left(2).compare(t->savePath.left(2), Qt::CaseInsensitive) == 0;
    if (!sameDisk && info.freeBytes >= 0 && info.freeBytes < t->st.total_done)
        return fail(QStringLiteral("Перенос отменён: в папке назначения свободно %1, нужно %2.").arg(fmt::bytes(info.freeBytes), fmt::bytes(t->st.total_done)));
    // Часть файлов там уже может лежать с прошлой попытки, которую прервали. Иначе занятых имён быть не
    // должно: проверяем сами, чтобы при перезапуске не принять чужой файл за свою недописанную копию.
    const bool again = !t->resumeMove.isEmpty() && paths::resolvedDirKey(t->resumeMove) == paths::resolvedDirKey(target);
    for (const FileEntry &f : t->meta->files)
        if (!again && QFileInfo::exists(joinPath(target, f.path)))
            return fail(QStringLiteral("Перенос отменён: в новой папке уже есть файл с таким именем (%1)").arg(f.path.section(QLatin1Char('/'), -1)));
    t->moving = true;
    t->movingTo = target;
    d->log(*t, LogLevel::Info, QStringLiteral("Перенос данных в %1").arg(shownTarget));
    t->h.move_storage(ss(QDir::toNativeSeparators(target)), again ? lt::move_flags_t::always_replace_files : lt::move_flags_t::fail_if_exist);
    d->save(*t, true); // если программу прервут, станет ясно, где искать данные
    d->publish();
}

// Указывает задаче другую папку. Файлы не переносятся, а проверяются на новом месте.
void Engine::relocate(const QString &id, const QString &folder)
{
    Task *t = d->find(id);
    if (!t || t->moving)
        return;
    const QString target = normDir(folder);
    const QString shownTarget = QDir::toNativeSeparators(target);
    const auto fail = [&](const QString &text) { emit taskFailed(t->id, t->meta->name, text); };
    if (!QDir::isAbsolutePath(target))
        return fail(QStringLiteral("Укажите полный путь к папке."));
    QString culprit;
    if (paths::checkAll(target, d->relPaths(*t), &culprit) != paths::Verdict::Ok)
        return fail(QStringLiteral("«%1» ведёт за пределы выбранной папки.").arg(QDir::toNativeSeparators(culprit)));
    if (!probeDisk(target).rootExists || !QDir().mkpath(target))
        return fail(QStringLiteral("Папка недоступна: %1").arg(shownTarget));

    d->dropStreamsOf(*t, QStringLiteral("Для торрента указана другая папка."));
    d->takeOffline(*t); // вернётся уже с новой папкой, и libtorrent проверит там всё заново
    t->savePath = target;
    t->forgetPieces();
    sidestepFiles(*t, target); // там могут лежать и чужие файлы
    t->sidestep = false;
    t->resumeMove.clear();
    t->preexisting.clear();
    for (const FileEntry &f : t->meta->files)
        if (fileSizeOnDisk(joinPath(target, f.path)) >= 0)
            t->preexisting.insert(f.index);
    t->checkWanted = !t->preexisting.isEmpty();
    d->log(*t, LogLevel::Info, QStringLiteral("Указана папка %1, найдено файлов задачи: %2").arg(shownTarget).arg(t->preexisting.size()));
    d->clearError(*t);
    t->trustFiles = t->contentSeen = false;
    t->atp.flags &= ~lt::torrent_flags::seed_mode;
    t->metaDirty = true;
    const qint64 completed = std::exchange(t->completedAt, 0); // папка может оказаться и пустой
    QString error;
    if (d->bringOnline(*t, &error))
        t->completedAt = completed; // а если нет — выяснится после проверки
    else if (t->err == ErrorKind::None)
        d->setError(*t, ErrorKind::Other, error);
    d->updateProbeTargets();
    d->scheduleSoon();
}

// ---------------------------------------------------------------- Удаление

void Engine::planDelete(const QStringList &ids, quint64 token)
{
    DeletePlan plan;
    const QSet<QString> removing(ids.begin(), ids.end());

    // Файлы остающихся задач неприкосновенны.
    QHash<QString, QString> others; // ключ пути -> имя задачи
    for (const auto &[id, o] : d->tasks)
        if (!removing.contains(id))
            for (const QString &k : fileKeys(*o))
                others.insert(k, o->meta->name);

    QSet<QString> counted;
    for (Task *t : d->resolve(ids)) {
        DeletePlan::Item item;
        item.id = t->id;
        item.name = t->meta->name;
        item.savePath = t->savePath;
        item.ownContent = t->ownContent;
        std::vector<std::int64_t> done;
        if (t->online())
            done = t->h.file_progress();
        const QString base = paths::resolvedDirKey(t->savePath);
        QSet<QString> dirs;
        for (const FileEntry &f : t->meta->files) {
            const QString full = joinPath(t->savePath, f.path);
            const qint64 size = fileSizeOnDisk(full);
            if (size < 0)
                continue;
            if (paths::check(t->savePath, f.path) != paths::Verdict::Ok) {
                plan.unsafeFiles << full;
                continue;
            }
            const QString key = joinPath(base, f.path.toCaseFolded());
            if (const auto it = others.constFind(key); it != others.constEnd()) {
                plan.sharedFiles << full;
                if (!plan.sharedWith.contains(*it))
                    plan.sharedWith << *it;
                continue;
            }
            // Наш файл — тот, что создала эта задача, либо тот, чьё содержимое прошло проверку.
            const qint64 have = size_t(f.index) < done.size() ? done[size_t(f.index)] : 0;
            const bool created = !t->preexisting.contains(f.index) && t->priorities.value(f.index, PrioNormal) > 0;
            const bool empty = f.size == 0 && size == 0 && t->ownContent;
            // Соседняя часть могла задеть невыбранный файл краем: этого мало, чтобы считать его нашим.
            const bool skipped = t->preexisting.contains(f.index) && t->priorities.value(f.index, PrioNormal) <= 0;
            const bool verified = skipped ? f.size > 0 && have >= f.size : have > 0;
            if (!verified && !created && !empty) {
                plan.foreignFiles << full;
                continue;
            }
            for (qsizetype slash = f.path.lastIndexOf(QLatin1Char('/')); slash > 0; slash = f.path.lastIndexOf(QLatin1Char('/'), slash - 1))
                dirs.insert(f.path.left(slash));
            if (counted.contains(key))
                continue;
            counted.insert(key);
            item.files << f.path;
            ++plan.fileCount;
            plan.totalSize += size;
        }
        item.folders = QStringList(dirs.begin(), dirs.end());
        std::sort(item.folders.begin(), item.folders.end(), [](const QString &a, const QString &b) {
            return a.count(QLatin1Char('/')) > b.count(QLatin1Char('/'));
        });
        plan.items << item;
    }
    emit deletePlanReady(token, plan);
}

void Engine::remove(const QStringList &ids, bool torrentCopies)
{
    QStringList gone;
    for (Task *t : d->resolve(ids)) {
        if (torrentCopies && t->torrentCopy.endsWith(QLatin1String(".torrent"), Qt::CaseInsensitive) && QFileInfo::exists(t->torrentCopy))
            QFile::moveToTrash(t->torrentCopy);
        logInfo(QStringLiteral("[%1] Задача убрана из списка").arg(t->meta->name.left(60)));
        d->dropStreamsOf(*t, QStringLiteral("Торрент удалён из списка."));
        if (t->online()) {
            d->byHandle.erase(t->h.id());
            d->ses->remove_torrent(t->h, lt::session_handle::delete_partfile);
        }
        removeWithBackup(d->profile.tasksDir() + QLatin1Char('/') + t->id + QStringLiteral(".task"));
        d->savesOutstanding = std::max(0, d->savesOutstanding - t->savesPending);
        gone << t->id;
    }
    for (const QString &id : std::as_const(gone)) {
        d->order.removeAll(id);
        d->tasks.erase(id);
    }
    if (gone.isEmpty())
        return;
    d->saveOrder();
    d->updateProbeTargets();
    emit tasksRemoved(gone);
    d->scheduleSoon();
}

void Engine::removeWithData(const DeletePlan &plan, bool toTrash, bool torrentCopies)
{
    QStringList ids;
    for (const DeletePlan::Item &item : plan.items)
        ids << item.id;
    remove(ids, torrentCopies);
    // Файлы закрываются не мгновенно; removeFile подождёт. Каждый путь проверяется ещё раз.
    QThreadPool::globalInstance()->start([this, plan, toTrash] {
        const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
        DeleteReport report;
        report.toTrash = toTrash;
        for (const DeletePlan::Item &item : plan.items) {
            for (const QString &rel : item.files) {
                const QString full = joinPath(item.savePath, rel);
                const qint64 size = std::max<qint64>(0, fileSizeOnDisk(full));
                QString error;
                if (paths::removeFile(item.savePath, rel, toTrash, 10000, &error)) {
                    ++report.deleted;
                    report.bytes += size;
                } else {
                    report.failed << QStringLiteral("%1 — %2").arg(QDir::toNativeSeparators(full), error);
                }
            }
            for (const QString &dir : item.folders)
                paths::removeEmptyDir(item.savePath, dir);
        }
        if (com)
            CoUninitialize();
        logInfo(QStringLiteral("Удалено файлов: %1 (%2)%3")
                    .arg(report.deleted)
                    .arg(fmt::bytes(report.bytes), toTrash ? QStringLiteral(", в корзину") : QStringLiteral(", безвозвратно")));
        emit deleteFinished(report);
    });
}

// ---------------------------------------------------------------- Подробности

void Engine::watch(const QString &id, unsigned parts)
{
    d->watched = id;
    d->watchedParts = parts;
    d->publishDetails();
}

// Буквы — общепринятые для торрент-клиентов, пояснение к ним в подсказке.
static QString peerFlags(const lt::peer_info &p, QString *hint)
{
    using pi = lt::peer_info;
    QString s;
    QStringList h;
    const auto add = [&](bool on, const char *c, const QString &text) {
        if (!on)
            return;
        s += (s.isEmpty() ? QLatin1String() : QLatin1String(" ")) + QLatin1String(c);
        h << QStringLiteral("%1 — %2").arg(QLatin1String(c), text);
    };
    const bool want = bool(p.flags & pi::interesting), chokedByHim = bool(p.flags & pi::remote_choked);
    const bool wants = bool(p.flags & pi::remote_interested), chokedByUs = bool(p.flags & pi::choked);
    add(want && !chokedByHim, "D", QStringLiteral("принимаем от него данные"));
    add(want && chokedByHim, "d", QStringLiteral("у него есть нужные части, ждём разрешения"));
    add(wants && !chokedByUs, "U", QStringLiteral("отдаём ему данные"));
    add(wants && chokedByUs, "u", QStringLiteral("ему нужны наши части, он ждёт очереди"));
    add(bool(p.flags & pi::optimistic_unchoke), "O", QStringLiteral("пробная отдача"));
    add(bool(p.flags & pi::snubbed), "S", QStringLiteral("давно не присылал данных"));
    add(!(p.flags & pi::outgoing_connection), "I", QStringLiteral("подключился к нам сам"));
    add(!want && !chokedByHim, "K", QStringLiteral("готов отдавать, но нам от него ничего не нужно"));
    add(!wants && !chokedByUs, "?", QStringLiteral("мы готовы отдавать, но он ничего не просит"));
    add(bool(p.source & pi::dht), "H", QStringLiteral("найден через DHT"));
    add(bool(p.source & pi::pex), "X", QStringLiteral("адрес прислали другие участники"));
    add(bool(p.source & pi::lsd), "L", QStringLiteral("найден в локальной сети"));
    add(bool(p.flags & pi::rc4_encrypted), "E", QStringLiteral("шифруется весь обмен"));
    add(bool(p.flags & pi::plaintext_encrypted), "e", QStringLiteral("шифруется только приветствие"));
    add(bool(p.flags & pi::utp_socket), "P", QStringLiteral("связь по протоколу uTP"));
    *hint = h.join(QLatin1Char('\n'));
    return s;
}

static QString peerSource(const lt::peer_info &p)
{
    using pi = lt::peer_info;
    QStringList s;
    if (p.source & pi::tracker) s << QStringLiteral("трекер");
    if (p.source & pi::dht) s << QStringLiteral("DHT");
    if (p.source & pi::pex) s << QStringLiteral("PEX");
    if (p.source & pi::lsd) s << QStringLiteral("локальная сеть");
    if (s.isEmpty() && (p.source & pi::resume_data)) s << QStringLiteral("прошлый запуск");
    if (p.source & pi::incoming) s << QStringLiteral("входящее");
    return s.join(QStringLiteral(", "));
}

static QVector<PeerRow> peerRows(const lt::torrent_handle &h)
{
    QVector<PeerRow> out;
    std::vector<lt::peer_info> peers;
    h.get_peer_info(peers);
    for (const lt::peer_info &p : peers) {
        if (p.flags & (lt::peer_info::connecting | lt::peer_info::handshake))
            continue; // ещё не соединились
        PeerRow r;
        if (p.flags & lt::peer_info::i2p_socket) {
            r.address = QStringLiteral("I2P");
        } else {
            const auto ep = p.remote_endpoint();
            r.address = QString::fromStdString(ep.address().to_string());
            r.port = ep.port();
        }
        r.client = qs(p.client).simplified().left(60);
        if (p.connection_type & (lt::peer_info::web_seed | lt::peer_info::http_seed))
            r.connection = QStringLiteral("HTTP");
        else
            r.connection = p.flags & lt::peer_info::utp_socket ? QStringLiteral("uTP") : QStringLiteral("TCP");
        r.flags = peerFlags(p, &r.flagsHint);
        r.source = peerSource(p);
        r.requestsOut = p.download_queue_length;
        r.requestsIn = p.upload_queue_length;
        r.progress = p.progress_ppm / 1e6;
        r.downRate = p.payload_down_speed;
        r.upRate = p.payload_up_speed;
        r.downloaded = p.total_download;
        r.uploaded = p.total_upload;
        r.seed = bool(p.flags & lt::peer_info::seed);
        out.push_back(r);
    }
    return out;
}

static TrackerRow trackerRow(const lt::announce_entry &e, const Task &t)
{
    TrackerRow r;
    r.url = qs(e.url);
    r.tier = e.tier;
    const lt::time_point32 now = std::chrono::time_point_cast<lt::seconds32>(lt::clock_type::now());
    bool updating = false, answered = false, contacted = false;
    int fails = 0;
    const auto skipped = [](const lt::announce_infohash &ih) { return ih.last_error == lt::errors::announce_skipped; };
    const bool reachable = std::any_of(e.endpoints.begin(), e.endpoints.end(), [&](const lt::announce_endpoint &ep) {
        return ep.enabled && (!skipped(ep.info_hashes[lt::protocol_version::V1]) || !skipped(ep.info_hashes[lt::protocol_version::V2]));
    });
    for (const lt::announce_endpoint &ep : e.endpoints) {
        if (!ep.enabled)
            continue;
        for (const lt::protocol_version v : {lt::protocol_version::V1, lt::protocol_version::V2}) {
            const lt::announce_infohash &ih = ep.info_hashes[v];
            if (reachable && skipped(ih))
                continue; // с этого адреса компьютера до трекера не добраться, но есть и другие
            updating |= ih.updating;
            answered |= ih.start_sent && ih.fails == 0 && !ih.last_error;
            fails = std::max(fails, int(ih.fails));
            contacted |= ih.start_sent || ih.fails > 0 || bool(ih.last_error);
            r.seeds = std::max(r.seeds, ih.scrape_complete);
            r.peers = std::max(r.peers, ih.scrape_incomplete);
            r.downloads = std::max(r.downloads, ih.scrape_downloaded);
            if (r.message.isEmpty() && !ih.message.empty())
                r.message = redactServerText(qs(ih.message));
            if (r.message.isEmpty() && ih.last_error)
                r.message = bridge::errorText(ih.last_error);
            if (ih.next_announce > now) {
                const qint64 left = std::chrono::duration_cast<std::chrono::seconds>(ih.next_announce - now).count();
                r.nextAnnounceSec = r.nextAnnounceSec < 0 ? left : std::min(r.nextAnnounceSec, left);
            }
        }
    }
    const TrackerNote note = t.trackerNotes.value(r.url);
    if (!note.warning.isEmpty())
        r.message = note.warning;
    else if (r.message.isEmpty() && note.received >= 0)
        r.message = QStringLiteral("получено адресов: %1").arg(note.received);
    if (updating) {
        r.status = QStringLiteral("обновляется…");
    } else if (!t.allowed) {
        r.status = QStringLiteral("торрент не запущен");
        r.nextAnnounceSec = -1;
    } else if (answered) {
        r.status = QStringLiteral("работает");
        r.working = true;
    } else if (fails > 0) {
        r.status = fails > 1 ? QStringLiteral("ошибка (попыток: %1)").arg(fails) : QStringLiteral("ошибка");
        r.failing = true;
    } else {
        r.status = contacted ? QStringLiteral("ожидание") : QStringLiteral("ещё не опрашивался");
    }
    return r;
}

void Engine::Impl::publishDetails()
{
    if (closing || watched.isEmpty() || watchedParts == 0)
        return;
    Task *t = find(watched);
    if (!t)
        return;
    DetailsData out;
    out.id = t->id;
    out.parts = watchedParts;

    if ((watchedParts & PartPeers) && t->online())
        out.peers = peerRows(t->h);

    if (watchedParts & PartTrackers) {
        const QVector<PeerRow> peers = t->online() ? peerRows(t->h) : QVector<PeerRow>();
        // Способы поиска без трекера: сколько подключённых участников найдено каждым.
        const auto builtin = [&](const QString &name, bool on, bool allowedHere, const QString &source, const QString &extra) {
            TrackerRow r;
            r.url = name;
            r.builtin = true;
            if (t->meta->isPrivate) {
                r.status = QStringLiteral("отключено");
                r.message = QStringLiteral("приватный торрент");
            } else if (!on || !allowedHere) {
                r.status = QStringLiteral("отключено");
                r.message = on ? QStringLiteral("в свойствах торрента") : QStringLiteral("в настройках программы");
            } else if (!t->allowed) {
                r.status = QStringLiteral("торрент не запущен");
            } else {
                r.status = QStringLiteral("работает");
                r.working = true;
                r.message = extra;
            }
            r.seeds = r.peers = 0;
            for (const PeerRow &p : peers)
                if (p.source.contains(source))
                    ++(p.seed ? r.seeds : r.peers);
            out.trackers.push_back(r);
        };
        builtin(QStringLiteral("[DHT]"), dhtWorks(), t->opt.dht, QStringLiteral("DHT"), QStringLiteral("узлов: %1").arg(stats.dhtNodes));
        builtin(QStringLiteral("[Обмен пирами]"), settings.pex, t->opt.pex, QStringLiteral("PEX"), {});
        builtin(QStringLiteral("[Поиск локальных пиров]"), settings.lsd, t->opt.lsd, QStringLiteral("локальная сеть"), {});
        if (t->online())
            for (const lt::announce_entry &e : t->h.trackers())
                out.trackers.push_back(trackerRow(e, *t));
    }

    if (watchedParts & PartFiles) {
        out.fileDone = QVector<qint64>(t->meta->fileCountRaw, 0);
        out.filePriorities = t->priorities;
        if (t->online()) {
            const std::vector<std::int64_t> done = t->h.file_progress();
            for (size_t i = 0; i < done.size() && i < size_t(out.fileDone.size()); ++i)
                out.fileDone[int(i)] = done[i];
        } else if (t->completedAt > 0) {
            for (const FileEntry &f : t->meta->files)
                if (t->priorities.value(f.index) > 0)
                    out.fileDone[f.index] = f.size;
        }
    }

    if (watchedParts & PartPieces) {
        const int n = t->meta->pieceCount;
        out.pieces = QByteArray(n, char(PieceMissing));
        if (t->online()) {
            const lt::torrent_status s = t->h.status(lt::torrent_handle::query_pieces | lt::torrent_handle::query_distributed_copies);
            const std::vector<lt::download_priority_t> prio = t->h.get_piece_priorities();
            for (int i = 0; i < n; ++i) {
                if (i < s.pieces.size() && s.pieces[lt::piece_index_t(i)])
                    out.pieces[i] = char(PieceHave);
                else if (size_t(i) < prio.size() && prio[size_t(i)] == lt::dont_download)
                    out.pieces[i] = char(PieceSkipped);
            }
            for (const lt::partial_piece_info &p : t->h.get_download_queue()) {
                const int i = static_cast<int>(p.piece_index);
                if (i >= 0 && i < n && out.pieces[i] != char(PieceHave))
                    out.pieces[i] = char(PieceActive);
            }
            if (t->allowed) {
                std::vector<int> avail;
                t->h.piece_availability(avail);
                out.availability = QVector<int>(avail.begin(), avail.end());
                out.distributedCopies = std::max(0.0f, s.distributed_copies);
            }
        } else {
            for (int i = 0; i < n && i < t->atp.have_pieces.size(); ++i)
                if (t->atp.have_pieces[lt::piece_index_t(i)])
                    out.pieces[i] = char(PieceHave);
        }
    }
    emit q->detailsUpdated(out);
}

void Engine::requestMagnets(const QStringList &ids, quint64 token)
{
    QStringList uris, privateNames;
    for (Task *t : d->resolve(ids)) {
        if (t->meta->isPrivate) {
            privateNames << t->meta->name;
            continue;
        }
        lt::add_torrent_params p;
        p.ti = t->atp.ti;
        p.info_hashes = p.ti->info_hashes();
        p.name = ss(t->meta->name);
        if (t->online())
            for (const lt::announce_entry &e : t->h.trackers())
                p.trackers.push_back(e.url);
        else
            p.trackers = t->atp.trackers;
        uris << qs(lt::make_magnet_uri(p));
    }
    emit magnetsReady(token, uris, privateNames);
}

void Engine::requestLog(const QString &id)
{
    QVector<LogLine> lines;
    if (Task *t = d->find(id))
        lines = QVector<LogLine>(t->log.begin(), t->log.end());
    emit logReset(id, lines);
}

} // namespace nord
