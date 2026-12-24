#include "app/SingleInstance.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QElapsedTimer>
#include <QLocalSocket>
#include <QThread>

#include "platform/Shell.h"

namespace nord {

static constexpr quint32 kMaxMessage = 256 * 1024;

SingleInstance::SingleInstance(const QString &profileDir, QObject *parent) : QObject(parent)
{
    const QByteArray id = QDir::cleanPath(profileDir).toCaseFolded().toUtf8() + qgetenv("USERNAME");
    m_name = QStringLiteral("NordTorrent-") + QString::fromLatin1(QCryptographicHash::hash(id, QCryptographicHash::Sha256).toHex().left(24));
    QDir().mkpath(profileDir);
    m_lock = std::make_unique<QLockFile>(profileDir + QStringLiteral("/instance.lock"));
    m_lock->setStaleLockTime(0); // занят, пока жив процесс-владелец
}

bool SingleInstance::tryBecomePrimary()
{
    if (!m_lock->tryLock(0))
        return false;
    m_server = new QLocalServer(this);
    m_server->setSocketOptions(QLocalServer::UserAccessOption); // только текущий пользователь
    QLocalServer::removeServer(m_name);
    // Подписываемся до listen(): о тех, кто успел подключиться, она сообщает сразу, ещё изнутри.
    connect(m_server, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *s = m_server->nextPendingConnection()) {
            connect(s, &QLocalSocket::readyRead, this, [this, s] { readFrom(s); });
            connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
            // Читаем уже из цикла событий: изнутри listen() слушать нас ещё некому.
            QMetaObject::invokeMethod(s, [this, s] { readFrom(s); }, Qt::QueuedConnection);
        }
    });
    m_server->listen(m_name);
    return true;
}

void SingleInstance::readFrom(QLocalSocket *s)
{
    if (s->bytesAvailable() > qint64(kMaxMessage)) {
        s->abort();
        return;
    }
    QDataStream in(s);
    in.setVersion(QDataStream::Qt_6_5);
    in.startTransaction();
    QStringList args;
    in >> args;
    if (!in.commitTransaction())
        return;
    const bool refuse = m_leaving && args != QStringList{QStringLiteral("--quit")};
    s->write(refuse ? "no" : "ok");
    s->flush();
    if (!refuse)
        emit argumentsReceived(args);
}

bool SingleInstance::sendToPrimary(const QStringList &args, int waitMs)
{
    QElapsedTimer t;
    t.start();
    do { // первый экземпляр может ещё только запускаться
        QLocalSocket s;
        s.connectToServer(m_name);
        if (s.waitForConnected(500)) {
            qint64 pid = 0;
            m_lock->getLockInfo(&pid, nullptr, nullptr);
            shell::allowForeground(pid); // иначе Windows не даст окну выйти вперёд
            QDataStream out(&s);
            out.setVersion(QDataStream::Qt_6_5);
            out << args;
            s.flush();
            if (!s.waitForReadyRead(3000))
                return false;
            m_primaryLeaving = s.readAll().startsWith("no");
            return !m_primaryLeaving;
        }
        QThread::msleep(100);
    } while (t.elapsed() < waitMs);
    return false;
}

} // namespace nord
