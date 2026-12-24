#include "core/Media.h"

#include <QCollator>
#include <QRegularExpression>
#include <QSet>
#include <QStringDecoder>

#include <algorithm>

#include <windows.h>

namespace nord::media {

namespace {

QString suffixOf(const QString &name) { return name.section(QLatin1Char('.'), -1).toLower(); }
QString fileOf(const QString &path) { return path.section(QLatin1Char('/'), -1); }
QString folderOf(const QString &path) { return path.section(QLatin1Char('/'), 0, -2); }

// Имя без расширения, чтобы сопоставить «Серия 1.mkv» и «Серия 1.rus.srt».
QString stemOf(const QString &path)
{
    const QString name = fileOf(path);
    const qsizetype dot = name.lastIndexOf(QLatin1Char('.'));
    return (dot > 0 ? name.left(dot) : name).toCaseFolded();
}

QString decode(const QByteArray &data)
{
    if (const auto bom = QStringConverter::encodingForData(data))
        return QStringDecoder(*bom)(data);
    QStringDecoder utf8(QStringConverter::Utf8);
    const QString text = utf8(data);
    if (!utf8.hasError())
        return text;
    // Старые русские субтитры — в кодировке Windows-1251.
    QString out(MultiByteToWideChar(1251, 0, data.constData(), int(data.size()), nullptr, 0), Qt::Uninitialized);
    MultiByteToWideChar(1251, 0, data.constData(), int(data.size()), reinterpret_cast<wchar_t *>(out.data()), int(out.size()));
    return out;
}

qint64 timeOf(const QRegularExpressionMatch &m, int first)
{
    const QString fraction = m.captured(first + 3).leftJustified(3, QLatin1Char('0'));
    return ((m.captured(first).toLongLong() * 60 + m.captured(first + 1).toLongLong()) * 60 + m.captured(first + 2).toLongLong()) * 1000 + fraction.left(3).toLongLong();
}

} // namespace

bool isVideo(const QString &name)
{
    static const QSet<QString> kinds = {
        QStringLiteral("avi"), QStringLiteral("mkv"), QStringLiteral("mp4"), QStringLiteral("m4v"), QStringLiteral("mov"), QStringLiteral("wmv"),
        QStringLiteral("mpg"), QStringLiteral("mpeg"), QStringLiteral("ts"), QStringLiteral("m2ts"), QStringLiteral("mts"), QStringLiteral("vob"),
        QStringLiteral("webm"), QStringLiteral("flv"), QStringLiteral("divx"), QStringLiteral("ogm"), QStringLiteral("ogv"), QStringLiteral("3gp"), QStringLiteral("asf")};
    return kinds.contains(suffixOf(name));
}

bool isAudio(const QString &name)
{
    static const QSet<QString> kinds = {
        QStringLiteral("mp3"), QStringLiteral("flac"), QStringLiteral("ape"), QStringLiteral("wav"), QStringLiteral("ogg"), QStringLiteral("oga"),
        QStringLiteral("opus"), QStringLiteral("m4a"), QStringLiteral("m4b"), QStringLiteral("aac"), QStringLiteral("wma"), QStringLiteral("wv"),
        QStringLiteral("ac3"), QStringLiteral("dts"), QStringLiteral("aiff"), QStringLiteral("dsf")};
    return kinds.contains(suffixOf(name));
}

bool isSubtitles(const QString &name)
{
    static const QSet<QString> kinds = {QStringLiteral("srt"), QStringLiteral("vtt"), QStringLiteral("ass"), QStringLiteral("ssa")};
    return kinds.contains(suffixOf(name));
}

QVector<FileEntry> playlist(const TorrentMeta &meta)
{
    QVector<FileEntry> videos, music;
    for (const FileEntry &f : meta.files) {
        if (f.size <= 0)
            continue;
        if (isVideo(f.path))
            videos << f;
        else if (isAudio(f.path))
            music << f;
    }
    QVector<FileEntry> &out = videos.isEmpty() ? music : videos;
    qint64 largest = 0;
    for (const FileEntry &f : std::as_const(out))
        largest = std::max(largest, f.size);
    const auto sample = [&](const FileEntry &f) { return f.size < largest / 5 && f.path.contains(QLatin1String("sample"), Qt::CaseInsensitive); };
    out.removeIf(sample);
    QCollator c{QLocale{QLocale::Russian}};
    c.setNumericMode(true); // «Серия 2» раньше «Серии 10»
    c.setCaseSensitivity(Qt::CaseInsensitive);
    std::stable_sort(out.begin(), out.end(), [&](const FileEntry &a, const FileEntry &b) { return c.compare(a.path, b.path) < 0; });
    return out;
}

QVector<FileEntry> subtitlesFor(const TorrentMeta &meta, const FileEntry &video)
{
    int videos = 0;
    for (const FileEntry &f : meta.files)
        videos += isVideo(f.path);
    const QString stem = stemOf(video.path), folder = folderOf(video.path);
    QVector<FileEntry> out;
    for (const FileEntry &f : meta.files) {
        if (f.size <= 0 || !isSubtitles(f.path) || !(folder.isEmpty() || f.path.startsWith(folder + QLatin1Char('/'))))
            continue;
        if (videos == 1 || stemOf(f.path).startsWith(stem))
            out << f;
    }
    return out;
}

QVector<Cue> parseSubtitles(const QByteArray &data)
{
    static const QRegularExpression span(QStringLiteral(R"((?:(\d{1,2}):)?(\d{1,2}):(\d{2})[,.](\d{1,3})\s*-->\s*(?:(\d{1,2}):)?(\d{1,2}):(\d{2})[,.](\d{1,3}))"));
    static const QRegularExpression dialogue(QStringLiteral(R"(^Dialogue:[^,]*,\s*(\d+):(\d{2}):(\d{2})[.,](\d{1,3})\s*,\s*(\d+):(\d{2}):(\d{2})[.,](\d{1,3})\s*,(?:[^,]*,){6}(.*)$)"));
    static const QRegularExpression tags(QStringLiteral(R"(<[^>\n]*>|\{\\[^}\n]*\})"));
    const auto clean = [](QString s) {
        s.remove(tags);
        s.replace(QLatin1String("\\N"), QLatin1String("\n"), Qt::CaseInsensitive).replace(QLatin1String("\\h"), QLatin1String(" "));
        return s.trimmed();
    };
    const QStringList lines = decode(data).remove(QLatin1Char('\r')).split(QLatin1Char('\n'));
    QVector<Cue> out;
    for (qsizetype i = 0; i < lines.size() && out.size() < 50000; ++i) {
        if (const auto d = dialogue.match(lines[i]); d.hasMatch()) {
            const Cue cue{timeOf(d, 1), timeOf(d, 5), clean(d.captured(9))};
            if (cue.to > cue.from && !cue.text.isEmpty())
                out << cue;
            continue;
        }
        const auto m = span.match(lines[i]);
        if (!m.hasMatch())
            continue;
        QStringList text;
        while (i + 1 < lines.size() && !lines[i + 1].trimmed().isEmpty())
            text << lines[++i];
        const Cue cue{timeOf(m, 1), timeOf(m, 5), clean(text.join(QLatin1Char('\n')))};
        if (cue.to > cue.from && !cue.text.isEmpty())
            out << cue;
    }
    std::stable_sort(out.begin(), out.end(), [](const Cue &a, const Cue &b) { return a.from < b.from; });
    return out;
}

QString cueAt(const QVector<Cue> &cues, qint64 ms)
{
    const auto end = std::upper_bound(cues.begin(), cues.end(), ms, [](qint64 t, const Cue &c) { return t < c.from; });
    QStringList now;
    for (auto it = end; it != cues.begin() && now.size() < 4;) {
        --it;
        if (it->to > ms && !now.contains(it->text))
            now.prepend(it->text);
        if (ms - it->from > 60000) // длиннее минуты реплик не бывает
            break;
    }
    return now.join(QLatin1Char('\n'));
}

} // namespace nord::media
