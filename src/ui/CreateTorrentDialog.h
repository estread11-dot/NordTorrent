#pragma once
#include <atomic>
#include <memory>

#include "core/TorrentCreator.h"
#include "ui/Widgets.h"

class QAbstractTableModel;
class QCheckBox;
class QGroupBox;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class QTimer;
class QTreeView;

namespace nord {
class Engine;
}

namespace nord::ui {

// Мастер «Создать раздачу» (Ctrl+N).
class CreateTorrentDialog : public BaseDialog {
    Q_OBJECT
public:
    CreateTorrentDialog(Engine *engine, const QString &saveDir, QWidget *parent);
    ~CreateTorrentDialog() override;

    void setSource(const QString &path); // из перетаскивания или командной строки

signals:
    void added(const QString &id);
    void duplicateFound(const QString &id);
    void saved(const QString &torrentDir);

protected:
    void reject() override;

private:
    QWidget *buildForm();
    QWidget *buildDone();
    void rescan();
    void showScan();
    void updateState();
    void create();
    void onHashed(bool ok, bool cancelled, const QString &error, const QByteArray &torrent);
    void setBusy(bool busy);
    void suggestOutput();
    QString outputPath() const;
    void showError(const QString &text);

    Engine *m_engine;
    QString m_saveDir;
    QStackedWidget *m_pages;

    QLineEdit *m_source = nullptr;
    QCheckBox *m_hidden = nullptr;
    QTreeView *m_list = nullptr;
    class SourceListModel *m_listModel = nullptr;
    QLabel *m_summary = nullptr;
    QPlainTextEdit *m_trackers = nullptr;
    QLabel *m_trackerHint = nullptr;
    QLineEdit *m_comment = nullptr;
    QComboBox *m_piece = nullptr;
    QCheckBox *m_private = nullptr;
    QCheckBox *m_autostart = nullptr;
    QLineEdit *m_output = nullptr;
    bool m_outputEdited = false;
    QWidget *m_inputs = nullptr;
    QProgressBar *m_progress = nullptr;
    QLabel *m_progressText = nullptr;
    QLabel *m_error = nullptr;
    QPushButton *m_create = nullptr;
    QPushButton *m_cancel = nullptr;

    QLabel *m_doneText = nullptr;
    QLabel *m_donePath = nullptr;
    QPushButton *m_copyMagnet = nullptr;
    QLabel *m_doneHint = nullptr;

    SourceScan m_scan;
    quint64 m_scanNo = 0;
    std::shared_ptr<std::atomic<bool>> m_scanCancel;
    QTimer *m_scanDelay = nullptr;
    bool m_scanning = false;
    std::unique_ptr<CreateJob> m_job;
    qint64 m_jobStarted = 0;

    quint64 m_addToken = 0;
    quint64 m_magnetToken = 0;
    QString m_resultPath;
    QString m_resultId;
    bool m_resultPrivate = false;
};

} // namespace nord::ui
