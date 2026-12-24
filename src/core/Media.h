#pragma once
// Что из торрента можно смотреть и слушать, и субтитры к видео.

#include <QString>
#include <QVector>

#include "core/Types.h"

namespace nord::media {

bool isVideo(const QString &name);
bool isAudio(const QString &name);
bool isSubtitles(const QString &name);
inline bool isPlayable(const QString &name) { return isVideo(name) || isAudio(name); }

// Файлы для просмотра по порядку: все видео, а если их нет — вся музыка. Рекламные
// отрывки (sample) пропускаются, если есть что-то ещё.
QVector<FileEntry> playlist(const TorrentMeta &meta);

// Субтитры, лежащие в торренте рядом с этим видео. При нескольких сериях — только его собственные.
QVector<FileEntry> subtitlesFor(const TorrentMeta &meta, const FileEntry &video);

struct Cue {
    qint64 from = 0; // мс
    qint64 to = 0;
    QString text;
    bool operator==(const Cue &) const = default;
};
// Понимает SRT, WebVTT и текстовую часть ASS/SSA; кодировку определяет сама.
QVector<Cue> parseSubtitles(const QByteArray &data);
// Что показывать в этот миг. Строки, идущие одновременно, складываются.
QString cueAt(const QVector<Cue> &cues, qint64 ms);

} // namespace nord::media
