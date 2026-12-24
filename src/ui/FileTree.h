#pragma once
// Дерево файлов торрента: общее для окна добавления и вкладки «Файлы».

#include <QAbstractItemModel>
#include <QTreeView>

#include <memory>
#include <vector>

#include "core/Types.h"

class QSortFilterProxyModel;

namespace nord::ui {

class FileTreeModel : public QAbstractItemModel {
    Q_OBJECT
public:
    enum Col { Name, Size, Done, Percent, PieceCount, Pieces, Priority, ColumnsFull };
    enum Role { IsFolderRole = Qt::UserRole + 1, RelPathRole, SortRole, FirstPieceRole, PieceCountRole, FileIndexRole };

    // showProgress — показывать ход загрузки и части (для существующих задач).
    explicit FileTreeModel(bool showProgress, QObject *parent = nullptr);
    ~FileTreeModel() override;

    void setMeta(const TorrentMetaPtr &meta, const QVector<int> &priorities);
    void setDone(const QVector<qint64> &done);             // по номеру файла
    void setPieces(const QByteArray &pieces); // PieceState на каждую часть торрента
    const QByteArray &pieces() const { return m_pieces; }
    void setPrioritiesSilently(const QVector<int> &prio);  // пришли от движка
    const QVector<int> &priorities() const { return m_priorities; }
    void setPriority(const QModelIndexList &rows, int priority);
    void setAll(int priority);
    qint64 selectedSize() const;
    int selectedCount() const;
    int fileCount() const { return m_meta ? int(m_meta->files.size()) : 0; }
    TorrentMetaPtr meta() const { return m_meta; }

    QModelIndex index(int row, int column, const QModelIndex &parent = {}) const override;
    QModelIndex parent(const QModelIndex &child) const override;
    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    bool setData(const QModelIndex &index, const QVariant &value, int role) override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;
    QVariant headerData(int section, Qt::Orientation o, int role) const override;

signals:
    void edited(); // пользователь изменил выбор или приоритеты

private:
    struct Node;
    Node *node(const QModelIndex &i) const;
    void recount(Node *n);
    void refreshAll(int firstColumn, int lastColumn, const QModelIndex &parent = {});
    void applyPriority(Node *n, int priority);
    int logical(int column) const { return m_showProgress || column < Done ? column : column + (Priority - Done); }

    bool m_showProgress;
    TorrentMetaPtr m_meta;
    QVector<int> m_priorities;
    QVector<qint64> m_done;
    QByteArray m_pieces;
    std::unique_ptr<Node> m_root;
};

class FileTreeView : public QTreeView {
    Q_OBJECT
public:
    explicit FileTreeView(bool showProgress, QWidget *parent = nullptr);
    FileTreeModel *files() const { return m_files; }
    void setMeta(const TorrentMetaPtr &meta, const QVector<int> &priorities);
    void setBaseFolder(const QString &folder) { m_folder = folder; } // включает пункты «Открыть»

signals:
    void openRequested(const QString &path);
    void watchRequested(int file); // номер файла в торренте

protected:
    void contextMenuEvent(QContextMenuEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;

private:
    QModelIndexList sourceRows() const;
    FileTreeModel *m_files;
    QSortFilterProxyModel *m_sorter;
    QString m_folder;
    bool m_showProgress;
};

// Открывает файл в связанной программе (видео и музыку — в player, если это сторонняя
// программа); перед исполняемым — предупреждает.
void openUserFile(QWidget *parent, const QString &path, const QString &player);
// Открывает Проводник и выделяет в нём файл или папку.
void revealInExplorer(const QString &path);

} // namespace nord::ui
