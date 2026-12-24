#include "core/AtomicFile.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

#include <windows.h>

namespace nord {

static QString backupName(const QString &path) { return path + QStringLiteral(".bak"); }

bool atomicWrite(const QString &path, const QByteArray &data, QString *error)
{
    QDir().mkpath(QFileInfo(path).absolutePath());

    // Старая версия становится резервной. Жёсткая ссылка не годится:
    // в профиле на FAT/exFAT их нет, поэтому копируем через временный файл.
    if (QFile::exists(path)) {
        const QString bak = backupName(path);
        const QString tmp = bak + QStringLiteral(".tmp");
        QFile::remove(tmp);
        if (QFile::copy(path, tmp)) {
            const std::wstring from = QDir::toNativeSeparators(tmp).toStdWString();
            const std::wstring to = QDir::toNativeSeparators(bak).toStdWString();
            if (!MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING))
                QFile::remove(tmp);
        }
    }

    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
        if (error)
            *error = file.errorString();
        return false;
    }
    return true;
}

static QByteArray readAll(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return f.readAll();
}

QByteArray readWithBackup(const QString &path, const std::function<bool(const QByteArray &)> &validator,
                          bool *usedBackup)
{
    if (usedBackup)
        *usedBackup = false;
    QByteArray data = readAll(path);
    if (!data.isEmpty() && validator(data))
        return data;
    data = readAll(backupName(path));
    if (!data.isEmpty() && validator(data)) {
        if (usedBackup)
            *usedBackup = true;
        return data;
    }
    return {};
}

void removeWithBackup(const QString &path)
{
    QFile::remove(path);
    QFile::remove(backupName(path));
}

} // namespace nord
