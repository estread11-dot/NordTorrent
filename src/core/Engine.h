#pragma once
// Движок: единственное место, где программа работает с libtorrent.
// Живёт в собственном потоке. Интерфейс обращается к нему только через post()
// и получает ответы сигналами, поэтому никогда не ждёт диск или сеть.

#include <QObject>

#include <memory>

#include "core/Settings.h"
#include "core/Types.h"

namespace nord {

class Engine : public QObject {
    Q_OBJECT
public:
    Engine(const Profile &profile, const Settings &settings);
    ~Engine() override;

    // Выполняет f(Engine&) в потоке движка.
    template <class F>
    void post(F f)
    {
        QMetaObject::invokeMethod(this, [this, f = std::move(f)]() mutable { f(*this); }, Qt::QueuedConnection);
    }

    // ---- Ниже — только из потока движка ----
    void start();
    void shutdown(); // сохраняет всё и испускает stopped()

    void applySettings(const Settings &settings);

    void add(const AddRequest &request, quint64 token);
    void fetchMetadata(quint64 token, const QString &uri);
    void cancelFetch(quint64 token);

    void startTasks(const QStringList &ids, bool forced);
    void pauseTasks(const QStringList &ids);
    void stopTasks(const QStringList &ids);
    void recheck(const QStringList &ids);
    void reannounce(const QStringList &ids);
    void scan(const QStringList &ids); // проверить загруженное антивирусом

    enum class QueueMove { Up, Down, Top, Bottom };
    void moveInQueue(const QStringList &ids, QueueMove move);

    void setFilePriorities(const QString &id, const QVector<int> &priorities);
    void setLabel(const QStringList &ids, const QString &label);
    void setLimits(const QStringList &ids, int down, int up);
    void setOptions(const QStringList &ids, const TorrentOptions &options);
    void setTrackers(const QString &id, const QVector<TrackerEntry> &trackers);
    void setWebSeeds(const QString &id, const QStringList &urls);

    void moveStorage(const QString &id, const QString &folder);
    void relocate(const QString &id, const QString &folder);

    void planDelete(const QStringList &ids, quint64 token);
    // torrentCopies — заодно убрать в корзину сохранённые программой копии .torrent
    void remove(const QStringList &ids, bool torrentCopies = false);
    void removeWithData(const DeletePlan &plan, bool toTrash, bool torrentCopies = false);

    void watch(const QString &id, unsigned parts);
    void setExtraDisks(const QStringList &folders); // чьё свободное место нужно интерфейсу
    void requestMagnets(const QStringList &ids, quint64 token);
    void requestLog(const QString &id);
    void requestSources(const QString &id, quint64 token); // трекеры и веб-сиды
    void resetTraffic(); // обнулить историю трафика

    // Просмотр во время загрузки, см. EngineStream.cpp. Ответ — streamOpened().
    // external — смотреть будет другая программа: о своём закрытии она не сообщит.
    void openStream(const QString &id, int file, quint64 token, bool external);
    void closeStream(const QString &key);
    void cancelStream(quint64 token); // передумали до того, как пришёл ответ
    void readFile(const QString &id, int file, quint64 token); // небольшой файл целиком, например субтитры
    void saveNow();

signals:
    void started(const QStringList &problems);
    void tasksAdded(const QVector<nord::TaskInfo> &tasks);
    void tasksUpdated(const QVector<nord::TaskInfo> &tasks);
    void tasksRemoved(const QStringList &ids);
    void statsUpdated(const nord::SessionStats &stats);
    void detailsUpdated(const nord::DetailsData &details);
    void disksProbed(const QHash<QString, nord::DiskInfo> &disks);

    void addFinished(quint64 token, const QString &id, const QString &error, bool duplicate);
    void metadataProgress(const nord::MetaProgress &progress);
    void metadataReady(quint64 token, const nord::TorrentMetaPtr &meta);
    void metadataFailed(quint64 token, const QString &error, const QString &duplicateId);

    void taskCompleted(const QString &id, const QString &name, const QString &folder);
    void taskFailed(const QString &id, const QString &name, const QString &text);
    void threatFound(const QString &id, const QString &name, const QString &text);
    void notice(const QString &text); // сообщение для строки состояния

    void deletePlanReady(quint64 token, const nord::DeletePlan &plan);
    void deleteFinished(const nord::DeleteReport &report);
    void magnetsReady(quint64 token, const QStringList &uris, const QStringList &privateNames);
    void sourcesReady(quint64 token, const QVector<nord::TrackerEntry> &trackers, const QStringList &webSeeds);

    void streamOpened(quint64 token, const nord::StreamInfo &info, const QString &error);
    void streamUpdated(const nord::StreamState &state);
    void streamClosed(const QString &key, const QString &why);
    void fileRead(quint64 token, const QByteArray &data); // пусто — не удалось

    void logReset(const QString &id, const QVector<nord::LogLine> &lines);
    void logAppended(const QString &id, const nord::LogLine &line);

    void stopped();

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace nord
