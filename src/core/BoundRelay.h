#pragma once
// QNetworkAccessManager не умеет выходить в сеть через выбранное подключение. Этот местный посредник
// умеет: соединения он открывает только с указанных адресов. Нужен, когда разрешён лишь VPN.

#include <QHostAddress>
#include <QList>
#include <QNetworkProxy>
#include <QTcpServer>

class QTcpSocket;

namespace nord::net {

class BoundRelay : public QTcpServer {
    Q_OBJECT
public:
    // from — адреса подключения; служит каждый первый: один IPv4 и один IPv6.
    // proxy — посредник, которого выбрал пользователь: тогда с адреса подключения открываем соединение к нему.
    BoundRelay(const QStringList &from, const QNetworkProxy &proxy, QObject *parent = nullptr);
    QNetworkProxy proxy() const; // через него и нужно отправлять запросы

protected:
    void incomingConnection(qintptr handle) override;

private:
    bool chained() const { return m_next.type() != QNetworkProxy::NoProxy; }
    void connectOut(QTcpSocket *inner, const QString &host, quint16 port, qsizetype attempt, bool unknownHost);
    QList<QHostAddress> m_from;
    const QNetworkProxy m_next;
};

} // namespace nord::net
