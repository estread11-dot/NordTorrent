#pragma once
// Окна, относящиеся к торрентам: свойства, ограничение скорости, удаление данных.

#include "core/Types.h"
#include "ui/Widgets.h"

class QCheckBox;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QTabWidget;

namespace nord::ui {

// Что можно подставить в команду запуска своей программы.
QString programHelp(bool onStateChange);

// Скорость одного или нескольких торрентов.
class LimitsDialog : public BaseDialog {
    Q_OBJECT
public:
    LimitsDialog(const QString &what, int down, int up, QWidget *parent);

signals:
    void chosen(int down, int up);

private:
    RateSpin *m_down;
    RateSpin *m_up;
};

// «Свойства торрента»: вкладки «Общие» и «Дополнительно». Одинаково служит и для
// торрентов из списка, и для ещё не добавленных (кнопка «Ещё…»).
class PropertiesDialog : public BaseDialog {
    Q_OBJECT
public:
    struct Values {
        TorrentOptions options;
        QVector<TrackerEntry> trackers;
        QStringList webSeeds;
        bool trackersChanged = false;
        bool webSeedsChanged = false;
    };
    enum Page { General, Advanced };

    PropertiesDialog(const QString &name, bool isPrivate, const TorrentOptions &options, QWidget *parent);
    void setSources(const QVector<TrackerEntry> &trackers, const QStringList &webSeeds);
    void openPage(Page p);

signals:
    void saved(const nord::ui::PropertiesDialog::Values &values);

private:
    QWidget *pageGeneral(const TorrentOptions &o);
    QWidget *pageAdvanced(const TorrentOptions &o);
    void checkText();
    bool save();

    bool m_private;
    TorrentOptions m_before;
    QString m_trackersBefore, m_seedsBefore;
    bool m_sourcesKnown = false;

    QTabWidget *m_tabs;
    QPlainTextEdit *m_trackers = nullptr;
    QLabel *m_trackerHint = nullptr;
    QSpinBox *m_up = nullptr;
    QSpinBox *m_down = nullptr;
    QSpinBox *m_uploads = nullptr;
    QCheckBox *m_override = nullptr;
    QSpinBox *m_ratio = nullptr;
    QSpinBox *m_time = nullptr;
    QSpinBox *m_goalSeeds = nullptr;
    QCheckBox *m_superSeed = nullptr;
    QCheckBox *m_dht = nullptr;
    QCheckBox *m_pex = nullptr;
    QCheckBox *m_lsd = nullptr;
    QPlainTextEdit *m_seeds = nullptr;
    QLabel *m_seedHint = nullptr;
    QComboBox *m_run = nullptr;
};

// Подтверждение удаления вместе с файлами.
class DeleteDataDialog : public BaseDialog {
    Q_OBJECT
public:
    DeleteDataDialog(const DeletePlan &plan, bool hasTorrentCopies, QWidget *parent);

signals:
    void confirmed(const nord::DeletePlan &plan, bool toTrash, bool torrentCopies);

private:
    DeletePlan m_plan;
    QCheckBox *m_forever;
    QCheckBox *m_copies;
    QPushButton *m_ok;
};

} // namespace nord::ui
