#pragma once
#include <QMutex>
#include <QString>

#include <cstdio>
#include <memory>

#include "core/Types.h"

namespace nord {

// Общий журнал программы. Пишется в файл профиля, ограничен по размеру.
// Адреса трекеров перед записью сокращаются до имени сервера (redactUrls).
class Log {
public:
    static Log &instance();
    void open(const QString &path);
    void write(LogLevel level, const QString &text);
    void close();

private:
    void rotateIfNeeded();
    QMutex m_mutex;
    QString m_path;
    qint64 m_size = 0;
};

inline void logInfo(const QString &t) { Log::instance().write(LogLevel::Info, t); }
inline void logWarn(const QString &t) { Log::instance().write(LogLevel::Warning, t); }
inline void logError(const QString &t) { Log::instance().write(LogLevel::Error, t); }

} // namespace nord
