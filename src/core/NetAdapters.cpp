#include "core/NetAdapters.h"

#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

#include <winsock2.h>
#include <ws2ipdef.h>
#include <windows.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <objbase.h>

namespace nord::net {

QString testAdapters;

namespace {

bool looksLikeVpn(const IP_ADAPTER_ADDRESSES &a, const QString &name, const QString &description)
{
    if (a.IfType == IF_TYPE_PROP_VIRTUAL || a.IfType == IF_TYPE_PPP || a.IfType == IF_TYPE_TUNNEL)
        return true;
    static const QLatin1String signs[] = {QLatin1String("vpn"), QLatin1String("wireguard"), QLatin1String("wintun"), QLatin1String("tap-"),
                                          QLatin1String("mullvad"), QLatin1String("openvpn"), QLatin1String("nordlynx"), QLatin1String("tunnel")};
    return std::any_of(std::begin(signs), std::end(signs), [&](QLatin1String s) { return name.contains(s, Qt::CaseInsensitive) || description.contains(s, Qt::CaseInsensitive); });
}

QVector<Adapter> fromFile()
{
    QVector<Adapter> out;
    QFile f(testAdapters);
    if (!f.open(QIODevice::ReadOnly))
        return out;
    for (const QJsonValue &v : QJsonDocument::fromJson(f.readAll()).array()) {
        Adapter a;
        a.name = v["name"].toString();
        a.device = v["device"].toString();
        a.addresses = {a.device};
        a.vpn = v["vpn"].toBool();
        out << a;
    }
    return out;
}

} // namespace

QVector<Adapter> adapters()
{
    if (!testAdapters.isEmpty())
        return fromFile();
    QVector<Adapter> out;
    QByteArray buffer;
    ULONG size = 32 * 1024;
    constexpr ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    for (int i = 0; i < 4; ++i) { // список мог вырасти между вызовами
        buffer.resize(size);
        const ULONG e = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES *>(buffer.data()), &size);
        if (e == ERROR_SUCCESS)
            break;
        if (e != ERROR_BUFFER_OVERFLOW)
            return out;
    }
    for (const auto *a = reinterpret_cast<const IP_ADAPTER_ADDRESSES *>(buffer.constData()); a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK)
            continue;
        Adapter x;
        x.name = QString::fromWCharArray(a->FriendlyName);
        x.device = QString::fromLatin1(a->AdapterName);
        x.vpn = looksLikeVpn(*a, x.name, QString::fromWCharArray(a->Description));
        for (const auto *u = a->FirstUnicastAddress; u; u = u->Next) {
            const QHostAddress ip(u->Address.lpSockaddr);
            if (!ip.isLinkLocal() && !ip.isNull())
                x.addresses << QHostAddress(ip.protocol() == QHostAddress::IPv6Protocol ? QHostAddress(ip.toIPv6Address()) : ip).toString();
        }
        if (!x.addresses.isEmpty())
            out << x;
    }
    std::stable_sort(out.begin(), out.end(), [](const Adapter &a, const Adapter &b) { return a.vpn && !b.vpn; });
    return out;
}

Adapter adapterNamed(const QString &name)
{
    for (const Adapter &a : adapters())
        if (a.name.compare(name, Qt::CaseInsensitive) == 0)
            return a;
    return {};
}

bool leadsThrough(const QHostAddress &to, const Adapter &via)
{
    if (!testAdapters.isEmpty() || to.isLoopback())
        return true;
    SOCKADDR_INET a{};
    if (to.protocol() == QHostAddress::IPv4Protocol) {
        a.Ipv4.sin_family = AF_INET;
        a.Ipv4.sin_addr.s_addr = htonl(to.toIPv4Address());
    } else {
        a.Ipv6.sin6_family = AF_INET6;
        const Q_IPV6ADDR v6 = to.toIPv6Address();
        memcpy(&a.Ipv6.sin6_addr, &v6, sizeof v6);
    }
    DWORD index = 0;
    NET_LUID luid{};
    GUID guid{};
    wchar_t text[64] = {};
    return GetBestInterfaceEx(reinterpret_cast<sockaddr *>(&a), &index) == NO_ERROR && ConvertInterfaceIndexToLuid(index, &luid) == NO_ERROR
           && ConvertInterfaceLuidToGuid(&luid, &guid) == NO_ERROR && StringFromGUID2(guid, text, int(std::size(text))) > 0
           && via.device.compare(QString::fromWCharArray(text), Qt::CaseInsensitive) == 0;
}

QString installedVpn()
{
    if (!testAdapters.isEmpty())
        return {};
    const QString files = qEnvironmentVariable("ProgramFiles");
    return QFileInfo(files + QStringLiteral("/Mullvad VPN/Mullvad VPN.exe")).isFile() ? QStringLiteral("Mullvad") : QString();
}

// ---------------------------------------------------------------- Слежение

struct Watcher::Data {
    std::function<void()> changed;
    HANDLE link = nullptr;
    HANDLE address = nullptr;
};

static void WINAPI linkChanged(PVOID self, PMIB_IPINTERFACE_ROW, MIB_NOTIFICATION_TYPE) { (*static_cast<std::function<void()> *>(self))(); }
static void WINAPI addressChanged(PVOID self, PMIB_UNICASTIPADDRESS_ROW, MIB_NOTIFICATION_TYPE) { (*static_cast<std::function<void()> *>(self))(); }

Watcher::Watcher(std::function<void()> changed) : d(std::make_unique<Data>())
{
    d->changed = std::move(changed);
    NotifyIpInterfaceChange(AF_UNSPEC, linkChanged, &d->changed, FALSE, &d->link);
    NotifyUnicastIpAddressChange(AF_UNSPEC, addressChanged, &d->changed, FALSE, &d->address);
}

Watcher::~Watcher() // Windows дождётся вызовов, которые уже идут
{
    if (d->link)
        CancelMibChangeNotify2(d->link);
    if (d->address)
        CancelMibChangeNotify2(d->address);
}

} // namespace nord::net
