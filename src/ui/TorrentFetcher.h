#pragma once
#include <QObject>
#include <QStringList>
#include <QUrl>

#include "core/Settings.h"

namespace nord::ui {

// Скачивает файл .torrent по адресу, который ввёл пользователь. Без cookies и
// без обращения к профилям браузеров.
class TorrentFetcher : public QObject {
    Q_OBJECT
public:
    explicit TorrentFetcher(QObject *parent = nullptr) : QObject(parent) {}
    // from — адреса подключения, через которое разрешено работать; пусто — через любое.
    void fetch(const QUrl &url, const Settings &settings, const QStringList &from);

signals:
    void fetched(const QByteArray &data, const QString &name);
    void redirectedToMagnet(const QString &uri);
    void failed(const QString &host, const QString &reason);
};

} // namespace nord::ui
