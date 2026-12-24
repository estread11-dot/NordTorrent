#pragma once
// Местный адрес, по которому плеер читает файл, пока тот загружается.
//
// Сервер слушает только 127.0.0.1: из сети он не виден, а путь содержит случайный ключ,
// без которого данных не получат и другие программы на этом компьютере. Данные отдаются
// по мере появления: если нужной части ещё нет, соединение просто ждёт.

#include <QByteArrayView>
#include <QHash>
#include <QObject>
#include <QString>
#include <QVector>

#include <memory>

class QTcpServer;
class QTcpSocket;

namespace nord {

// Откуда сервер берёт данные одного файла.
class StreamSource {
public:
    virtual ~StreamSource() = default;
    virtual qint64 size() const = 0;
    virtual QByteArray type() const = 0;
    // Данные, начиная с этого места, сколько есть под рукой. Пусто — их пока нет: источник
    // раздобудет их и вызовет StreamServer::dataReady().
    virtual QByteArrayView read(quint64 reader, qint64 pos) = 0;
};

class StreamServer : public QObject {
    Q_OBJECT
public:
    struct Reader {
        quint64 id = 0;
        qint64 pos = 0;       // с какого места плеер будет читать дальше
        bool waiting = false; // данных для него пока нет
    };

    explicit StreamServer(QObject *parent = nullptr);
    ~StreamServer() override;

    bool start(QString *error);
    static QString newKey();
    QString address(const QString &key, const QString &name) const;

    void add(const QString &key, StreamSource *source);
    void remove(const QString &key); // обрывает чтение
    void dataReady(const QString &key);
    QVector<Reader> readers(const QString &key) const;

private:
    struct Connection {
        quint64 id = 0;
        QTcpSocket *socket = nullptr;
        QString key; // пусто, пока запрос не разобран
        QByteArray head;
        qint64 pos = 0;
        qint64 end = 0;
        bool waiting = false;
    };
    void accept();
    void receive(Connection &c);
    void answer(Connection &c);
    void refuse(Connection &c, int code, const char *reason, const QByteArray &headers = {});
    void pump(Connection &c);

    QTcpServer *m_server;
    QHash<QString, StreamSource *> m_sources;
    QHash<quint64, std::shared_ptr<Connection>> m_connections;
    quint64 m_lastId = 0;
};

// Участок из заголовка Range: «bytes=100-», «bytes=100-199», «bytes=-500».
// Возвращает false, если такого участка в файле нет; end — следующий за последним байт.
bool parseRange(const QByteArray &value, qint64 size, qint64 *begin, qint64 *end);

} // namespace nord
