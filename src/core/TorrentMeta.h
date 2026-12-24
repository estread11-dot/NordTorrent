#pragma once
#include <QByteArray>
#include <QString>

#include "core/Types.h"

namespace nord {

// Разбирает содержимое .torrent. При ошибке возвращает nullptr и текст по-русски.
TorrentMetaPtr parseTorrent(const QByteArray &data, QString *error = nullptr);

struct MagnetInfo {
    bool valid = false;
    QString error;
    QString name;
    QString hashV1;
    QString hashV2;
    QString uri; // приведённая ссылка
};
MagnetInfo parseMagnet(const QString &text);

// Имя файла, допустимое в Windows: зарезервированные имена получают «_» в начале.
QString safeFileName(const QString &name);

} // namespace nord
