#include "core/BoundRelay.h"

#include <QTcpSocket>
#include <QUrl>

#include <algorithm>

namespace nord::net {

BoundRelay::BoundRelay(const QStringList &from, const QNetworkProxy &proxy, QObject *parent) : QTcpServer(parent), m_next(proxy)
{
    for (const QString &text : from) {
        const QHostAddress a(text);
        const bool known = std::any_of(m_from.begin(), m_from.end(), [&](const QHostAddress &b) { return a.protocol() == b.protocol(); });
        if (!a.isNull() && !known)
            m_from << a;
    }
    std::stable_sort(m_from.begin(), m_from.end(), [](const QHostAddress &a, const QHostAddress &b) {
        return a.protocol() == QAbstractSocket::IPv4Protocol && b.protocol() != QAbstractSocket::IPv4Protocol;
    });
    listen(QHostAddress::LocalHost);
}

QNetworkProxy BoundRelay::proxy() const
{
    if (chained()) {
        QNetworkProxy p = m_next; // вид, имя и пароль остаются
        p.setHostName(QStringLiteral("127.0.0.1"));
        p.setPort(serverPort());
        return p;
    }
    QNetworkProxy p(QNetworkProxy::HttpProxy, QStringLiteral("127.0.0.1"), serverPort());
    p.setCapabilities(QNetworkProxy::TunnelingCapability | QNetworkProxy::HostNameLookupCapability); // только CONNECT
    return p;
}

void BoundRelay::incomingConnection(qintptr handle)
{
    auto *inner = new QTcpSocket(this);
    inner->setSocketDescriptor(handle);
    connect(inner, &QTcpSocket::disconnected, inner, &QObject::deleteLater);
    if (chained())
        return connectOut(inner, m_next.hostName(), m_next.port(), 0, false);
    connect(inner, &QTcpSocket::readyRead, inner, [this, inner] {
        if (inner->property("busy").toBool())
            return; // соединение уже устанавливается или установлено
        const QByteArray head = inner->peek(8192);
        const qsizetype end = head.indexOf("\r\n\r\n");
        if (end < 0 && head.size() < 8192)
            return;
        // CONNECT example.org:443 HTTP/1.1
        const QList<QByteArray> words = head.left(std::max<qsizetype>(0, head.indexOf("\r\n"))).split(' ');
        const QUrl target(words.size() > 1 ? QStringLiteral("tcp://") + QString::fromLatin1(words[1]) : QString(), QUrl::StrictMode);
        if (end < 0 || words.value(0) != "CONNECT" || target.host().isEmpty() || target.port() <= 0) {
            inner->abort();
            return;
        }
        inner->skip(end + 4);
        inner->setProperty("busy", true);
        connectOut(inner, target.host(), quint16(target.port()), 0, false);
    });
}

void BoundRelay::connectOut(QTcpSocket *inner, const QString &host, quint16 port, qsizetype attempt, bool unknownHost)
{
    if (attempt >= m_from.size()) {
        if (chained())
            return inner->abort();
        inner->write(unknownHost ? "HTTP/1.1 404 Not Found\r\n\r\n" : "HTTP/1.1 503 Service Unavailable\r\n\r\n"); // так их понимает Qt
        inner->disconnectFromHost();
        return;
    }
    const QHostAddress from = m_from.at(attempt);
    auto *outer = new QTcpSocket(inner);
    outer->setProxy(QNetworkProxy::NoProxy);
    const auto forward = [](QTcpSocket *a, QTcpSocket *b) {
        connect(a, &QTcpSocket::readyRead, b, [a, b] { b->write(a->readAll()); });
        b->write(a->readAll());
    };
    connect(outer, &QTcpSocket::connected, inner, [this, inner, outer, forward] {
        outer->setProperty("done", true);
        if (!chained())
            inner->write("HTTP/1.1 200 Connection established\r\n\r\n");
        forward(outer, inner);
        forward(inner, outer);
        connect(outer, &QTcpSocket::disconnected, inner, &QTcpSocket::disconnectFromHost);
    });
    connect(outer, &QTcpSocket::errorOccurred, inner, [=, this](QAbstractSocket::SocketError e) {
        if (outer->property("done").toBool())
            return;
        outer->setProperty("done", true);
        outer->deleteLater();
        if (inner->state() == QAbstractSocket::ConnectedState)
            connectOut(inner, host, port, attempt + 1, (attempt == 0 || unknownHost) && e == QAbstractSocket::HostNotFoundError);
    });
    // Запрос к этому же компьютеру наружу не выходит, а с чужого адреса Windows его не пустит.
    const bool here = !from.isLoopback() && (QHostAddress(host).isLoopback() || host.compare(QLatin1String("localhost"), Qt::CaseInsensitive) == 0);
    if (here || outer->bind(from))
        outer->connectToHost(host, port, QIODevice::ReadWrite, from.protocol());
    else
        emit outer->errorOccurred(outer->error()); // подключение только что пропало
}

} // namespace nord::net
