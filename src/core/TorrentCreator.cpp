#include "core/TorrentCreator.h"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QSaveFile>
#include <QSemaphore>
#include <QThread>
#include <QThreadPool>

#include <algorithm>
#include <atomic>
#include <functional>
#include <memory>

#include "core/Format.h"
#include "core/LtBridge.h"
#include "core/PathGuard.h"
#include "core/TorrentMeta.h"
#include "core/Version.h"

#pragma warning(push, 0)
#include <libtorrent/bencode.hpp>
#include <libtorrent/create_torrent.hpp>
#include <libtorrent/hasher.hpp>
#pragma warning(pop)

#include <windows.h>

namespace nord {

namespace {

struct Cancelled {};

// Обходит папку средствами Windows: так видны атрибуты, и обход не уходит по ссылкам.
void walk(const QString &absDir, const QString &relPrefix, bool hiddenParent, SourceScan &scan,
          const std::atomic<bool> &cancel)
{
    WIN32_FIND_DATAW fd;
    const std::wstring pattern = paths::native(absDir) + L"\\*";
    const HANDLE h = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr,
                                      FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) {
        if (scan.error.isEmpty())
            scan.error = QStringLiteral("Не удалось прочитать папку «%1»: %2")
                             .arg(QDir::toNativeSeparators(absDir), paths::systemMessage(GetLastError()));
        return;
    }
    QVector<std::pair<QString, bool>> dirs;
    do {
        if (cancel) {
            scan.cancelled = true;
            break;
        }
        const QString name = QString::fromWCharArray(fd.cFileName);
        if (name == QLatin1String(".") || name == QLatin1String(".."))
            continue;
        const bool hidden = hiddenParent || (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM));
        const QString rel = relPrefix + name;
        const bool isDir = fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY;
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && paths::isReparsePoint(absDir + QLatin1Char('/') + name)) {
            SourceFile f;
            f.rel = isDir ? rel + QStringLiteral("/…") : rel;
            f.hidden = hidden;
            f.included = false;
            f.note = QStringLiteral("ссылка — не входит");
            scan.files.push_back(f);
            continue;
        }
        if (isDir) {
            dirs.push_back({name, hidden});
            continue;
        }
        SourceFile f;
        f.rel = rel;
        f.size = (qint64(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
        f.hidden = hidden;
        scan.files.push_back(f);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    for (const auto &[name, hidden] : dirs) {
        if (cancel || !scan.error.isEmpty())
            return;
        walk(absDir + QLatin1Char('/') + name, relPrefix + name + QLatin1Char('/'), hidden, scan, cancel);
    }
}

bool isLinkNote(const SourceFile &f) { return f.note.startsWith(QStringLiteral("ссылка")); }

} // namespace

void applyInclusion(SourceScan &scan, bool includeHidden, const QString &outputPath)
{
    const QString outKey = outputPath.isEmpty() ? QString() : paths::key(QFileInfo(outputPath).absoluteFilePath());
    scan.includedCount = 0;
    scan.includedSize = 0;
    scan.hiddenCount = 0;
    for (SourceFile &f : scan.files) {
        if (f.hidden)
            ++scan.hiddenCount;
        if (isLinkNote(f))
            continue;
        f.included = true;
        f.note.clear();
        if (!outKey.isEmpty() && paths::key(scan.fullPath(f)) == outKey) {
            f.included = false;
            f.note = QStringLiteral("это сам создаваемый .torrent — не входит");
        } else if (f.hidden && !includeHidden) {
            f.included = false;
            f.note = QStringLiteral("скрытый — не входит");
        } else if (f.hidden) {
            f.note = QStringLiteral("скрытый — войдёт");
        }
        if (f.included) {
            ++scan.includedCount;
            scan.includedSize += f.size;
        }
    }
}

SourceScan scanSource(const QString &path, bool includeHidden, const QString &outputPath, const std::atomic<bool> &cancel)
{
    SourceScan scan;
    const QString clean = QDir::cleanPath(QDir::fromNativeSeparators(path.trimmed()));
    const QFileInfo info(clean);
    if (path.trimmed().isEmpty() || !info.isAbsolute()) {
        scan.error = QStringLiteral("Укажите полный путь к файлу или папке.");
        return scan;
    }
    if (!info.exists()) {
        scan.error = QStringLiteral("Файл или папка не найдены.");
        return scan;
    }
    if (info.isRoot() || info.fileName().isEmpty()) {
        scan.error = QStringLiteral("Нельзя раздать весь диск целиком. Выберите папку на нём.");
        return scan;
    }
    scan.parentDir = info.absolutePath();
    while (scan.parentDir.size() > 3 && scan.parentDir.endsWith(QLatin1Char('/')))
        scan.parentDir.chop(1);
    if (scan.parentDir.endsWith(QLatin1Char('/')))
        scan.parentDir.chop(1); // «C:/» хранится как «C:», слеш добавит fullPath()
    scan.name = info.fileName();
    scan.isFolder = info.isDir();

    if (scan.isFolder) {
        walk(clean, QString(), false, scan, cancel);
        std::sort(scan.files.begin(), scan.files.end(), [](const SourceFile &a, const SourceFile &b) {
            return a.rel.compare(b.rel, Qt::CaseInsensitive) < 0;
        });
    } else {
        SourceFile f;
        f.rel = scan.name;
        f.size = info.size();
        // Одиночный файл пользователь выбрал явно, скрытый он или нет.
        scan.files.push_back(f);
    }
    if (scan.cancelled || !scan.error.isEmpty())
        return scan;
    applyInclusion(scan, includeHidden, outputPath);
    return scan;
}

int autoPieceLength(qint64 total)
{
    // Стремимся примерно к тысяче частей: .torrent остаётся маленьким, а проверка — быстрой.
    qint64 piece = 32 * 1024;
    while (piece < 16 * 1024 * 1024 && total / piece > 1400)
        piece *= 2;
    return int(piece);
}

CreateJob::CreateJob(SourceScan scan, CreateOptions options, QObject *parent)
    : QObject(parent), m_scan(std::move(scan)), m_options(std::move(options))
{
}

CreateJob::~CreateJob()
{
    cancel();
    if (m_thread) {
        m_thread->wait();
        delete m_thread;
    }
}

void CreateJob::start()
{
    if (m_thread)
        return;
    m_thread = QThread::create([this] { run(); });
    m_thread->setObjectName(QStringLiteral("hashing"));
    m_thread->start(QThread::LowPriority);
}

void CreateJob::cancel() { m_cancel = true; }

// Считает хеши частей: файлы читаются подряд, хеши считают несколько потоков. Готовая функция
// libtorrent здесь не подходит: остановить её можно только исключением, а её потоки чтения
// в этот миг ещё работают с уже освобождённой памятью.
using Progress = std::function<void(int donePieces, int pieces, qint64 doneBytes)>;
static QString hashPieces(lt::create_torrent &ct, const QString &parentDir, qint64 total, const std::atomic<bool> &cancel, const Progress &progress)
{
    const int pieces = ct.num_pieces(), pieceLength = ct.piece_length();
    const int threads = std::clamp(QThread::idealThreadCount() / 2, 1, 6);
    std::vector<lt::sha1_hash> hashes(static_cast<size_t>(pieces));
    std::atomic<int> done{0};
    // Сколько частей держать в памяти одновременно: не больше 64 МБ, но всем потокам по одной.
    QSemaphore room(std::max(threads + 1, std::min(threads * 4, 64 * 1024 * 1024 / pieceLength)));
    QThreadPool pool;
    pool.setMaxThreadCount(threads);

    struct Handle {
        HANDLE h = INVALID_HANDLE_VALUE;
        ~Handle() { close(); }
        void close()
        {
            if (h != INVALID_HANDLE_VALUE)
                CloseHandle(h);
            h = INVALID_HANDLE_VALUE;
        }
    } file;
    std::vector<std::pair<QString, qint64>> files; // в том порядке, в каком они лежат в торренте
    for (const lt::create_file_entry &f : ct.file_list())
        files.emplace_back(QDir::toNativeSeparators(parentDir + QLatin1Char('/') + bridge::qs(f.filename)), f.size);
    size_t current = 0;
    qint64 left = files.front().second; // сколько осталось прочитать в текущем файле
    QString problem;
    QElapsedTimer tick;
    tick.start();

    for (int piece = 0; piece < pieces && problem.isEmpty() && !cancel; ++piece) {
        room.acquire();
        const int size = int(std::min<qint64>(pieceLength, total - qint64(piece) * pieceLength));
        auto data = std::make_shared<std::vector<char>>(static_cast<size_t>(size));
        int filled = 0;
        while (filled < size && problem.isEmpty()) {
            if (left == 0) {
                file.close();
                left = files[++current].second;
                continue;
            }
            const QString &path = files[current].first;
            if (file.h == INVALID_HANDLE_VALUE)
                file.h = CreateFileW(paths::native(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                     OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
            DWORD got = 0;
            const DWORD want = DWORD(std::min<qint64>(size - filled, left));
            if (file.h == INVALID_HANDLE_VALUE || !ReadFile(file.h, data->data() + filled, want, &got, nullptr))
                problem = QStringLiteral("Не удалось прочитать «%1»: %2").arg(path, paths::systemMessage(GetLastError()));
            else if (got == 0)
                problem = QStringLiteral("Файл «%1» стал короче, пока считались хеши. Дождитесь, пока он будет записан, и повторите.").arg(path);
            filled += int(got);
            left -= got;
        }
        if (!problem.isEmpty())
            break;
        pool.start([data, piece, &hashes, &done, &room] {
            hashes[static_cast<size_t>(piece)] = lt::hasher(lt::span<const char>(data->data(), static_cast<std::ptrdiff_t>(data->size()))).final();
            ++done;
            room.release();
        });
        if (tick.elapsed() > 80) {
            tick.restart();
            progress(done, pieces, std::min(total, qint64(done) * pieceLength));
        }
    }
    pool.waitForDone(); // потоки пользуются переменными этой функции
    if (!problem.isEmpty() || cancel)
        return problem;
    for (int i = 0; i < pieces; ++i)
        ct.set_hash(lt::piece_index_t(i), hashes[static_cast<size_t>(i)]);
    progress(pieces, pieces, total);
    return {};
}

void CreateJob::run()
{
    auto fail = [&](const QString &text) { emit finished(false, false, text, {}); };

    // Нечитаемый файл лучше назвать сразу, а не после часа хеширования.
    std::vector<lt::create_file_entry> entries;
    qint64 total = 0;
    for (const SourceFile &f : std::as_const(m_scan.files)) {
        if (m_cancel) {
            emit finished(false, true, {}, {});
            return;
        }
        if (!f.included)
            continue;
        const QString full = m_scan.fullPath(f);
        const HANDLE h = CreateFileW(paths::native(full).c_str(), GENERIC_READ,
                                     FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            fail(QStringLiteral("Не удалось прочитать «%1»: %2").arg(QDir::toNativeSeparators(full), paths::systemMessage(GetLastError())));
            return;
        }
        LARGE_INTEGER size{};
        GetFileSizeEx(h, &size);
        CloseHandle(h);
        if (size.QuadPart != f.size) {
            fail(QStringLiteral("Файл «%1» изменился. Дождитесь, пока он будет записан, и повторите.").arg(QDir::toNativeSeparators(full)));
            return;
        }
        const QString inTorrent = m_scan.isFolder ? m_scan.name + QLatin1Char('\\') + QDir::toNativeSeparators(f.rel) : f.rel;
        entries.emplace_back(bridge::ss(inTorrent), f.size);
        total += f.size;
    }
    if (entries.empty() || total == 0) {
        fail(QStringLiteral("В выбранном нет данных для раздачи: все файлы пустые или исключены."));
        return;
    }

    try {
        const int pieceLength = m_options.pieceLength > 0 ? m_options.pieceLength : autoPieceLength(total);
        // Формат v1 понимают все клиенты.
        lt::create_torrent ct(std::move(entries), pieceLength, lt::create_torrent::v1_only);
        ct.set_creator("NordTorrent " NORD_VERSION);
        ct.set_creation_date(QDateTime::currentSecsSinceEpoch());
        if (!m_options.comment.trimmed().isEmpty())
            ct.set_comment(m_options.comment.trimmed().toUtf8().constData());
        for (const TrackerEntry &t : std::as_const(m_options.trackers))
            ct.add_tracker(bridge::ss(t.url), t.tier);
        ct.set_priv(m_options.isPrivate);

        emit progress(0, ct.num_pieces(), 0, total);
        const QString problem = hashPieces(ct, m_scan.parentDir, total, m_cancel,
                                           [&](int done, int pieces, qint64 bytes) { emit progress(done, pieces, bytes, total); });
        if (m_cancel)
            throw Cancelled{};
        if (!problem.isEmpty()) {
            fail(problem);
            return;
        }

        const std::vector<char> buf = ct.generate_buf();
        const QByteArray data(buf.data(), qsizetype(buf.size()));

        // Убеждаемся, что прочитанный обратно торрент указывает ровно на те же файлы.
        QString err;
        const TorrentMetaPtr meta = parseTorrent(data, &err);
        if (!meta) {
            fail(QStringLiteral("Созданный файл не прошёл проверку: %1").arg(err));
            return;
        }
        QHash<QString, qint64> expected;
        for (const SourceFile &f : std::as_const(m_scan.files))
            if (f.included)
                expected.insert(paths::key(m_scan.fullPath(f)), f.size);
        bool same = expected.size() == meta->files.size();
        for (const FileEntry &f : meta->files)
            same = same && expected.value(paths::key(m_scan.parentDir + QLatin1Char('/') + f.path), -1) == f.size;
        if (!same) {
            fail(QStringLiteral("Некоторые имена файлов слишком длинные или недопустимы в торренте. Переименуйте их и повторите."));
            return;
        }

        QDir().mkpath(QFileInfo(m_options.outputPath).absolutePath());
        QSaveFile out(m_options.outputPath);
        if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size() || !out.commit()) {
            fail(QStringLiteral("Не удалось сохранить .torrent: %1").arg(out.errorString()));
            return;
        }
        emit finished(true, false, {}, data);
    } catch (const Cancelled &) {
        emit finished(false, true, {}, {});
    } catch (const std::exception &e) {
        fail(QStringLiteral("Не удалось создать раздачу: %1").arg(QString::fromLocal8Bit(e.what())));
    }
}

} // namespace nord
