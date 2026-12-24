#include "ui/TorrentFetcher.h"

#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>

#include "core/BoundRelay.h"
#include "core/Version.h"

namespace nord::ui {

static constexpr qint64 kMaxSize = 64LL * 1024 * 1024;

void TorrentFetcher::fetch(const QUrl &url, const Settings &settings, const QStringList &from)
{
    // Настроенный прокси действует и здесь: иначе запрос выдал бы настоящий адрес.
    QNetworkProxy proxy(QNetworkProxy::NoProxy);
    if (settings.proxied()) {
        if (settings.proxyType == Settings::ProxySocks4) {
            emit failed(url.host(), QStringLiteral("через прокси SOCKS4 это невозможно, скачайте файл браузером"));
            return;
        }
        proxy.setType(settings.proxyType == Settings::ProxySocks5 ? QNetworkProxy::Socks5Proxy : QNetworkProxy::HttpProxy);
        proxy.setHostName(settings.proxyHost);
        proxy.setPort(quint16(settings.proxyPort));
        if (settings.proxyAuth) {
            proxy.setUser(settings.proxyUser);
            proxy.setPassword(settings.proxyPassword);
        }
    }
    auto *net = new QNetworkAccessManager(this); // свой на каждый файл: исчезнет вместе с ответом
    if (!from.isEmpty())
        proxy = (new nord::net::BoundRelay(from, proxy, net))->proxy();
    net->setProxy(proxy);
    QNetworkRequest rq(url);
    rq.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("NordTorrent/" NORD_VERSION));
    rq.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    rq.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    rq.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    rq.setMaximumRedirectsAllowed(5);
    rq.setTransferTimeout(30000);
    QNetworkReply *reply = net->get(rq);
    connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 done, qint64 total) {
        if (done > kMaxSize || total > kMaxSize)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, net, reply, host = url.host()] {
        net->deleteLater();
        const QUrl next = reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
        if (next.scheme() == QLatin1String("magnet")) {
            emit redirectedToMagnet(next.toString(QUrl::FullyEncoded));
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            QString why;
            switch (reply->error()) {
            case QNetworkReply::HostNotFoundError: why = QStringLiteral("адрес сервера не найден"); break;
            case QNetworkReply::ConnectionRefusedError: why = QStringLiteral("сервер не принимает подключения"); break;
            case QNetworkReply::TimeoutError: why = QStringLiteral("сервер не ответил вовремя"); break;
            case QNetworkReply::OperationCanceledError: why = QStringLiteral("файл слишком большой или сервер отвечает слишком долго"); break;
            case QNetworkReply::SslHandshakeFailedError: why = QStringLiteral("сертификат сайта не прошёл проверку"); break;
            default: why = code > 0 ? QStringLiteral("сервер ответил кодом %1").arg(code) : QStringLiteral("ошибка сети"); break;
            }
            emit failed(host, why);
            return;
        }
        emit fetched(reply->readAll(), reply->url().fileName());
    });
}

} // namespace nord::ui
