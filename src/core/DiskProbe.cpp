#include "core/DiskProbe.h"

#include <QDir>
#include <QMutexLocker>

#include "core/PathGuard.h"

#include <windows.h>

namespace nord {

static bool dirExists(const QString &path)
{
    const DWORD a = GetFileAttributesW(paths::native(path).c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

DiskInfo probeDisk(const QString &folder)
{
    DiskInfo info;
    if (folder.isEmpty())
        return info;
    // Не даём Windows показать окно «Вставьте диск».
    DWORD oldMode = 0;
    SetThreadErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, &oldMode);

    QString p = QDir::cleanPath(QDir::fromNativeSeparators(folder));
    info.folderExists = dirExists(p);
    // Поднимаемся до ближайшей существующей папки: сама папка может быть ещё не создана.
    while (!dirExists(p)) {
        const int slash = int(p.lastIndexOf(QLatin1Char('/')));
        if (slash <= 0 || (p.startsWith(QLatin1String("//")) && slash <= 2)) {
            p.clear();
            break;
        }
        p.truncate(slash);
        if (p.size() == 2 && p.at(1) == QLatin1Char(':')) {
            p += QLatin1Char('/');
            if (!dirExists(p))
                p.clear();
            break;
        }
    }
    if (!p.isEmpty()) {
        info.rootExists = true;
        ULARGE_INTEGER avail{}, total{};
        std::wstring wide = paths::native(p);
        if (wide.back() != L'\\')
            wide += L'\\'; // сетевым путям нужна завершающая черта
        if (GetDiskFreeSpaceExW(wide.c_str(), &avail, &total, nullptr)) {
            info.freeBytes = qint64(avail.QuadPart);
            info.totalBytes = qint64(total.QuadPart);
        }
    }
    SetThreadErrorMode(oldMode, nullptr);
    return info;
}

void DiskProbe::setFolders(const QStringList &folders)
{
    QMutexLocker lock(&m_mutex);
    if (folders == m_folders)
        return;
    m_folders = folders;
    m_kick = true;
    m_wake.wakeAll();
}

void DiskProbe::wakeNow()
{
    QMutexLocker lock(&m_mutex);
    m_kick = true;
    m_wake.wakeAll();
}

void DiskProbe::stop()
{
    {
        QMutexLocker lock(&m_mutex);
        m_stop = true;
        m_wake.wakeAll();
    }
    if (!wait(3000)) { // завис на сетевом диске — не держим выход из программы
        terminate();
        wait(1000);
    }
}

void DiskProbe::run()
{
    for (;;) {
        QStringList folders;
        {
            QMutexLocker lock(&m_mutex);
            if (m_stop)
                return;
            m_kick = false;
            folders = m_folders;
        }
        QHash<QString, DiskInfo> out;
        for (const QString &f : std::as_const(folders))
            out.insert(f, probeDisk(f));
        emit probed(out);
        QMutexLocker lock(&m_mutex);
        if (!m_stop && !m_kick)
            m_wake.wait(&m_mutex, 3000);
        if (m_stop)
            return;
    }
}

} // namespace nord
