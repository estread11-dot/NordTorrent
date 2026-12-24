#pragma once
#include <QLocalServer>
#include <QLockFile>
#include <QObject>
#include <QStringList>

#include <memory>

namespace nord {

// Один профиль — один запущенный экземпляр. Второй передаёт первому свои
// аргументы (файл или magnet-ссылку) и завершается.
class SingleInstance : public QObject {
    Q_OBJECT
public:
    explicit SingleInstance(const QString &profileDir, QObject *parent = nullptr);
    bool tryBecomePrimary();
    // false — первый экземпляр не ответил за waitMs или уже завершается, см. primaryLeaving().
    bool sendToPrimary(const QStringList &args, int waitMs = 5000);
    bool primaryLeaving() const { return m_primaryLeaving; }
    void leave() { m_leaving = true; } // с этого мига другие экземпляры ждут нашего завершения

signals:
    void argumentsReceived(const QStringList &args);

private:
    void readFrom(QLocalSocket *socket);
    QString m_name;
    std::unique_ptr<QLockFile> m_lock;
    QLocalServer *m_server = nullptr;
    bool m_leaving = false;
    bool m_primaryLeaving = false;
};

} // namespace nord
