// Раздел настроек «Папки»: перенос завершённых загрузок, копии .torrent,
// автоматическая загрузка из папки. Здесь же — общая статистика программы.
#include "core/EngineImpl.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>
#include <QThreadPool>

#include "core/AtomicFile.h"
#include "core/Format.h"
#include "core/Log.h"
#include "core/PathGuard.h"
#include "core/TorrentMeta.h"

#include <windows.h>

namespace nord {

namespace {

QString trimmedDir(const QString &dir) { return normDir(dir); }

// Свободное имя в папке: «Название.torrent», затем «Название (2).torrent» и так далее.
QString freeName(const QString &dir, const QString &base, const QString &suffix)
{
    QString path = joinPath(dir, base + suffix);
    for (int n = 2; QFileInfo::exists(path); ++n)
        path = joinPath(dir, QStringLiteral("%1 (%2)%3").arg(base).arg(n).arg(suffix));
    return path;
}

// Отмечает файл как полученный из сети: Windows предупредит перед запуском программ.
void markFromInternet(const QString &path)
{
    const HANDLE h = CreateFileW((paths::native(path) + L":Zone.Identifier").c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW,
                                 FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return; // файловая система без потоков (FAT, exFAT) или метка уже есть
    static const char text[] = "[ZoneTransfer]\r\nZoneId=3\r\n";
    DWORD written = 0;
    WriteFile(h, text, sizeof text - 1, &written, nullptr);
    CloseHandle(h);
}

} // namespace

// ---------------------------------------------------------------- Завершённые загрузки

void Engine::Impl::onCompleted(Task &t)
{
    log(t, LogLevel::Info, QStringLiteral("Загрузка завершена, данные проверены"));
    t.finishPending = t.finishing = true;
    t.scanAgain = t.scan.state == ScanInfo::Running;
    save(t, true);
    emit q->taskCompleted(t.id, t.meta->name, t.savePath);

    QStringList files;
    if (settings.markOfTheWeb && !t.ownContent)
        for (const FileEntry &f : t.meta->files)
            if (t.priorities.value(f.index, PrioNormal) > 0 && !t.preexisting.contains(f.index))
                files << joinPath(t.savePath, f.path);
    // Сначала пометки, потом перенос: иначе они мешали бы друг другу.
    QThreadPool::globalInstance()->start([this, files, id = t.id] {
        for (const QString &f : files)
            markFromInternet(f);
        q->post([id](Engine &e) { e.d->afterCompleted(id); });
    });
}

void Engine::Impl::afterCompleted(const QString &id)
{
    Task *t = find(id);
    if (!t || closing)
        return;
    if (!t->complete()) { // тем временем выбрали ещё файлы: закончим, когда загрузятся и они
        t->finishing = false;
        return;
    }
    t->finishing = true;
    const bool fresh = std::any_of(t->meta->files.begin(), t->meta->files.end(), [&](const FileEntry &f) {
        return f.size > 0 && t->priorities.value(f.index, PrioNormal) > 0 && !t->preexisting.contains(f.index);
    });
    if (settings.scanOnDone && !t->ownContent && fresh)
        startScan(*t); // сначала проверка: заражённое никуда не переносим и программам не отдаём
    else
        finishCompleted(*t);
}

void Engine::Impl::finishCompleted(Task &t)
{
    t.finishing = false;
    t.metaDirty = true;
    if (settings.torrentDoneOn && !t.torrentCopy.isEmpty() && QFileInfo::exists(t.torrentCopy)) {
        const QString dir = trimmedDir(settings.torrentDoneDir);
        if (QDir().mkpath(dir) && paths::resolvedDirKey(dir) != paths::resolvedDirKey(QFileInfo(t.torrentCopy).absolutePath())) {
            const QString to = freeName(dir, QFileInfo(t.torrentCopy).completeBaseName(), QStringLiteral(".torrent"));
            if (QFile::rename(t.torrentCopy, to)) {
                t.torrentCopy = to;
                log(t, LogLevel::Info, QStringLiteral("Файл .torrent перенесён в %1").arg(QDir::toNativeSeparators(dir)));
            }
        }
    }

    const QString target = doneFolder(t);
    if (!target.isEmpty()) {
        t.runWhenMoved = true; // программе пользователя нужен уже окончательный путь
        q->moveStorage(t.id, target);
        if (t.moving)
            return; // остальное — по окончании переноса, хотя бы и после перезапуска
        t.runWhenMoved = false;
    }
    t.finishPending = false;
    runOnDone(t);
}

// ---------------------------------------------------------------- Антивирус

void Engine::scan(const QStringList &ids)
{
    for (Task *t : d->resolve(ids))
        d->startScan(*t);
    d->publish();
}

void Engine::Impl::startScan(Task &t)
{
    if (t.scan.state == ScanInfo::Running)
        return;
    // Готовый торрент проверяем целыми папками, из незаконченного — только готовые файлы.
    QStringList targets;
    if (t.complete() && t.wantedSize == t.meta->totalSize) {
        for (const FileEntry &f : t.meta->files)
            targets << joinPath(t.savePath, f.path.section(QLatin1Char('/'), 0, 0));
        targets.removeDuplicates();
    } else {
        const std::vector<std::int64_t> done = t.online() && !t.checking() ? t.h.file_progress() : std::vector<std::int64_t>();
        for (const FileEntry &f : t.meta->files)
            if (f.size > 0 && size_t(f.index) < done.size() && done[size_t(f.index)] >= f.size && t.priorities.value(f.index, PrioNormal) > 0)
                targets << joinPath(t.savePath, f.path);
    }
    targets.removeIf([](const QString &p) { return !QFileInfo::exists(p); });
    if (targets.isEmpty()) {
        emit q->notice(QStringLiteral("«%1»: готовых файлов пока нет, проверять нечего").arg(t.meta->name));
        if (t.finishing)
            finishCompleted(t);
        return;
    }
    t.scan.state = ScanInfo::Running;
    log(t, LogLevel::Info, QStringLiteral("Файлы проверяет антивирус"));
    scanPool.start([this, targets, id = t.id] {
        const antivirus::Result r = antivirus::scan(targets, scanCancel);
        if (!scanCancel)
            q->post([id, r](Engine &e) { e.d->scanDone(id, r); });
    });
}

void Engine::Impl::scanDone(const QString &id, const antivirus::Result &r)
{
    Task *t = find(id);
    if (!t || closing)
        return;
    t->scan = {};
    t->scan.at = nowSec();
    t->scan.engine = r.engine;
    t->metaDirty = true;
    switch (r.verdict) {
    case antivirus::Result::Clean:
        t->scan.state = ScanInfo::Clean;
        log(*t, LogLevel::Info, QStringLiteral("%1: угроз не найдено").arg(r.engine));
        break;
    case antivirus::Result::OnGuard:
        t->scan.state = ScanInfo::OnGuard;
        log(*t, LogLevel::Info, QStringLiteral("За файлами следит %1: ни один не заблокирован").arg(r.engine));
        break;
    case antivirus::Result::Failed:
        t->scan.state = ScanInfo::Failed;
        t->scan.text = r.error;
        log(*t, LogLevel::Warning, QStringLiteral("Проверить файлы антивирусом не удалось: %1").arg(r.error));
        break;
    case antivirus::Result::Threat: {
        QStringList shown = r.threats.mid(0, 3); // путь — от папки загрузок, чтобы имя файла было видно сразу
        for (QString &s : shown)
            s.replace(QDir::toNativeSeparators(t->savePath + QLatin1Char('/')), QString(), Qt::CaseInsensitive);
        if (r.threats.size() > 3)
            shown << QStringLiteral("и ещё %1").arg(r.threats.size() - 3);
        t->scan.state = ScanInfo::Threat;
        t->scan.text = shown.join(QStringLiteral("; "));
        t->finishPending = t->finishing = false;
        // Раздача останавливается: заражённое не должно расходиться дальше.
        dropStreamsOf(*t, QStringLiteral("Антивирус нашёл в этом торренте угрозу."));
        t->mode = RunMode::Stopped;
        t->forced = false;
        const bool was = std::exchange(quiet, true); // об этом скажет отдельное предупреждение
        setError(*t, ErrorKind::Threat, QStringLiteral("Антивирус нашёл угрозу: %1").arg(t->scan.text));
        quiet = was;
        emit q->threatFound(t->id, t->meta->name, t->scan.text);
        break;
    }
    }
    if (t->finishing) {
        if (!t->complete())
            t->finishing = false; // тем временем выбрали ещё файлы
        else if (std::exchange(t->scanAgain, false) && settings.scanOnDone && !t->ownContent)
            startScan(*t); // теперь уже все файлы
        else
            finishCompleted(*t);
    }
    scheduleSoon();
}

// Куда перенести завершённую загрузку; пусто — оставить на месте.
QString Engine::Impl::doneFolder(const Task &t) const
{
    if (!settings.moveDoneOn || t.ownContent)
        return {};
    if (settings.moveDoneOnlyDefault) {
        const QString base = paths::resolvedDirKey(settings.effectiveDownloadDir()), now = paths::resolvedDirKey(t.savePath);
        if (now != base && !now.startsWith(joinPath(base, {})))
            return {};
    }
    QString target = trimmedDir(settings.moveDoneDir);
    if (settings.moveDoneLabel && !t.label.isEmpty())
        target = joinPath(target, safeFileName(t.label));
    return paths::resolvedDirKey(target) == paths::resolvedDirKey(t.savePath) ? QString() : target;
}

// ---------------------------------------------------------------- Программа пользователя

// Состояние одним числом: сумма признаков, как в привычных клиентах.
int Engine::Impl::programState(const Task &t) const
{
    int s = t.mode == RunMode::Stopped ? 0 : 1;
    s |= t.checking() ? 2 : 8;
    if (t.err != ErrorKind::None) s |= 16;
    if (t.mode == RunMode::Paused) s |= 32;
    if (!t.forced) s |= 64;
    if (t.complete()) s |= 128;
    return s;
}

void Engine::Impl::runOnDone(Task &t)
{
    const QString &command = t.opt.runOnDone.trimmed().isEmpty() ? settings.runOnDone : t.opt.runOnDone;
    runProgram(t, command);
}

// Выполняет команду пользователя. Имя торрента приходит извне, поэтому команда
// сначала делится на части, и лишь затем в них подставляются значения: ни пробелы, ни
// кавычки в имени не превратятся в лишние аргументы.
void Engine::Impl::runProgram(Task &t, const QString &command, int previous)
{
    QStringList parts = QProcess::splitCommand(command.trimmed());
    if (parts.isEmpty())
        return;
    const QString program = QDir::cleanPath(QDir::fromNativeSeparators(parts.takeFirst()));
    const auto refuse = [&](const QString &why) {
        log(t, LogLevel::Warning, QStringLiteral("Ваша программа не запущена: %1").arg(why));
    };
    // Скачанное автоматически не запускаем ни при каких настройках.
    const QString programKey = paths::resolvedDirKey(program);
    for (const auto &[id, other] : tasks) {
        const QString base = paths::resolvedDirKey(other->savePath);
        for (const FileEntry &f : other->meta->files)
            if (!other->ownContent && programKey == joinPath(base, f.path.toCaseFolded()))
                return refuse(QStringLiteral("это скачанный файл, а такие файлы NordTorrent сам не запускает"));
    }
    if (program.contains(QLatin1Char('%')))
        return refuse(QStringLiteral("в пути к программе не должно быть подстановок"));
    if (!QFileInfo(program).isAbsolute() || !QFileInfo(program).isFile())
        return refuse(QStringLiteral("файл программы не найден, нужен полный путь"));

    const TaskInfo info = describe(t);
    const bool single = !t.meta->multiFile;
    const QString top = t.meta->files.isEmpty() ? QString() : t.meta->files.first().path;
    const QString folder = single ? t.savePath : joinPath(t.savePath, top.section(QLatin1Char('/'), 0, 0));
    const QHash<QChar, QString> values = {
        {QLatin1Char('F'), single ? top : QString()},
        {QLatin1Char('D'), QDir::toNativeSeparators(folder)},
        {QLatin1Char('N'), t.meta->name},
        {QLatin1Char('S'), QString::number(programState(t))},
        {QLatin1Char('P'), QString::number(previous)},
        {QLatin1Char('L'), t.label},
        {QLatin1Char('T'), t.atp.trackers.empty() ? QString() : bridge::qs(t.atp.trackers.front())},
        {QLatin1Char('M'), fmt::stateText(info)},
        {QLatin1Char('I'), (t.meta->hashV1.isEmpty() ? t.meta->hashV2 : t.meta->hashV1).toUpper()},
        {QLatin1Char('K'), single ? QStringLiteral("single") : QStringLiteral("multi")},
    };
    // Командные файлы Windows исполняет через cmd. В кавычках «&» и «|» для него — обычные знаки, а вот
    // сама кавычка и «%» остаются частью команды.
    const bool batch = program.endsWith(QLatin1String(".bat"), Qt::CaseInsensitive) || program.endsWith(QLatin1String(".cmd"), Qt::CaseInsensitive);
    const auto risky = [](const QString &s) {
        return std::any_of(s.begin(), s.end(), [](QChar c) { return c < QLatin1Char(' ') || c == QLatin1Char('"') || c == QLatin1Char('%'); });
    };
    for (QString &p : parts) {
        if (batch && p.contains(QLatin1Char('"')))
            return refuse(QStringLiteral("в команде для командного файла не должно быть кавычек внутри аргумента"));
        QString out;
        for (int i = 0; i < p.size(); ++i) {
            const QChar next = i + 1 < p.size() ? p.at(i + 1).toUpper() : QChar();
            if (p.at(i) == QLatin1Char('%') && values.contains(next)) {
                if (batch && risky(values.value(next)))
                    return refuse(QStringLiteral("в названии, папке или адресе трекера есть знаки, опасные для командного файла"));
                out += values.value(next);
                ++i;
            } else {
                out += p.at(i);
            }
        }
        p = out;
    }
    if (batch) // «D:\» в кавычках иначе поглотило бы следующий аргумент
        for (QString &s : parts)
            for (qsizetype i = s.size(); i > 0 && s.at(i - 1) == QLatin1Char('\\'); --i)
                s += QLatin1Char('\\');
    QProcess p;
    p.setProgram(QDir::toNativeSeparators(program));
    p.setWorkingDirectory(QDir::toNativeSeparators(t.savePath));
    if (!batch)
        p.setArguments(parts);
    else if (!parts.isEmpty())
        p.setNativeArguments(QLatin1Char('"') + parts.join(QLatin1String("\" \"")) + QLatin1Char('"'));
    if (p.startDetached())
        log(t, LogLevel::Info, QStringLiteral("Запущена программа %1").arg(QFileInfo(program).fileName())); // без аргументов: там может быть ключ трекера
    else
        refuse(QStringLiteral("Windows не смогла её запустить"));
}

// ---------------------------------------------------------------- Копии .torrent

void Engine::Impl::keepTorrentCopy(Task &t, const QByteArray &data)
{
    if (!settings.torrentCopyOn || data.isEmpty())
        return;
    const QString dir = trimmedDir(settings.torrentCopyDir);
    if (!QDir().mkpath(dir)) {
        emit q->notice(QStringLiteral("Не удалось сохранить копию .torrent: папка %1 недоступна").arg(QDir::toNativeSeparators(dir)));
        return;
    }
    const QString base = safeFileName(t.meta->name.left(180));
    const QString plain = joinPath(dir, base + QStringLiteral(".torrent"));
    QFile same(plain);
    if (same.open(QIODevice::ReadOnly) && same.readAll() == data) { // такая копия уже лежит
        t.torrentCopy = plain;
        return;
    }
    same.close();
    const QString path = freeName(dir, base, QStringLiteral(".torrent"));
    QSaveFile out(path);
    if (out.open(QIODevice::WriteOnly) && out.write(data) == data.size() && out.commit()) {
        t.torrentCopy = path;
        t.metaDirty = true;
    } else {
        emit q->notice(QStringLiteral("Не удалось сохранить копию .torrent: %1").arg(out.errorString()));
    }
}

// ---------------------------------------------------------------- Автозагрузка из папки

void Engine::Impl::scanWatchFolder()
{
    if (!settings.autoLoadOn || watchBusy || closing)
        return;
    watchBusy = true;
    const QString dir = trimmedDir(settings.autoLoadDir);
    QThreadPool::globalInstance()->start([this, dir, skip = watchSkipped] {
        QVector<std::pair<QString, QByteArray>> found;
        const QDateTime settled = QDateTime::currentDateTime().addSecs(-2); // недописанные файлы не трогаем
        for (const QFileInfo &f : QDir(dir).entryInfoList({QStringLiteral("*.torrent")}, QDir::Files | QDir::Readable)) {
            if (f.lastModified() > settled || f.size() <= 0 || f.size() > 64LL * 1024 * 1024 || f.isSymbolicLink())
                continue;
            if (skip.value(f.absoluteFilePath()) == f.lastModified().toMSecsSinceEpoch())
                continue;
            QFile file(f.absoluteFilePath());
            if (file.open(QIODevice::ReadOnly))
                found.push_back({f.absoluteFilePath(), file.readAll()});
            if (found.size() >= 50)
                break; // остальные — при следующем обходе
        }
        q->post([found](Engine &e) { e.d->loadFromWatchFolder(found); });
    });
}

void Engine::Impl::loadFromWatchFolder(const QVector<std::pair<QString, QByteArray>> &found)
{
    watchBusy = false;
    if (closing)
        return;
    for (const auto &[path, data] : found) {
        const QString name = QFileInfo(path).fileName();
        AddRequest r;
        r.torrentData = data;
        r.options = settings.newTorrentOptions();
        if (const TorrentMetaPtr meta = parseTorrent(data))
            r.label = settings.labelFor(meta->files);
        const QString byLabel = settings.folderFor(r.label);
        r.savePath = byLabel.isEmpty() ? settings.effectiveDownloadDir() : byLabel;
        r.start = settings.startTasksImmediately;
        QString id;
        bool duplicate = false;
        const QString error = addTask(r, &id, &duplicate);
        if (!error.isEmpty() && !duplicate) {
            // Файл оставляем на месте и больше не пробуем, пока он не изменится.
            watchSkipped.insert(path, QFileInfo(path).lastModified().toMSecsSinceEpoch());
            logWarn(QStringLiteral("Не удалось загрузить %1 из папки автозагрузки: %2").arg(name, error));
            emit q->notice(QStringLiteral("Автозагрузка: %1 — %2").arg(name, error));
            continue;
        }
        emit q->notice(duplicate ? QStringLiteral("Автозагрузка: «%1» уже есть в списке").arg(find(id) ? find(id)->meta->name : name)
                                 : QStringLiteral("Автозагрузка: добавлен «%1»").arg(find(id)->meta->name));
        const QString loaded = path + QStringLiteral(".loaded");
        bool done = false;
        if (settings.autoLoadDelete && duplicate) {
            done = QFile::remove(path);
        } else {
            QFile::remove(loaded);
            done = QFile::rename(path, loaded);
            if (settings.autoLoadDelete)
                find(id)->removeWhenSaved = loaded; // если задачу не удастся записать, файл ещё пригодится
        }
        if (!done) // не удалось убрать — хотя бы не добавляем повторно
            watchSkipped.insert(path, QFileInfo(path).lastModified().toMSecsSinceEpoch());
    }
}

// ---------------------------------------------------------------- Статистика

void Engine::Impl::loadTotals()
{
    const QByteArray data = readWithBackup(profile.totalsFile(), [](const QByteArray &d) { return QJsonDocument::fromJson(d).isObject(); });
    const QJsonObject o = QJsonDocument::fromJson(data).object();
    const auto num = [&](const char *k) { return qint64(o.value(QLatin1String(k)).toDouble()); };
    totals.down = num("downloaded");
    totals.up = num("uploaded");
    totals.uptime = num("uptime");
    totals.runs = int(num("runs")) + 1;
    totals.added = int(num("added"));
    totals.since = num("since");
    if (totals.since <= 0)
        totals.since = nowSec();
    const QJsonObject days = o.value(QLatin1String("days")).toObject();
    const qint64 oldest = QDate::currentDate().toJulianDay() - 92;
    for (auto it = days.begin(); it != days.end(); ++it) {
        const QDate day = QDate::fromString(it.key(), Qt::ISODate);
        const QJsonArray v = it->toArray();
        if (day.isValid() && day.toJulianDay() > oldest)
            stats.days.insert(day.toJulianDay(), {qint64(v.at(0).toDouble()), qint64(v.at(1).toDouble())});
    }
    startedAt = nowSec();
    saveTotals();
}

void Engine::Impl::saveTotals()
{
    QJsonObject days;
    for (auto it = stats.days.begin(); it != stats.days.end(); ++it)
        if (it->first > 0 || it->second > 0)
            days.insert(QDate::fromJulianDay(it.key()).toString(Qt::ISODate), QJsonArray{double(it->first), double(it->second)});
    const QJsonObject o{{"days", days},
                        {"downloaded", double(totals.down + stats.downTotal)},
                        {"uploaded", double(totals.up + stats.upTotal)},
                        {"uptime", double(totals.uptime + nowSec() - startedAt)},
                        {"runs", totals.runs},
                        {"added", totals.added},
                        {"since", double(totals.since)}};
    atomicWrite(profile.totalsFile(), QJsonDocument(o).toJson());
}

void Engine::Impl::fillTotals()
{
    stats.uptimeSec = nowSec() - startedAt;
    stats.allDown = totals.down + stats.downTotal;
    stats.allUp = totals.up + stats.upTotal;
    stats.allUptimeSec = totals.uptime + stats.uptimeSec;
    stats.runs = totals.runs;
    stats.tasksAdded = totals.added;
    stats.since = totals.since;
}

} // namespace nord
