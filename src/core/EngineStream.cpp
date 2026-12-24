// Просмотр во время загрузки.
//
// Встроенный плеер получает данные напрямую (StreamPipe), сторонний — с местного адреса
// (StreamServer). Пока файл не готов, торрент качается не вразброс, а по порядку — с того места,
// которое нужно плееру, — а ближайшим частям назначается срок: их просят у самых быстрых
// участников, а если те медлят, то и у других.
#include "core/EngineImpl.h"

#include <algorithm>

#include "core/Log.h"

namespace nord {

namespace {

constexpr qint64 kMB = 1024 * 1024;
constexpr qint64 kAheadBytes = 32 * kMB; // дальше этого впереди плеера сроков не назначаем
constexpr qint64 kCacheBytes = 48 * kMB;
constexpr qint64 kReadLimit = 8 * kMB;
constexpr int kTickMs = 500;
constexpr int kBusyTickMs = 100; // плеер ждёт данных — следим за загрузкой внимательнее
constexpr int kIdleMs = 90'000; // стороннего плеера давно не слышно — видимо, его закрыли
constexpr int kMaxFailures = 8;

const FileEntry *entryOf(const Task &t, int file)
{
    for (const FileEntry &f : t.meta->files)
        if (f.index == file)
            return &f;
    return nullptr;
}

} // namespace

// ---------------------------------------------------------------- Данные для плеера

QByteArray Engine::Impl::Stream::type() const
{
    static const QHash<QString, QByteArray> types = {
        {QStringLiteral("mkv"), "video/x-matroska"}, {QStringLiteral("webm"), "video/webm"}, {QStringLiteral("mp4"), "video/mp4"},
        {QStringLiteral("m4v"), "video/mp4"}, {QStringLiteral("mov"), "video/quicktime"}, {QStringLiteral("avi"), "video/x-msvideo"},
        {QStringLiteral("ts"), "video/mp2t"}, {QStringLiteral("m2ts"), "video/mp2t"}, {QStringLiteral("mpg"), "video/mpeg"},
        {QStringLiteral("mpeg"), "video/mpeg"}, {QStringLiteral("wmv"), "video/x-ms-wmv"}, {QStringLiteral("flv"), "video/x-flv"},
        {QStringLiteral("mp3"), "audio/mpeg"}, {QStringLiteral("flac"), "audio/flac"}, {QStringLiteral("m4a"), "audio/mp4"},
        {QStringLiteral("ogg"), "audio/ogg"}, {QStringLiteral("opus"), "audio/ogg"}, {QStringLiteral("wav"), "audio/wav"}};
    return types.value(file.path.section(QLatin1Char('.'), -1).toLower(), "application/octet-stream");
}

QByteArrayView Engine::Impl::Stream::read(quint64, qint64 at)
{
    usedAt = nowMs();
    pos = at;
    const int piece = pieceAt(at);
    const auto it = cache.constFind(piece);
    if (it == cache.constEnd()) {
        d->askPiece(*this, piece);
        return {};
    }
    recent.removeOne(piece);
    recent.push_back(piece);
    const qint64 from = file.offset + at - qint64(piece) * pieceLength;
    return QByteArrayView(it->data.get() + from, std::max<qint64>(0, std::min(it->size - from, file.size - at)));
}

QVector<StreamServer::Reader> Engine::Impl::readersOf(const Stream &s) const
{
    if (!s.pipe)
        return server->readers(s.key);
    const qint64 wanted = s.pipe->wanted();
    return {{0, wanted >= 0 ? wanted : s.pos, wanted >= 0}};
}

// Отдаёт встроенному плееру часть, которой он ждёт, а если её нет под рукой — заказывает.
void Engine::Impl::feedPipe(Stream &s)
{
    const qint64 at = s.pipe->wanted();
    if (at < 0 || s.read(0, at).isEmpty())
        return;
    const int piece = s.pieceAt(at);
    const Stream::Piece &p = s.cache[piece];
    const qint64 begin = qint64(piece) * s.pieceLength - s.file.offset; // где часть начинается в файле
    const qint64 skip = std::max<qint64>(0, -begin);
    s.pipe->put(begin + skip, std::shared_ptr<const char>(p.data.get() + skip, [keep = p.data](const char *) {}),
                std::min<qint64>(p.size - skip, s.file.size - begin - skip));
}

// Просит часть целиком. Готовую libtorrent прочтёт с диска, недостающую — скачает вне очереди.
void Engine::Impl::askPiece(Stream &s, int piece)
{
    Task *t = find(s.task);
    if (!t || !t->online() || s.asked.contains(piece))
        return;
    if (!s.has(piece)) {
        if (streamTick->interval() != kBusyTickMs)
            streamTick->start(kBusyTickMs);
        s.asked.insert(piece, 0);
        planStream(s); // если отзовёт прежние заказы, то сразу повторит этот
    }
    if (s.asked.value(piece) == 0)
        orderPiece(*t, s, piece);
}

void Engine::Impl::orderPiece(Task &t, Stream &s, int piece)
{
    ++s.asked[piece];
    if (!s.has(piece)) {
        s.urgent.insert(piece);
        t.hurried.insert(piece);
    }
    t.h.set_piece_deadline(lt::piece_index_t(piece), 0, lt::torrent_handle::alert_when_available);
}

// Ответ на askPiece() и readFile().
void Engine::Impl::pieceRead(Task &t, int piece, const boost::shared_array<char> &data, int size, const lt::error_code &ec)
{
    const bool good = !ec && data && size > 0;
    const bool recalled = ec == boost::system::errc::operation_canceled; // просьбу отозвали мы сами
    QStringList ready, hopeless;
    for (const auto &[key, s] : streams) {
        const auto asked = s->task == t.id ? s->asked.find(piece) : s->asked.end();
        if (asked == s->asked.end())
            continue;
        if (--*asked <= 0)
            s->asked.erase(asked);
        if (!good) {
            if (!recalled && ++s->failures > kMaxFailures)
                hopeless << key;
            continue; // повторит tickStreams()
        }
        s->failures = 0;
        s->urgent.remove(piece);
        s->have.setBit(piece - s->firstPiece());
        s->cache.insert(piece, {data, size});
        s->recent.removeOne(piece);
        s->recent.push_back(piece);
        while (s->recent.size() > 3 && qint64(s->recent.size()) * s->pieceLength > kCacheBytes)
            s->cache.remove(s->recent.takeFirst());
        ready << key;
    }
    for (const QString &key : std::as_const(ready)) {
        if (const auto it = streams.find(key); it->second->pipe)
            feedPipe(*it->second);
        else
            server->dataReady(key);
    }
    for (const QString &key : std::as_const(hopeless))
        dropStream(key, QStringLiteral("Не удалось прочитать файл с диска: %1.").arg(bridge::errorText(ec)));

    for (size_t i = 0; i < readings.size();) {
        Reading &r = *readings[i];
        if (r.task != t.id || !r.need.contains(piece)) {
            ++i;
            continue;
        }
        if (good) {
            const qint64 begin = qint64(piece) * t.meta->pieceLength; // место части в потоке данных торрента
            const qint64 from = std::max(begin, r.file.offset), to = std::min(begin + size, r.file.offset + r.file.size);
            if (to > from)
                std::copy_n(data.get() + (from - begin), to - from, r.data.begin() + (from - r.file.offset));
            r.need.remove(piece);
        } else if (recalled || ++r.failures <= kMaxFailures) {
            QTimer::singleShot(kTickMs, q, [this, id = t.id, piece] {
                Task *again = find(id);
                const bool wanted = std::any_of(readings.begin(), readings.end(), [&](const auto &r) { return r->task == id && r->need.contains(piece); });
                if (!wanted || !again || !again->online())
                    return;
                again->hurried.insert(piece);
                again->h.set_piece_deadline(lt::piece_index_t(piece), 1000, lt::torrent_handle::alert_when_available);
            });
        }
        if (r.need.isEmpty() || r.failures > kMaxFailures) {
            const auto done = std::move(readings[i]);
            readings.erase(readings.begin() + qsizetype(i));
            emit q->fileRead(done->token, done->need.isEmpty() ? done->data : QByteArray());
        } else {
            ++i;
        }
    }
}

// ---------------------------------------------------------------- Порядок загрузки

int Engine::Impl::piecePriority(const Task &t, int piece) const
{
    const qint64 begin = qint64(piece) * t.meta->pieceLength, end = begin + t.meta->pieceLength;
    int best = 0;
    for (const FileEntry &f : t.meta->files)
        if (f.size > 0 && f.offset < end && f.offset + f.size > begin)
            best = std::max(best, t.priorities.value(f.index, PrioNormal));
    return best;
}

// Что уже загружено и как быстро идёт загрузка. Свою скорость libtorrent усредняет за несколько
// секунд и в начале сильно занижает, а от неё зависит, какой запас нужен плееру.
void Engine::Impl::refreshStream(Stream &s, const Task &t) const
{
    const lt::torrent_status st = t.h.status(lt::torrent_handle::query_pieces);
    const int first = s.firstPiece(), last = s.lastPiece();
    for (int p = first; p <= last; ++p)
        if (p < st.pieces.size())
            s.have.setBit(p - first, st.pieces[lt::piece_index_t(p)]);

    const qint64 now = nowMs(), total = st.total_payload_download; // обновляется раз в секунду
    if (s.flow.isEmpty() || now - s.flow.last().first > 1500) {    // загрузка только пошла
        const qint64 before = s.flow.isEmpty() ? total : s.flow.last().second;
        if (s.flow.isEmpty() || total != before)
            s.flow = {{now - 1000, before}};
    }
    if (total != s.flow.last().second)
        s.flow.push_back({now, total});
    while (s.flow.size() > 2 && now - s.flow.at(1).first > 2500)
        s.flow.removeFirst();
    const qint64 ms = std::max(s.flow.last().first, now - 1500) - s.flow.first().first;
    s.speed = now - s.flow.last().first > 4000 || ms <= 0 ? 0 : int((s.flow.last().second - s.flow.first().second) * 1000 / ms);
}

// Отзывает сроки всех частей. Следующий назначенный срок станет единственным, и libtorrent отменит
// всё остальное, что ещё в пути.
void Engine::Impl::recallPieces(Task &t, Stream &s)
{
    if (s.urgent.isEmpty())
        return;
    t.h.clear_piece_deadlines();
    restorePriorities(t, s.urgent);
    s.urgent.clear();
    QSet<int> wanted; // просьбы плеера отозваны тоже; те, что ещё нужны, повторяем
    for (const StreamServer::Reader &r : readersOf(s))
        wanted.insert(s.pieceAt(r.pos));
    for (const int p : s.asked.keys())
        if (wanted.contains(p))
            orderPiece(t, s, p);
}

// Вместе со сроком libtorrent меняет и приоритет части.
void Engine::Impl::restorePriorities(Task &t, const QSet<int> &pieces)
{
    std::vector<std::pair<lt::piece_index_t, lt::download_priority_t>> back;
    for (const int p : pieces)
        back.push_back({lt::piece_index_t(p), lt::download_priority_t(std::uint8_t(piecePriority(t, p)))});
    if (!back.empty())
        t.h.prioritize_pieces(back);
}

// Решает, что загружать в первую очередь. Вызывается, когда плееру не хватило данных, и несколько
// раз в секунду.
//
// Торрент загружается по порядку с места, которое нужно плееру. Срок дополнительно велит libtorrent
// просить часть у самых быстрых участников и не ждать тех, кто застрял. Но части со сроком она берёт
// раньше остальных и между собой вперемешку. Поэтому срок получает одна часть — та, которой не хватает
// прямо сейчас, — а следующая только тогда, когда все блоки предыдущей уже заказаны.
void Engine::Impl::planStream(Stream &s)
{
    Task *t = find(s.task);
    if (!s.active || !t || !t->online() || t->checking() || s.complete())
        return;
    const int last = s.lastPiece();
    const auto missing = [&](int from) {
        while (from <= last && s.has(from))
            ++from;
        return from;
    };
    for (const int p : QSet<int>(s.urgent))
        if (s.has(p))
            s.urgent.remove(p);

    const int at = s.pieceAt(s.pos), next = missing(at); // первая часть, которой плееру не хватит
    const int front = s.focus < 0 ? -1 : missing(s.focus); // докуда дошла загрузка по порядку

    // Открыв файл, плеер обычно заглядывает в оглавление в самом конце и сразу возвращается. Тогда
    // загрузка по порядку остаётся на прежнем месте.
    const int end = s.pieceAt(s.file.size - std::clamp(s.file.size / 33, kMB, 64 * kMB));
    const bool away = front >= 0 && front < end && at >= end;
    const bool came = s.index == Stream::NotRead && away;
    if (came)
        s.index = Stream::Reading;
    else if (s.index == Stream::Reading && !away)
        s.index = Stream::Read;
    const bool peeking = s.index == Stream::Reading;

    if (next <= last && next != front) { // плеер там, куда загрузка сама скоро не дойдёт
        if (came || !s.urgent.contains(next))
            recallPieces(*t, s);
        if (!peeking) {
            s.focus = next;
            t->h.set_sequential_range(lt::piece_index_t(next), lt::piece_index_t(t->meta->pieceCount - 1));
        }
    }

    int ms = 0;
    const auto hurry = [&](int piece) {
        if (!s.urgent.contains(piece)) {
            s.urgent.insert(piece);
            t->hurried.insert(piece);
            // Новый срок заменяет прежний. Если этой части кто-то ждёт, ответ ему должен прийти.
            const bool awaited = std::any_of(streams.begin(), streams.end(), [&](const auto &p) { return p.second->task == t->id && p.second->asked.value(piece) > 0; })
                                 || std::any_of(readings.begin(), readings.end(), [&](const auto &r) { return r->task == t->id && r->need.contains(piece); });
            t->h.set_piece_deadline(lt::piece_index_t(piece), ms, awaited ? lt::torrent_handle::alert_when_available : lt::deadline_flags_t{});
        }
        ms += 200;
    };
    const auto hurryIndex = [&](int from) { // оглавление нужно целиком, порядок внутри него не важен
        for (int p = missing(from); p <= last && qint64(p - from) * s.pieceLength < 8 * kMB; p = missing(p + 1))
            hurry(p);
    };
    if (peeking)
        return hurryIndex(next);

    QSet<int> ordered; // части, все блоки которых уже заказаны
    for (const lt::partial_piece_info &p : t->h.get_download_queue())
        if (p.finished + p.writing + p.requested >= p.blocks_in_piece)
            ordered.insert(static_cast<int>(p.piece_index));
    int spare = std::max(1, s.speed / 4 / s.pieceLength); // столько частей придёт за четверть секунды, порядок между ними не важен
    for (int p = next; p <= last && qint64(p - next) * s.pieceLength < kAheadBytes; p = missing(p + 1)) {
        hurry(p);
        if (!ordered.contains(p) && --spare <= 0)
            break;
        if (p == next && s.index == Stream::NotRead) // плеер вот-вот придёт и за концом файла
            hurryIndex(s.pieceAt(s.file.size - std::clamp(s.file.size / 50, kMB / 4, kMB)));
    }
}

void Engine::Impl::updateWatching(Task &t)
{
    const bool now = std::any_of(streams.begin(), streams.end(), [&](const auto &p) { return p.second->task == t.id && p.second->active; });
    if (now == t.watching)
        return;
    t.watching = now;
    if (!now && t.online()) { // возвращаем обычный порядок загрузки
        t.h.clear_piece_deadlines();
        t.h.unset_flags(lt::torrent_flags::sequential_download);
        restorePriorities(t, t.hurried);
    }
    if (!now)
        t.hurried.clear();

    // Ради просмотра заказываем у участников меньше вперёд: после перемотки не придётся долго ждать,
    // пока придёт уже ненужное. И не даём каждому собственную часть целиком: плееру они нужны по очереди.
    const bool any = std::any_of(tasks.begin(), tasks.end(), [](const auto &p) { return p.second->watching; });
    lt::settings_pack usual = lt::default_settings(), p;
    p.set_int(lt::settings_pack::request_queue_time, any ? 1 : usual.get_int(lt::settings_pack::request_queue_time));
    p.set_int(lt::settings_pack::whole_pieces_threshold, any ? 0 : usual.get_int(lt::settings_pack::whole_pieces_threshold));
    ses->apply_settings(p);
    scheduleSoon();
}

void Engine::Impl::tickStreams()
{
    QHash<QString, QString> gone;
    bool busy = false;
    for (const auto &[key, p] : streams) {
        Stream &s = *p;
        Task *t = find(s.task);
        if (!t || !t->online()) {
            gone.insert(key, t && !t->errText.isEmpty() ? t->errText + QLatin1Char('.') : QStringLiteral("Файлы торрента сейчас недоступны."));
            continue;
        }
        const QVector<StreamServer::Reader> readers = readersOf(s);
        const bool idle = s.external() && readers.isEmpty() && nowMs() - s.usedAt > kIdleMs;
        if (s.active == idle) {
            s.active = !idle;
            s.focus = -1;
            s.urgent.clear();
            updateWatching(*t);
        }
        if (idle)
            continue; // адрес остаётся в силе: плеер может и вернуться
        if (!s.complete())
            refreshStream(s, *t);
        if (s.pipe)
            feedPipe(s);
        else
            for (const StreamServer::Reader &r : readers)
                if (r.waiting)
                    askPiece(s, s.pieceAt(r.pos));
        planStream(s);
        const StreamState state = stateOf(s, *t);
        busy |= state.waiting;
        emit q->streamUpdated(state);
    }
    if (const int ms = busy ? kBusyTickMs : kTickMs; streamTick->interval() != ms)
        streamTick->setInterval(ms);
    for (auto it = gone.cbegin(); it != gone.cend(); ++it)
        dropStream(it.key(), it.value());
    if (streams.empty())
        streamTick->stop();
}

StreamState Engine::Impl::stateOf(const Stream &s, Task &t) const
{
    StreamState out;
    out.key = s.key;
    out.task = s.task;
    out.file = s.file.index;
    out.size = s.file.size;
    const int first = s.firstPiece(), last = s.lastPiece();
    for (int p = first; p <= last; ++p) {
        if (!s.has(p))
            continue;
        const int from = p;
        while (p < last && s.has(p + 1))
            ++p;
        const qint64 a = std::max<qint64>(0, qint64(from) * s.pieceLength - s.file.offset);
        const qint64 b = std::min(s.file.size, qint64(p + 1) * s.pieceLength - s.file.offset);
        out.ready.push_back({a, b});
        out.done += b - a;
    }
    out.readPos = s.pos;
    for (const StreamServer::Reader &r : readersOf(s))
        if (r.waiting) {
            out.waiting = true;
            out.readPos = r.pos;
        }
    if (!out.complete()) {
        const TaskInfo i = const_cast<Impl *>(this)->describe(t);
        out.speed = s.speed;
        if (i.state != TaskState::Downloading || i.downRate < 100)
            out.trouble = i.reason;
    }
    return out;
}

void Engine::Impl::dropStream(QString key, const QString &why)
{
    const auto it = streams.find(key);
    if (it == streams.end())
        return;
    const auto s = std::move(it->second);
    streams.erase(it);
    s->pipe ? s->pipe->close() : server->remove(key);
    if (std::none_of(streams.begin(), streams.end(), [&](const auto &p) { return p.second->task == s->task; }))
        dropReadings(s->task); // субтитры просил закрытый плеер
    if (Task *t = find(s->task))
        updateWatching(*t);
    if (!why.isEmpty())
        emit q->streamClosed(key, why);
}

void Engine::Impl::dropStreamsOf(const Task &t, const QString &why)
{
    QStringList keys;
    for (const auto &[key, s] : streams)
        if (s->task == t.id)
            keys << key;
    for (const QString &key : std::as_const(keys))
        dropStream(key, why);
    dropReadings(t.id);
}

void Engine::Impl::dropReadings(const TaskId &id)
{
    for (size_t i = readings.size(); i-- > 0;)
        if (readings[i]->task == id) {
            const quint64 token = readings[i]->token;
            readings.erase(readings.begin() + qsizetype(i));
            emit q->fileRead(token, {});
        }
}

// Раз файл хотят посмотреть, значит, его нужно и загрузить.
void Engine::Impl::wantFile(Task &t, int file)
{
    if (t.priorities.value(file, PrioNormal) <= 0) {
        QVector<int> p = t.priorities;
        p[file] = PrioNormal;
        q->setFilePriorities(t.id, p);
    }
    if (t.mode != RunMode::Running)
        q->startTasks({t.id}, false);
}

// ---------------------------------------------------------------- Команды

void Engine::openStream(const QString &id, int file, quint64 token, bool external)
{
    const auto fail = [&](const QString &why) { emit streamOpened(token, {}, why); };
    Task *t = d->closing ? nullptr : d->find(id);
    if (!t)
        return fail(QStringLiteral("Этого торрента больше нет в списке."));
    const FileEntry *entry = entryOf(*t, file);
    if (!entry || entry->size <= 0)
        return fail(QStringLiteral("В торренте нет такого файла."));
    // Когда кончилось место, уже загруженное всё равно можно смотреть.
    if (!t->online() || (t->err != ErrorKind::None && (t->err != ErrorKind::NoSpace || t->checking())))
        return fail(t->errText.isEmpty() ? QStringLiteral("Файлы торрента сейчас недоступны.") : t->errText + QLatin1Char('.'));
    if (t->checking()) {
        if (t->mode != RunMode::Running && !t->checkWanted && t->haveStatus && t->st.state == lt::torrent_status::checking_files) {
            t->checkWanted = true; // проверку остановили на полпути, а без неё смотреть нечего
            d->scheduleSoon();
        }
        StreamInfo later;
        later.busy = true;
        emit streamOpened(token, later, QStringLiteral("Файлы торрента сейчас проверяются."));
        return;
    }

    if (!d->streamTick) {
        d->server = new StreamServer(this);
        d->streamTick = new QTimer(this);
        d->streamTick->setInterval(kTickMs);
        connect(d->streamTick, &QTimer::timeout, this, [this] { d->tickStreams(); });
    }
    if (QString error; external && !d->server->start(&error))
        return fail(QStringLiteral("Windows не дала открыть местный адрес для плеера: %1.").arg(error));

    auto s = std::make_unique<Impl::Stream>();
    s->d = d.get();
    s->key = StreamServer::newKey();
    s->token = token;
    s->task = id;
    s->file = *entry;
    s->pieceLength = t->meta->pieceLength;
    s->usedAt = nowMs();
    s->have = QBitArray(s->lastPiece() - s->firstPiece() + 1);
    d->refreshStream(*s, *t);

    if (!s->complete()) {
        if (t->err != ErrorKind::None)
            return fail(t->errText + QLatin1Char('.'));
        d->wantFile(*t, file);
    }
    s->active = true;
    StreamInfo info;
    info.key = s->key;
    info.task = id;
    info.file = file;
    info.name = entry->path.section(QLatin1Char('/'), -1);
    info.size = entry->size;
    if (external) {
        info.url = d->server->address(s->key, info.name);
        d->server->add(s->key, s.get());
    } else {
        s->pipe = info.pipe = std::make_shared<StreamPipe>(entry->size, [this, key = s->key] {
            post([key](Engine &e) {
                if (const auto it = e.d->streams.find(key); it != e.d->streams.end())
                    e.d->feedPipe(*it->second);
            });
        });
    }
    Impl::Stream &ref = *s;
    d->streams.emplace(ref.key, std::move(s));
    d->log(*t, LogLevel::Info, QStringLiteral("Открыт для просмотра: %1").arg(info.name));
    d->updateWatching(*t);
    d->planStream(ref);
    d->streamTick->start();
    emit streamOpened(token, info, {});
    emit streamUpdated(d->stateOf(ref, *t));
}

void Engine::closeStream(const QString &key) { d->dropStream(key, {}); }

void Engine::cancelStream(quint64 token)
{
    for (const auto &[key, s] : d->streams)
        if (s->token == token)
            return d->dropStream(key, {});
}

void Engine::readFile(const QString &id, int file, quint64 token)
{
    Task *t = d->closing ? nullptr : d->find(id);
    const FileEntry *entry = t ? entryOf(*t, file) : nullptr;
    if (!entry || entry->size <= 0 || entry->size > kReadLimit || !t->online() || t->checking()) {
        emit fileRead(token, {});
        return;
    }
    if (const std::vector<std::int64_t> done = t->h.file_progress(); size_t(file) >= done.size() || done[size_t(file)] < entry->size) {
        d->wantFile(*t, file);
        if (t->err != ErrorKind::None) {
            emit fileRead(token, {});
            return;
        }
    }
    auto r = std::make_unique<Impl::Reading>();
    r->token = token;
    r->task = id;
    r->file = *entry;
    r->data = QByteArray(entry->size, '\0');
    const int length = t->meta->pieceLength;
    for (int p = int(entry->offset / length); p <= int((entry->offset + entry->size - 1) / length); ++p)
        r->need.insert(p);
    const QSet<int> pieces = r->need;
    d->readings.push_back(std::move(r));
    for (const int p : pieces) {
        t->hurried.insert(p);
        t->h.set_piece_deadline(lt::piece_index_t(p), 1000, lt::torrent_handle::alert_when_available);
    }
}

} // namespace nord
