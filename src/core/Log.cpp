#include "core/Log.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutexLocker>

#include "core/Redact.h"

namespace nord {

static constexpr qint64 kMaxSize = 2 * 1024 * 1024;

Log &Log::instance()
{
    static Log log;
    return log;
}

void Log::open(const QString &path)
{
    QMutexLocker lock(&m_mutex);
    m_path = path;
    QDir().mkpath(QFileInfo(path).absolutePath());
    m_size = QFileInfo(path).size();
}

void Log::close()
{
    QMutexLocker lock(&m_mutex);
    m_path.clear();
}

void Log::rotateIfNeeded()
{
    if (m_size < kMaxSize)
        return;
    const QString old = m_path + QStringLiteral(".1");
    QFile::remove(old);
    QFile::rename(m_path, old);
    m_size = 0;
}

void Log::write(LogLevel level, const QString &text)
{
    QMutexLocker lock(&m_mutex);
    if (m_path.isEmpty())
        return;
    rotateIfNeeded();
    QFile f(m_path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Append))
        return;
    static const char *names[] = {"ИНФО ", "ВНИМ ", "ОШИБ "};
    const QByteArray line = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz ")).toUtf8()
                            + names[int(level)] + redactUrls(text).toUtf8() + "\r\n";
    f.write(line);
    m_size += line.size();
}

} // namespace nord
