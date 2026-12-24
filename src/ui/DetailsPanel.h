#pragma once
#include <QHash>
#include <QTabWidget>

#include "core/Types.h"
#include "ui/RowModel.h"

class QAbstractItemModel;
class QComboBox;
class QSettings;
class QStandardItemModel;
class QTreeView;

namespace nord {
class Engine;
}

namespace nord::ui {

class FileTreeView;
class InfoTab;
class PiecesMap;
class SpeedGraph;
class SpeedHistory;
class TaskModel;

// Нижняя панель со сведениями о выбранной задаче.
class DetailsPanel : public QTabWidget {
    Q_OBJECT
public:
    enum Tab { Files, Info, Peers, Trackers, Pieces, Graphs, LogTab };

    DetailsPanel(Engine *engine, const TaskModel *model, const SpeedHistory *history, QWidget *parent = nullptr);

    void setTask(const QString &id);
    void refresh(); // данные задачи в списке обновились
    void refreshGraph(int downLimit, int upLimit); // пределы всей программы
    void setAlternatingRows(bool on);
    void setTabIcons(bool on);
    int comfortableHeight() const; // вкладка «Информация» видна целиком
    void saveState(QSettings &s) const;
    void restoreState(QSettings &s);
    QString logText() const;

public slots:
    void setDetails(const nord::DetailsData &d);
    void resetLog(const QString &id, const QVector<nord::LogLine> &lines);
    void appendLog(const QString &id, const nord::LogLine &line);

signals:
    void editTrackersRequested();
    void relocateRequested();
    void openFileRequested(const QString &path);
    void watchRequested(const QString &id, int file);
    void hideRequested();

protected:
    void showEvent(QShowEvent *e) override;
    void hideEvent(QHideEvent *e) override;

private:
    QWidget *buildGraphs();
    void retargetGraph();
    QTreeView *makeTable(QAbstractItemModel *model, const QString &name, const QVector<int> &widths);
    void updateWatch(); // сообщает движку, какие сведения сейчас видны
    static void copyRows(QTreeView *view);

    Engine *m_engine;
    const TaskModel *m_model;
    const SpeedHistory *m_history;
    QString m_id;
    QString m_metaFor;

    InfoTab *m_info = nullptr;
    FileTreeView *m_files = nullptr;
    qint64 m_filesEditedAt = 0;
    RowModel<PeerRow> *m_peers = nullptr;
    RowModel<TrackerRow> *m_trackers = nullptr;
    QTreeView *m_peersView = nullptr;
    QTreeView *m_trackersView = nullptr;
    PiecesMap *m_pieces = nullptr;
    SpeedGraph *m_graph = nullptr;
    QComboBox *m_graphStep = nullptr;
    QComboBox *m_graphKind = nullptr;
    QStandardItemModel *m_log = nullptr;
    QTreeView *m_logView = nullptr;
};

} // namespace nord::ui
