#pragma once
#include <QAbstractTableModel>
#include <QHash>
#include <QSet>
#include <QSortFilterProxyModel>
#include <QVector>

#include <functional>

namespace nord::ui {

// Таблица строк, которые обновляются по ключу: выделение и прокрутка не сбиваются.
template <class Row>
class RowModel : public QAbstractTableModel {
public:
    struct ColumnDef {
        QString title;
        int width;
        bool right;
        std::function<QVariant(const Row &, int role)> data;
        std::function<bool(const Row &, const Row &)> less;
    };

    RowModel(QVector<ColumnDef> cols, std::function<QString(const Row &)> key, QObject *parent)
        : QAbstractTableModel(parent), m_cols(std::move(cols)), m_key(std::move(key))
    {
    }

    int rowCount(const QModelIndex &p = {}) const override { return p.isValid() ? 0 : int(m_rows.size()); }
    int columnCount(const QModelIndex &p = {}) const override { return p.isValid() ? 0 : int(m_cols.size()); }

    QVariant data(const QModelIndex &i, int role) const override
    {
        if (!i.isValid() || i.row() >= m_rows.size())
            return {};
        if (role == Qt::TextAlignmentRole)
            return int((m_cols[i.column()].right ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
        return m_cols[i.column()].data(m_rows[i.row()], role);
    }

    QVariant headerData(int s, Qt::Orientation o, int role) const override
    {
        if (o != Qt::Horizontal)
            return {};
        if (role == Qt::DisplayRole)
            return m_cols[s].title;
        if (role == Qt::TextAlignmentRole)
            return int((m_cols[s].right ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
        return {};
    }

    const QVector<ColumnDef> &columns() const { return m_cols; }
    const Row &at(int i) const { return m_rows[i]; }
    QVector<int> widths() const
    {
        QVector<int> w;
        for (const ColumnDef &c : m_cols)
            w << c.width;
        return w;
    }

    void setRows(const QVector<Row> &fresh)
    {
        QHash<QString, int> incoming;
        for (int i = 0; i < fresh.size(); ++i)
            incoming.insert(m_key(fresh[i]), i);
        for (int i = int(m_rows.size()) - 1; i >= 0; --i) {
            if (!incoming.contains(m_key(m_rows[i]))) {
                this->beginRemoveRows({}, i, i);
                m_rows.removeAt(i);
                this->endRemoveRows();
            }
        }
        QSet<int> used;
        for (int i = 0; i < m_rows.size(); ++i) {
            const int src = incoming.value(m_key(m_rows[i]));
            used.insert(src);
            m_rows[i] = fresh[src];
        }
        if (!m_rows.isEmpty())
            emit this->dataChanged(this->index(0, 0), this->index(int(m_rows.size()) - 1, int(m_cols.size()) - 1));
        QVector<Row> added;
        for (int i = 0; i < fresh.size(); ++i)
            if (!used.contains(i) && incoming.value(m_key(fresh[i])) == i)
                added << fresh[i];
        if (!added.isEmpty()) {
            this->beginInsertRows({}, int(m_rows.size()), int(m_rows.size() + added.size()) - 1);
            m_rows += added;
            this->endInsertRows();
        }
    }

private:
    QVector<ColumnDef> m_cols;
    QVector<Row> m_rows;
    std::function<QString(const Row &)> m_key;
};

// Сортировка строк по правилам столбца.
template <class Row>
class RowSorter : public QSortFilterProxyModel {
public:
    RowSorter(RowModel<Row> *m, QObject *parent) : QSortFilterProxyModel(parent), m_rows(m) { setSourceModel(m); }

protected:
    bool lessThan(const QModelIndex &a, const QModelIndex &b) const override
    {
        const auto &less = m_rows->columns()[a.column()].less;
        return less ? less(m_rows->at(a.row()), m_rows->at(b.row())) : a.row() < b.row();
    }

private:
    RowModel<Row> *m_rows;
};

} // namespace nord::ui
