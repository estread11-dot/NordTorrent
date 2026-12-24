#pragma once
#include "core/Settings.h"
#include "core/Types.h"
#include "ui/Widgets.h"

class QCheckBox;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QStackedWidget;

namespace nord {
class Engine;
}

namespace nord::ui {

class FileTreeView;

// Ввод magnet-ссылки или адреса .torrent в интернете (Ctrl+U).
class UrlDialog : public BaseDialog {
    Q_OBJECT
public:
    explicit UrlDialog(QWidget *parent = nullptr);

signals:
    void magnetEntered(const QString &uri);
    void addressEntered(const QString &url); // http(s)-адрес файла .torrent

private:
    void check();
    QLineEdit *m_edit;
    QLabel *m_hint;
    QPushButton *m_ok;
};

// Окно «Добавить новый торрент»: слева — куда и как сохранить, справа — содержимое.
// Для magnet сначала показывает ход получения описания.
class AddTorrentDialog : public BaseDialog {
    Q_OBJECT
public:
    struct Defaults {
        QString folder;
        QStringList recentFolders;
        QStringList labels;
        Settings settings;
    };

    AddTorrentDialog(Engine *engine, const Defaults &defaults, QWidget *parent);
    ~AddTorrentDialog() override;

    void openTorrent(const QByteArray &torrent, const TorrentMetaPtr &meta);
    void openMagnet(const QString &uri, const QString &name);

signals:
    void added(const QString &id, const QString &folder);
    void watchRequested(const QString &id); // «Сразу смотреть»
    void duplicateFound(const QString &id); // такая задача уже есть
    void dontShowAgain();

private:
    QWidget *buildWaiting();
    QWidget *buildFiles();
    void showMeta(const TorrentMetaPtr &meta);
    void updateSummary();
    void followLabel(); // папка метки, если так настроено
    void openMore(); // «Ещё…»: трекеры, скорость и прочие свойства до добавления
    void submit();
    void fail(const QString &text);
    void offerExisting(const QString &id);

    Engine *m_engine;
    Defaults m_defaults;
    QStackedWidget *m_pages;

    // Ожидание описания
    QLabel *m_waitTitle = nullptr;
    QLabel *m_waitStatus = nullptr;
    QLabel *m_waitTracker = nullptr;
    QProgressBar *m_waitBar = nullptr;
    class QTimer *m_waitClock = nullptr;
    qint64 m_waitStarted = 0;
    MetaProgress m_progress;
    quint64 m_fetchToken = 0;
    bool m_fetchOpen = false;

    // Параметры
    FolderEdit *m_folder = nullptr;
    QCheckBox *m_subfolder = nullptr;
    QLineEdit *m_name = nullptr;
    QCheckBox *m_skipCheck = nullptr;
    QCheckBox *m_start = nullptr;
    QCheckBox *m_top = nullptr;
    QCheckBox *m_watch = nullptr;
    QComboBox *m_label = nullptr;
    QCheckBox *m_dontShow = nullptr;
    // Содержимое
    QLabel *m_infoName = nullptr;
    QLabel *m_infoComment = nullptr;
    QLabel *m_infoSize = nullptr;
    QLabel *m_infoDate = nullptr;
    QLabel *m_selected = nullptr;
    FileTreeView *m_tree = nullptr;
    QLabel *m_error = nullptr;
    QPushButton *m_add = nullptr;

    QByteArray m_data;
    TorrentMetaPtr m_meta;
    quint64 m_addToken = 0;
    QString m_autoFolder; // папка, которую подставила программа
    TorrentOptions m_options;
    std::optional<QVector<TrackerEntry>> m_trackers;
    std::optional<QStringList> m_webSeeds;
};

quint64 nextToken(); // уникальный номер запроса к движку

} // namespace nord::ui
