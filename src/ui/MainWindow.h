#pragma once
#include <QHash>
#include <QMainWindow>
#include <QPointer>

#include <functional>

#include "core/Settings.h"
#include "core/Types.h"
#include "platform/Shell.h"
#include "ui/SpeedGraph.h"

class QAction;
class QActionGroup;
class QLineEdit;
class QMenu;
class QSplitter;
class QSystemTrayIcon;

namespace nord {
class Engine;
}

namespace nord::ui {

class CategoryPanel;
class DetailsPanel;
class InfoBar;
class PlayerWindow;
class StatusPanel;
class TaskModel;
class TaskTable;
class TorrentFetcher;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow(Engine *engine, const Profile &profile, const Settings &settings, QWidget *parent = nullptr);
    ~MainWindow() override;

    // Принимает файлы .torrent, magnet-ссылки и пути для новой раздачи.
    void openArguments(const QStringList &args);
    void bringToFront();
    void showAtStart(bool minimized);
    void saveUiState();
    void watch(const QString &id, int file = -1); // видео и музыка; file < 0 — там, где остановились
    void closePlayer(); // до остановки движка: плеер читает через него
    void leave() { m_exiting = true; } // программа закрывается: больше ни о чём не спрашивать
    TaskModel *model() const { return m_model; }
    const Settings &settings() const { return m_settings; }

    // Кто исполняет сон и выключение. Проверки подставляют сюда заглушку.
    std::function<bool(shell::PowerAction, QString *)> powerHandler = shell::perform;

signals:
    void exitRequested(); // команда «Выход» или закрытие окна
    void sessionEnding(); // Windows завершает сеанс: сохраниться немедленно

protected:
    void closeEvent(QCloseEvent *e) override;
    void changeEvent(QEvent *e) override;
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dropEvent(QDropEvent *e) override;
    bool nativeEvent(const QByteArray &type, void *message, qintptr *result) override;
    void showEvent(QShowEvent *e) override;

private:
    QAction *act(const char *name, const QString &text, const QIcon &icon, const QString &key, std::function<void()> run, const QString &hint = {});
    QAction *toggle(const char *name, const QString &text, const QString &key, bool on, std::function<void(bool)> run);
    QAction *action(const char *name) const { return m_actions.value(QLatin1String(name)); }
    void buildActions();
    void buildMenus();
    void buildToolBar();
    void buildCentral();
    void buildTray();
    void connectEngine();
    void restoreUiState();
    void defaultLayout();
    void applyCompactToolBar(bool on);
    void applyInterfaceSettings();

    void updateActions();
    void fillTaskMenu(QMenu *menu);
    void fillLabelMenu(QMenu *menu);
    void fillSpeedMenu(QMenu *menu, bool down);
    void showTaskMenu(const QPoint &globalPos);
    void updateDiskTargets();
    void updateTitle();
    void notify(const QString &task, const QString &title, const QString &text, int ms, bool warning = false); // у часов
    void watchDownloads(); // сон компьютера и действие по окончании загрузок

    void addTorrentFiles(const QStringList &paths, const QString &folder = {});
    void openTorrentFile(const QString &path, const QString &folder = {});
    void openTorrentData(const QByteArray &torrent, const QString &name, const QString &folder = {});
    void openMagnet(const QString &uri);
    void addSilently(const QByteArray &torrent, const TorrentMeta &meta, const QString &folder);
    void createTorrent(const QString &source = {});
    void offerExisting(const QString &id);
    QString defaultFolder() const;
    void confirmAndExit();
    void removeSelected(bool torrentCopies = false);
    void removeSelectedWithData();
    void confirmDelete(const DeletePlan &plan);
    void putMagnets(const QStringList &uris, const QStringList &privateNames);
    void openSettings(int page = -1);
    void applySettings(const Settings &s);
    void openProperties();
    void openLimits();
    void chooseFolder(); // указать папку заново
    void moveData();
    void openFolder();
    void copyMagnet();
    void requestLabel();
    QStringList knownLabels() const;
    void openContent();
    void openFile(const TaskInfo &t, const QString &path, const QString &player, QWidget *parent);
    bool confirmThreats();
    void openPage();
    static QString pageUrl(const TaskInfo &t);
    void doubleClicked();
    void checkAssociation();
    void offerVpn();
    void setGlobalLimit(bool down, int bytesPerSec);
    void rememberFolder(const QString &folder);
    void finishPower(int what);

    template <class F>
    void withSelection(F f); // f(Engine&, ids)

    Engine *m_engine;
    Profile m_profile;
    Settings m_settings;
    SessionStats m_stats;
    QHash<QString, DiskInfo> m_disks;

    TaskModel *m_model;
    SpeedHistory m_history;
    TaskTable *m_table = nullptr;
    CategoryPanel *m_categories = nullptr;
    DetailsPanel *m_details = nullptr;
    StatusPanel *m_status = nullptr;
    InfoBar *m_info = nullptr;
    QSplitter *m_across = nullptr; // категории | остальное
    QSplitter *m_down = nullptr;   // таблица / подробности
    QToolBar *m_toolbar = nullptr;
    QLineEdit *m_search = nullptr;
    QSystemTrayIcon *m_tray = nullptr;
    TorrentFetcher *m_fetcher;
    QPointer<PlayerWindow> m_player;
    quint64 m_externalToken = 0; // адрес для сторонней программы
    QHash<QString, QAction *> m_actions;
    QActionGroup *m_power = nullptr;
    QStringList m_recentFolders;
    QString m_trayTask;  // к какой задаче относится последнее уведомление
    QString m_lastTask;  // что было выбрано в прошлый раз
    quint64 m_deleteToken = 0;
    quint64 m_magnetToken = 0;
    quint64 m_silentToken = 0;
    int m_sideWidth = 0;
    bool m_layoutReady = false;
    bool m_trayHintShown = false;
    bool m_exitWhenMoved = false; // выход отложен до конца переноса файлов
    void stayOpen();              // отменяет такой выход: программа снова нужна
    bool m_exiting = false;
    bool m_awake = false;
    bool m_sawDownloads = false; // с момента выбора действия были незаконченные загрузки
};

} // namespace nord::ui
