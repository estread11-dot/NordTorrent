#include "core/StreamServer.h"

#include <QHostAddress>
#include <QRandomGenerator>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>

#include <algorithm>

namespace nord {

namespace {

constexpr int kMaxRequest = 16 * 1024;
constexpr qint64 kQueued = 1024 * 1024; // столько держим в очереди сокета
constexpr qint64 kChunk = 256 * 1024;
constexpr int kMaxConnections = 32;

} // namespace

bool parseRange(const QByteArray &value, qint64 size, qint64 *begin, qint64 *end)
{
    const QByteArray v = value.trimmed();
    if (!v.startsWith("bytes=") || v.contains(',')) // несколько участков сразу плееры не просят
        return false;
    const QByteArray spec = v.mid(6).trimmed();
    const qsizetype dash = spec.indexOf('-');
    if (dash < 0)
        return false;
    const QByteArray a = spec.left(dash).trimmed(), b = spec.mid(dash + 1).trimmed();
    bool okA = false, okB = false;
    const qint64 from = a.toLongLong(&okA), to = b.toLongLong(&okB);
    if (a.isEmpty()) { // последние N байт
        if (!okB || to <= 0 || size == 0)
            return false;
        *begin = std::max<qint64>(0, size - to);
        *end = size;
        return true;
    }
    if (!okA || from < 0 || from >= size || (!b.isEmpty() && (!okB || to < from)))
        return false;
    *begin = from;
    *end = b.isEmpty() ? size : std::min(size, to + 1);
    return true;
}

StreamServer::StreamServer(QObject *parent) : QObject(parent), m_server(new QTcpServer(this))
{
    connect(m_server, &QTcpServer::newConnection, this, &StreamServer::accept);
}

StreamServer::~StreamServer()
{
    for (const auto &c : std::as_const(m_connections)) {
        c->socket->disconnect(this);
        c->socket->abort();
    }
}

bool StreamServer::start(QString *error)
{
    if (m_server->isListening())
        return true;
    if (m_server->listen(QHostAddress::LocalHost, 0))
        return true;
    if (error)
        *error = m_server->errorString();
    return false;
}

QString StreamServer::newKey()
{
    quint32 words[4];
    QRandomGenerator::system()->fillRange(words);
    QString key;
    for (const quint32 w : words)
        key += QStringLiteral("%1").arg(w, 8, 16, QLatin1Char('0'));
    return key;
}

// Имя файла в адресе нужно только для заголовка окна стороннего плеера.
QString StreamServer::address(const QString &key, const QString &name) const
{
    return QStringLiteral("http://127.0.0.1:%1/%2/%3").arg(m_server->serverPort()).arg(key, QString::fromLatin1(QUrl::toPercentEncoding(name)));
}

void StreamServer::add(const QString &key, StreamSource *source) { m_sources.insert(key, source); }

void StreamServer::remove(const QString &key)
{
    m_sources.remove(key);
    for (const auto &c : m_connections.values())
        if (c->key == key)
            c->socket->abort();
}

void StreamServer::dataReady(const QString &key)
{
    for (const auto &c : m_connections.values())
        if (c->key == key && c->waiting)
            pump(*c);
}

QVector<StreamServer::Reader> StreamServer::readers(const QString &key) const
{
    QVector<Reader> out;
    for (const auto &c : m_connections)
        if (c->key == key && c->pos < c->end)
            out.push_back({c->id, c->pos, c->waiting});
    std::sort(out.begin(), out.end(), [](const Reader &a, const Reader &b) { return a.id < b.id; });
    return out;
}

void StreamServer::accept()
{
    while (QTcpSocket *s = m_server->nextPendingConnection()) {
        if (m_connections.size() >= kMaxConnections) {
            s->abort();
            s->deleteLater();
            continue;
        }
        const auto c = std::make_shared<Connection>();
        c->id = ++m_lastId;
        c->socket = s;
        m_connections.insert(c->id, c);
        connect(s, &QTcpSocket::readyRead, this, [this, c] { receive(*c); });
        connect(s, &QTcpSocket::bytesWritten, this, [this, c] {
            if (!c->key.isEmpty())
                pump(*c);
        });
        connect(s, &QTcpSocket::disconnected, this, [this, c] {
            m_connections.remove(c->id);
            c->socket->deleteLater();
        });
        QTimer::singleShot(10000, s, [s, c] { // подключился и молчит
            if (c->key.isEmpty())
                s->abort();
        });
    }
}

void StreamServer::receive(Connection &c)
{
    if (!c.key.isEmpty()) { // запрос уже разобран, остальное не нужно
        c.socket->readAll();
        return;
    }
    c.head += c.socket->read(kMaxRequest + 1 - c.head.size());
    if (c.head.contains("\r\n\r\n"))
        answer(c);
    else if (c.head.size() > kMaxRequest)
        refuse(c, 431, "Request Header Fields Too Large");
}

void StreamServer::refuse(Connection &c, int code, const char *reason, const QByteArray &headers)
{
    c.socket->write("HTTP/1.1 " + QByteArray::number(code) + ' ' + reason + "\r\n" + headers + "Content-Length: 0\r\nConnection: close\r\n\r\n");
    c.socket->disconnectFromHost();
}

void StreamServer::answer(Connection &c)
{
    const QList<QByteArray> lines = c.head.left(c.head.indexOf("\r\n\r\n")).replace("\r\n", "\n").split('\n');
    const QList<QByteArray> first = lines.first().split(' ');
    QHash<QByteArray, QByteArray> headers;
    for (qsizetype i = 1; i < lines.size(); ++i)
        if (const qsizetype colon = lines[i].indexOf(':'); colon > 0)
            headers.insert(lines[i].left(colon).trimmed().toLower(), lines[i].mid(colon + 1).trimmed());

    // Открытая в браузере страница не должна дотянуться сюда даже обходными путями.
    const QByteArray port = QByteArray::number(m_server->serverPort());
    const QByteArray host = headers.value("host").toLower();
    if (first.size() != 3 || headers.contains("origin") || (host != "127.0.0.1:" + port && host != "localhost:" + port))
        return refuse(c, 403, "Forbidden");
    if (first[0] != "GET" && first[0] != "HEAD")
        return refuse(c, 405, "Method Not Allowed", "Allow: GET, HEAD\r\n");
    const QString key = QString::fromLatin1(first[1].split('/').value(1));
    StreamSource *source = m_sources.value(key);
    if (!source)
        return refuse(c, 404, "Not Found");

    const qint64 size = source->size();
    qint64 begin = 0, end = size;
    const bool partial = headers.contains("range");
    if (partial && !parseRange(headers.value("range"), size, &begin, &end))
        return refuse(c, 416, "Range Not Satisfiable", "Content-Range: bytes */" + QByteArray::number(size) + "\r\n");

    QByteArray reply = partial ? "HTTP/1.1 206 Partial Content\r\n" : "HTTP/1.1 200 OK\r\n";
    reply += "Content-Type: " + source->type() + "\r\nAccept-Ranges: bytes\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n";
    reply += "Content-Length: " + QByteArray::number(end - begin) + "\r\n";
    if (partial)
        reply += "Content-Range: bytes " + QByteArray::number(begin) + '-' + QByteArray::number(end - 1) + '/' + QByteArray::number(size) + "\r\n";
    c.key = key;
    c.head.clear();
    c.pos = begin;
    c.end = first[0] == "HEAD" ? begin : end;
    c.socket->write(reply + "\r\n");
    pump(c);
}

// Передаёт плееру всё, что уже есть, но не больше, чем он успевает забирать.
void StreamServer::pump(Connection &c)
{
    StreamSource *source = m_sources.value(c.key);
    if (!source || c.socket->state() != QAbstractSocket::ConnectedState)
        return;
    while (c.pos < c.end && c.socket->bytesToWrite() < kQueued) {
        const QByteArrayView data = source->read(c.id, c.pos);
        c.waiting = data.isEmpty();
        if (c.waiting)
            return;
        const qint64 n = std::min({qint64(data.size()), c.end - c.pos, kChunk});
        if (c.socket->write(data.data(), n) != n) {
            c.socket->abort();
            return;
        }
        c.pos += n;
    }
    if (c.pos >= c.end)
        c.socket->disconnectFromHost(); // допишет остаток и закроется
}

} // namespace nord
