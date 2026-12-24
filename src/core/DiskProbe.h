#pragma once
#include <QHash>
#include <QMutex>
#include <QObject>
#include <QStringList>
#include <QThread>
#include <QWaitCondition>

#include "core/Types.h"

namespace nord {

// Однократная проверка. Может надолго зависнуть на отключённом сетевом диске,
// поэтому вызывать её следует только из рабочего потока.
DiskInfo probeDisk(const QString &folder);

// Периодически проверяет папки в собственном потоке.
class DiskProbe : public QThread {
    Q_OBJECT
public:
    explicit DiskProbe(QObject *parent = nullptr) : QThread(parent) { setObjectName(QStringLiteral("disk-probe")); }
    ~DiskProbe() override { stop(); }

    void setFolders(const QStringList &folders); // потокобезопасно
    void wakeNow();
    void stop();

signals:
    void probed(const QHash<QString, nord::DiskInfo> &result);

protected:
    void run() override;

private:
    QMutex m_mutex;
    QWaitCondition m_wake;
    QStringList m_folders;
    bool m_stop = false;
    bool m_kick = false;
};

} // namespace nord
