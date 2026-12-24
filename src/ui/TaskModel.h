#pragma once
#include <QAbstractTableModel>
#include <QHash>
#include <QSortFilterProxyModel>
#include <QVector>

#include "core/Types.h"

namespace nord::ui {

enum Column : int {
    ColQueue,
    ColName,
    ColWatch, // кнопка просмотра у торрентов с видео и музыкой
    ColSize,
    ColState, // полоса с состоянием и процентом, например «Загрузка 91,6 %»
    ColSeeds,
    ColPeers,
    ColDown,
    ColUp,
    ColEta,
    ColRatio,
    // Скрыты, пока пользователь их не включит
    ColProgress,
    ColSeedsPeers,
    ColDownloaded,
    ColUploaded,
    ColAdded,
    ColCompleted,
    ColSeedTime,
    ColLabel,
    ColFolder,
    ColumnCount
};

QString columnTitle(int column);
bool columnHiddenByDefault(int column);
int columnDefaultWidth(int column);

class TaskModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Role { IdRole = Qt::UserRole + 1, ProgressRole, StateRole };

    using QAbstractTableModel::QAbstractTableModel;

    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_tasks.size()); }
    int columnCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : ColumnCount; }
    QVariant data(const QModelIndex &index, int role) const override;
    QVariant headerData(int section, Qt::Orientation o, int role) const override;

    void add(const QVector<TaskInfo> &tasks);
    void update(const QVector<TaskInfo> &tasks); // меняет только затронутые строки
    void remove(const QStringList &ids);

    const TaskInfo &at(int row) const { return m_tasks.at(row); }
    const TaskInfo *find(const QString &id) const;
    const TaskInfo *findByHashes(const QString &v1, const QString &v2) const;
    QModelIndex indexOf(const QString &id, int column = 0) const;
    const QVector<TaskInfo> &all() const { return m_tasks; }

signals:
    void contentChanged(); // состав или состояния задач изменились

private:
    QVector<TaskInfo> m_tasks;
    QHash<QString, int> m_rows;
};

// Категории левой панели.
enum class Category {
    All, Downloading, Seeding, Completed, Active, Inactive, Paused, Stopped, Error, Label, NoLabel, AnyLabel,
};
bool matches(const TaskInfo &task, Category category, const QString &label);

class TaskFilter : public QSortFilterProxyModel {
    Q_OBJECT
public:
    explicit TaskFilter(QObject *parent = nullptr);
    void setCategory(Category c, const QString &label);
    void setSearch(const QString &text);
    QString search() const { return m_words.join(QLatin1Char(' ')); }

protected:
    bool filterAcceptsRow(int row, const QModelIndex &parent) const override;
    bool lessThan(const QModelIndex &a, const QModelIndex &b) const override;

private:
    const TaskModel *tasks() const { return static_cast<const TaskModel *>(sourceModel()); }
    Category m_category = Category::All;
    QString m_label;
    QStringList m_words;
};

} // namespace nord::ui
