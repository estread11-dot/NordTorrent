#include "core/Settings.h"

#include <QDir>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QStandardPaths>

#include "core/AtomicFile.h"

#include <windows.h>
#include <dpapi.h>

namespace nord {

namespace {

// Пароль прокси шифрует сама Windows: расшифровать его может только эта учётная запись
// на этом компьютере. Открытым текстом он в файл настроек не попадает.
QString protect(const QString &text)
{
    if (text.isEmpty())
        return {};
    QByteArray plain = text.toUtf8();
    DATA_BLOB in{DWORD(plain.size()), reinterpret_cast<BYTE *>(plain.data())}, out{};
    if (!CryptProtectData(&in, L"NordTorrent", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
        return {};
    const QByteArray data(reinterpret_cast<const char *>(out.pbData), qsizetype(out.cbData));
    LocalFree(out.pbData);
    return QString::fromLatin1(data.toBase64());
}

QString unprotect(const QString &text)
{
    QByteArray data = QByteArray::fromBase64(text.toLatin1());
    if (data.isEmpty())
        return {};
    DATA_BLOB in{DWORD(data.size()), reinterpret_cast<BYTE *>(data.data())}, out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
        return {}; // профиль перенесён с другого компьютера — пароль придётся ввести заново
    const QString plain = QString::fromUtf8(reinterpret_cast<const char *>(out.pbData), qsizetype(out.cbData));
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return plain;
}

} // namespace

int randomListenPort()
{
    // Динамический диапазон; порты 6881–6889 многие трекеры блокируют.
    return QRandomGenerator::global()->bounded(49160, 65500);
}

Settings Settings::defaults()
{
    Settings s;
    const auto place = [](QStandardPaths::StandardLocation l) { return QDir::toNativeSeparators(QStandardPaths::writableLocation(l)); };
    s.planGrid = QString(7 * 24, QLatin1Char('0'));
    s.labelRules = {QStringLiteral("Видео|avi mkv mp4 m4v mov wmv mpg mpeg ts m2ts vob webm flv"),
                    QStringLiteral("Музыка|mp3 flac ape wav ogg opus m4a aac wma dsf dff cue"),
                    QStringLiteral("Документы|pdf djvu epub fb2 mobi azw3 doc docx rtf txt odt xls xlsx ppt pptx")};
    s.labelFolders = {QStringLiteral("Видео|") + place(QStandardPaths::MoviesLocation), QStringLiteral("Музыка|") + place(QStandardPaths::MusicLocation),
                      QStringLiteral("Документы|") + place(QStandardPaths::DocumentsLocation)};
    s.downloadDir = QDir::toNativeSeparators(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
    s.port = randomListenPort();
    return s;
}

static QString systemDownloads()
{
    return QDir::toNativeSeparators(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
}

QString Settings::effectiveDownloadDir() const
{
    return downloadDirOn && QDir::isAbsolutePath(downloadDir) ? downloadDir : systemDownloads();
}

qint64 Settings::trafficCapBytes() const
{
    const int shift = trafficCapUnit == CapMB ? 20 : (trafficCapUnit == CapGB ? 30 : 40);
    return qint64(trafficCapValue) << shift;
}

Settings::PlanMode Settings::planAt(const QDateTime &when) const
{
    if (!planOn)
        return PlanFull;
    const int at = (when.date().dayOfWeek() - 1) * 24 + when.time().hour();
    return at < planGrid.size() ? PlanMode(qBound(0, planGrid.at(at).digitValue(), 3)) : PlanFull;
}

// Метку получает тот вид файлов, на который приходится больше половины объёма.
QString Settings::labelFor(const QVector<FileEntry> &files) const
{
    if (!labelRulesOn)
        return {};
    qint64 total = 0;
    for (const FileEntry &f : files)
        total += f.size;
    for (const QString &rule : labelRules) {
        const QStringList kinds = rule.section(QLatin1Char('|'), 1).split(QLatin1Char(' '), Qt::SkipEmptyParts);
        qint64 sum = 0;
        for (const FileEntry &f : files)
            if (kinds.contains(f.path.section(QLatin1Char('.'), -1), Qt::CaseInsensitive))
                sum += f.size;
        if (sum > 0 && sum * 2 > total)
            return rule.section(QLatin1Char('|'), 0, 0);
    }
    return {};
}

QString Settings::folderFor(const QString &label) const
{
    if (!labelRulesOn || label.isEmpty())
        return {};
    for (const QString &rule : labelFolders)
        if (rule.section(QLatin1Char('|'), 0, 0).compare(label, Qt::CaseInsensitive) == 0)
            return rule.section(QLatin1Char('|'), 1);
    return {};
}

QVector<int> Settings::speedChoices(bool down) const
{
    QVector<int> out;
    if (speedListsOn) {
        for (const QString &part : (down ? speedListDown : speedListUp).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            bool ok = false;
            const int kb = part.trimmed().toInt(&ok);
            if (ok && kb >= 0 && kb <= 2'000'000 && !out.contains(kb * 1024) && out.size() < 40)
                out << kb * 1024;
        }
    }
    if (out.isEmpty())
        for (int kb : {0, 50, 100, 250, 500, 1024, 2048, 5120, 10240})
            out << kb * 1024;
    return out;
}

void Settings::sanitize()
{
    if (downloadDir.trimmed().isEmpty())
        downloadDir = systemDownloads();
    // Галочка без папки не имеет смысла.
    const auto needs = [](bool &on, const QString &dir) { on = on && QDir::isAbsolutePath(dir); };
    needs(moveDoneOn, moveDoneDir);
    needs(torrentCopyOn, torrentCopyDir);
    needs(torrentDoneOn, torrentDoneDir);
    needs(autoLoadOn, autoLoadDir);
    uploadSlots = qBound(0, uploadSlots, 1000);
    seedOnlyUpLimit = qMax(0, seedOnlyUpLimit);
    doubleClickSeed = qBound(0, doubleClickSeed, 3);
    doubleClickDownload = qBound(0, doubleClickDownload, 3);
    if (port < 1 || port > 65535)
        port = randomListenPort();
    if (!bindAddress.isEmpty() && QHostAddress(bindAddress).isNull())
        bindAddress.clear();
    maxConnections = qBound(10, maxConnections, 5000);
    maxConnectionsPerTask = qBound(2, maxConnectionsPerTask, 2000);
    encryption = qBound(0, encryption, 2);
    downLimit = qMax(0, downLimit);
    upLimit = qMax(0, upLimit);
    maxActive = qBound(0, maxActive, 1000);
    maxActiveDownloads = qBound(0, maxActiveDownloads, 1000);
    maxActiveSeeds = qBound(0, maxActiveSeeds, 1000);
    ratioGoal = qBound(0.0, ratioGoal, 10000.0);
    seedTimeGoalMin = qBound(0, seedTimeGoalMin, 60 * 24 * 365 * 10);
    seedsGoal = qBound(0, seedsGoal, 100000);
    goalUpLimit = qMax(0, goalUpLimit);

    proxyType = qBound(0, proxyType, int(ProxyHttp));
    proxyHost = proxyHost.trimmed();
    proxyPort = qBound(1, proxyPort, 65535);
    announceIp = announceIp.trimmed();

    trafficCapValue = qBound(1, trafficCapValue, 1'000'000);
    trafficCapUnit = qBound(0, trafficCapUnit, int(CapTB));
    trafficCapDays = qBound(1, trafficCapDays, 92);
    trafficCapKind = qBound(0, trafficCapKind, int(CapBoth));

    planGrid = planGrid.left(7 * 24).leftJustified(7 * 24, QLatin1Char('0'));
    for (QChar &c : planGrid)
        if (c < QLatin1Char('0') || c > QLatin1Char('3'))
            c = QLatin1Char('0');
    planDownLimit = qMax(0, planDownLimit);
    planUpLimit = qMax(0, planUpLimit);

    cacheMb = qBound(8, cacheMb, 4096);
    openFiles = qBound(8, openFiles, 2000);
    diskThreads = qBound(1, diskThreads, 64);
    hashThreads = qBound(0, hashThreads, 64);
}

// Единое описание полей: и чтение, и запись проходят по одному списку.
template <class S, class V>
static void visit(S &s, V &&v)
{
    v("downloadDirOn", s.downloadDirOn);
    v("downloadDir", s.downloadDir);
    v("rememberLastDir", s.rememberLastDir);
    v("lastDir", s.lastDir);
    v("moveDoneOn", s.moveDoneOn);
    v("moveDoneDir", s.moveDoneDir);
    v("moveDoneLabel", s.moveDoneLabel);
    v("moveDoneOnlyDefault", s.moveDoneOnlyDefault);
    v("torrentCopyOn", s.torrentCopyOn);
    v("torrentCopyDir", s.torrentCopyDir);
    v("torrentDoneOn", s.torrentDoneOn);
    v("torrentDoneDir", s.torrentDoneDir);
    v("autoLoadOn", s.autoLoadOn);
    v("autoLoadDir", s.autoLoadDir);
    v("autoLoadDelete", s.autoLoadDelete);
    v("port", s.port);
    v("randomPort", s.randomPort);
    v("upnp", s.upnp);
    v("natpmp", s.natpmp);
    v("bindAddress", s.bindAddress);
    v("bindAdapter", s.bindAdapter);
    v("bindIsVpn", s.bindIsVpn);
    v("vpnOffered", s.vpnOffered);
    v("maxConnections", s.maxConnections);
    v("maxConnectionsPerTask", s.maxConnectionsPerTask);
    v("uploadSlots", s.uploadSlots);
    v("extraSlots", s.extraSlots);
    v("encryption", s.encryption);
    v("plainIncoming", s.plainIncoming);
    v("utp", s.utp);
    v("proxyType", s.proxyType);
    v("proxyHost", s.proxyHost);
    v("proxyPort", s.proxyPort);
    v("proxyAuth", s.proxyAuth);
    v("proxyUser", s.proxyUser);
    v("proxyHostnames", s.proxyHostnames);
    v("proxyPeers", s.proxyPeers);
    v("proxyNoLocalDns", s.proxyNoLocalDns);
    v("proxyNoLeaks", s.proxyNoLeaks);
    v("proxyStrict", s.proxyStrict);
    v("downLimit", s.downLimit);
    v("upLimit", s.upLimit);
    v("seedOnlyLimitOn", s.seedOnlyLimitOn);
    v("seedOnlyUpLimit", s.seedOnlyUpLimit);
    v("limitOverhead", s.limitOverhead);
    v("limitUtp", s.limitUtp);
    v("limitLocalPeers", s.limitLocalPeers);
    v("stopOnActivity", s.stopOnActivity);
    v("activityIdleSec", s.activityIdleSec);
    v("dht", s.dht);
    v("dhtNew", s.dhtNew);
    v("pex", s.pex);
    v("lsd", s.lsd);
    v("scrape", s.scrape);
    v("announceIp", s.announceIp);
    v("trafficCapOn", s.trafficCapOn);
    v("trafficCapValue", s.trafficCapValue);
    v("trafficCapUnit", s.trafficCapUnit);
    v("trafficCapDays", s.trafficCapDays);
    v("trafficCapKind", s.trafficCapKind);
    v("maxActive", s.maxActive);
    v("maxActiveDownloads", s.maxActiveDownloads);
    v("maxActiveSeeds", s.maxActiveSeeds);
    v("ignoreSlow", s.ignoreSlow);
    v("ratioGoal", s.ratioGoal);
    v("seedTimeGoalMin", s.seedTimeGoalMin);
    v("seedsGoal", s.seedsGoal);
    v("seedsFirst", s.seedsFirst);
    v("goalLimitOn", s.goalLimitOn);
    v("goalUpLimit", s.goalUpLimit);
    v("planOn", s.planOn);
    v("planGrid", s.planGrid);
    v("planDownLimit", s.planDownLimit);
    v("planUpLimit", s.planUpLimit);
    v("planNoDht", s.planNoDht);
    v("labelRulesOn", s.labelRulesOn);
    v("labelRules", s.labelRules);
    v("labelFolders", s.labelFolders);
    v("labelsFixed", s.labelsFixed);
    v("startTasksImmediately", s.startTasksImmediately);
    v("showAddDialog", s.showAddDialog);
    v("minimizeToTray", s.minimizeToTray);
    v("closeToTray", s.closeToTray);
    v("revision", s.revision);
    v("trayAlways", s.trayAlways);
    v("startMinimized", s.startMinimized);
    v("notifyOnComplete", s.notifyOnComplete);
    v("preventSleep", s.preventSleep);
    v("markOfTheWeb", s.markOfTheWeb);
    v("scanOnDone", s.scanOnDone);
    v("confirmRemove", s.confirmRemove);
    v("confirmExit", s.confirmExit);
    v("speedInTitle", s.speedInTitle);
    v("alternateRows", s.alternateRows);
    v("doubleClickSeed", s.doubleClickSeed);
    v("doubleClickDownload", s.doubleClickDownload);
    v("checkAssociations", s.checkAssociations);
    v("player", s.player);
    v("resumePlayback", s.resumePlayback);
    v("playNext", s.playNext);
    v("runOnDone", s.runOnDone);
    v("runOnState", s.runOnState);
    v("speedListsOn", s.speedListsOn);
    v("speedListUp", s.speedListUp);
    v("speedListDown", s.speedListDown);
    v("cacheOn", s.cacheOn);
    v("cacheMb", s.cacheMb);
    v("openFiles", s.openFiles);
    v("diskThreads", s.diskThreads);
    v("hashThreads", s.hashThreads);
    v("advanced", s.advanced);
    v("dhtBootstrap", s.dhtBootstrap);
}

static void readValue(const QJsonValue &j, QString &out) { if (j.isString()) out = j.toString(); }
static void readValue(const QJsonValue &j, bool &out) { if (j.isBool()) out = j.toBool(); }
static void readValue(const QJsonValue &j, int &out) { if (j.isDouble()) out = int(qBound(-2147483647.0, j.toDouble(), 2147483647.0)); }
static void readValue(const QJsonValue &j, double &out) { if (j.isDouble()) out = j.toDouble(); }
static void readValue(const QJsonValue &j, QStringList &out)
{
    if (!j.isArray())
        return;
    out.clear();
    for (const QJsonValue &v : j.toArray())
        if (v.isString())
            out << v.toString();
}

static QJsonValue toJson(const QStringList &list) { return QJsonArray::fromStringList(list); }
template <class T>
static QJsonValue toJson(const T &value) { return QJsonValue(value); }

Settings Settings::load(const QString &path, bool *damaged)
{
    Settings s = defaults();
    bool usedBackup = false;
    const QByteArray data = readWithBackup(path, [](const QByteArray &d) {
        return QJsonDocument::fromJson(d).isObject();
    }, &usedBackup);
    if (damaged)
        *damaged = usedBackup || (data.isEmpty() && QFileInfo::exists(path));
    const QJsonObject o = QJsonDocument::fromJson(data).object();
    s.revision = 0; // в файлах первых версий такой записи нет
    visit(s, [&](const char *key, auto &field) { readValue(o.value(QLatin1String(key)), field); });
    s.proxyPassword = unprotect(o.value(QLatin1String("proxyPassword")).toString());
    // До поколения 1 крестик завершал программу, и в файле записано именно это.
    // Один раз включаем «Закрывать в трей»; дальше действует выбор пользователя.
    if (s.revision < 1)
        s.closeToTray = true;
    s.revision = 1;
    s.sanitize();
    return s;
}

bool Settings::save(const QString &path, QString *error) const
{
    QJsonObject o;
    visit(*this, [&](const char *key, const auto &field) { o.insert(QLatin1String(key), toJson(field)); });
    o.insert(QLatin1String("proxyPassword"), protect(proxyPassword));
    return atomicWrite(path, QJsonDocument(o).toJson(), error);
}

Profile Profile::standard()
{
    Profile p;
    p.dir = QDir::fromNativeSeparators(qEnvironmentVariable("APPDATA"));
    if (p.dir.isEmpty())
        p.dir = QDir::homePath() + QStringLiteral("/AppData/Roaming");
    p.dir += QStringLiteral("/NordTorrent");
    p.isDefault = true;
    return p;
}

Profile Profile::at(const QString &dir)
{
    Profile p;
    p.dir = QDir::cleanPath(QDir(dir).absolutePath());
    p.isDefault = p.dir.compare(standard().dir, Qt::CaseInsensitive) == 0;
    return p;
}

} // namespace nord
