#pragma once
// Сетевые подключения Windows. Нужны, чтобы работать только через выбранное, например VPN.

#include <QHostAddress>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>
#include <memory>

namespace nord::net {

struct Adapter {
    QString name;          // как в окне сетевых подключений: «Mullvad», «Ethernet»
    QString device;        // имя, которое понимает libtorrent: {GUID}
    QStringList addresses; // без служебных
    bool vpn = false;
    bool operator==(const Adapter &) const = default;
};

// Подключения, которые работают прямо сейчас. VPN — впереди.
QVector<Adapter> adapters();
// Подключение с таким именем; пустое имя в ответе — сейчас его нет.
Adapter adapterNamed(const QString &name);

// Пойдут ли соединения с этим адресом через подключение: Windows сама выбирает им дорогу.
bool leadsThrough(const QHostAddress &to, const Adapter &via);

// Имя, под которым появляется VPN-программа, установленная на этом компьютере, даже если она
// сейчас отключена. Пусто — не нашли.
QString installedVpn();

// Зовёт changed(), когда Windows меняет подключения. Из чужого потока!
class Watcher {
public:
    explicit Watcher(std::function<void()> changed);
    ~Watcher();

private:
    struct Data;
    std::unique_ptr<Data> d;
};

// Для проверок: файл со списком подключений вместо настоящего.
extern QString testAdapters;

} // namespace nord::net
