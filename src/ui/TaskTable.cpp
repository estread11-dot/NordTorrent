#include "ui/TaskTable.h"

#include <QContextMenuEvent>
#include <QHeaderView>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QSettings>

#include "ui/Delegates.h"
#include "ui/Theme.h"

namespace nord::ui {

TaskTable::TaskTable(TaskModel *model, QWidget *parent) : QTreeView(parent), m_model(model), m_filter(new TaskFilter(this))
{
    setObjectName(QStringLiteral("taskTable"));
    setAccessibleName(QStringLiteral("Список задач"));
    m_filter->setSourceModel(model);
    setModel(m_filter);
    setItemDelegate(new TaskDelegate(this));
    setRootIsDecorated(false);
    setItemsExpandable(false);
    setUniformRowHeights(true);
    setAllColumnsShowFocus(true);
    setSelectionMode(ExtendedSelection);
    setSelectionBehavior(SelectRows);
    setVerticalScrollMode(ScrollPerPixel);
    setHorizontalScrollMode(ScrollPerPixel);
    setFrameShape(QFrame::NoFrame);
    setEditTriggers(NoEditTriggers);
    setSortingEnabled(true);
    setDragDropMode(NoDragDrop);

    QHeaderView *h = header();
    h->setSectionsMovable(true);
    h->setFirstSectionMovable(true);
    h->setSectionsClickable(true);
    h->setHighlightSections(false);
    h->setStretchLastSection(false);
    h->setMinimumSectionSize(24);
    h->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(h, &QHeaderView::customContextMenuRequested, this, &TaskTable::showHeaderMenu);
    resetColumns();

    connect(selectionModel(), &QItemSelectionModel::selectionChanged, this, &TaskTable::selectionMoved);
    connect(selectionModel(), &QItemSelectionModel::currentRowChanged, this, &TaskTable::selectionMoved);
}

void TaskTable::resetColumns()
{
    QHeaderView *h = header();
    for (int i = 0; i < ColumnCount; ++i) {
        h->moveSection(h->visualIndex(i), i);
        h->setSectionHidden(i, columnHiddenByDefault(i));
        h->resizeSection(i, columnDefaultWidth(i));
    }
    sortByColumn(ColQueue, Qt::AscendingOrder);
}

void TaskTable::saveState(QSettings &s) const
{
    s.setValue(QStringLiteral("table/header"), header()->saveState());
    s.setValue(QStringLiteral("table/columns"), int(ColumnCount));
}

void TaskTable::restoreState(QSettings &s)
{
    // Другой набор столбцов (старая версия программы) — начинаем со стандартного.
    if (s.value(QStringLiteral("table/columns")).toInt() != ColumnCount)
        return;
    if (!header()->restoreState(s.value(QStringLiteral("table/header")).toByteArray())) {
        resetColumns();
        return;
    }
    header()->setSectionHidden(ColName, false);
    sortByColumn(header()->sortIndicatorSection(), header()->sortIndicatorOrder());
}

void TaskTable::showHeaderMenu(const QPoint &pos)
{
    QMenu menu;
    menu.setObjectName(QStringLiteral("columnsMenu"));
    for (int i = 0; i < ColumnCount; ++i) {
        QAction *a = menu.addAction(i == ColQueue ? QStringLiteral("Место в очереди (№)") : columnTitle(i));
        a->setCheckable(true);
        a->setChecked(!header()->isSectionHidden(i));
        a->setEnabled(i != ColName);
        a->setData(i);
    }
    menu.addSeparator();
    QAction *reset = menu.addAction(QStringLiteral("Вернуть стандартные столбцы"));
    QAction *chosen = menu.exec(header()->mapToGlobal(pos));
    if (!chosen)
        return;
    if (chosen == reset) {
        resetColumns();
        return;
    }
    const int col = chosen->data().toInt();
    header()->setSectionHidden(col, !chosen->isChecked());
    if (chosen->isChecked() && header()->sectionSize(col) < 30)
        header()->resizeSection(col, columnDefaultWidth(col));
}

QStringList TaskTable::selectedIds() const
{
    QModelIndexList rows = selectionModel()->selectedRows();
    std::sort(rows.begin(), rows.end(), [](const QModelIndex &a, const QModelIndex &b) { return a.row() < b.row(); });
    QStringList out;
    for (const QModelIndex &i : std::as_const(rows))
        out << i.data(TaskModel::IdRole).toString();
    return out;
}

QString TaskTable::currentId() const
{
    const QModelIndex cur = selectionModel()->currentIndex();
    if (cur.isValid() && selectionModel()->isRowSelected(cur.row(), {}))
        return cur.data(TaskModel::IdRole).toString();
    const QStringList ids = selectedIds();
    return ids.isEmpty() ? QString() : ids.first();
}

void TaskTable::selectIds(const QStringList &ids, bool scroll)
{
    QItemSelection sel;
    QModelIndex first;
    for (const QString &id : ids) {
        const QModelIndex i = m_filter->mapFromSource(m_model->indexOf(id));
        if (!i.isValid())
            continue;
        if (!first.isValid())
            first = i;
        sel.select(i, i);
    }
    if (!first.isValid())
        return;
    selectionModel()->setCurrentIndex(first, QItemSelectionModel::NoUpdate);
    selectionModel()->select(sel, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    if (scroll)
        scrollTo(first);
}

void TaskTable::contextMenuEvent(QContextMenuEvent *e)
{
    if (e->reason() == QContextMenuEvent::Mouse && !indexAt(e->pos()).isValid())
        clearSelection();
    QPoint pos = e->globalPos();
    if (e->reason() == QContextMenuEvent::Keyboard && currentIndex().isValid())
        pos = viewport()->mapToGlobal(visualRect(currentIndex()).bottomLeft() + QPoint(40, 0));
    emit menuRequested(pos);
}

void TaskTable::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Escape) {
        clearSelection();
        return;
    }
    if (e->key() == Qt::Key_Space) {
        emit toggleRequested();
        return;
    }
    // Не включаем быстрый поиск Qt по первым буквам: для него есть строка поиска.
    if (!e->text().isEmpty() && e->text().at(0).isPrint() && e->modifiers() == Qt::NoModifier) {
        e->ignore();
        return;
    }
    QTreeView::keyPressEvent(e);
}

QString TaskTable::watchAt(const QPoint &pos) const
{
    const QModelIndex i = indexAt(pos);
    const TaskInfo *t = i.isValid() && i.column() == ColWatch ? m_model->find(i.data(TaskModel::IdRole).toString()) : nullptr;
    return t && t->meta->hasMedia ? t->id : QString();
}

void TaskTable::mouseReleaseEvent(QMouseEvent *e)
{
    QTreeView::mouseReleaseEvent(e);
    if (e->button() == Qt::LeftButton && e->modifiers() == Qt::NoModifier)
        if (const QString id = watchAt(e->position().toPoint()); !id.isEmpty())
            emit watchRequested(id);
}

void TaskTable::mouseDoubleClickEvent(QMouseEvent *e)
{
    if (watchAt(e->position().toPoint()).isEmpty()) // первый щелчок уже открыл плеер
        QTreeView::mouseDoubleClickEvent(e);
}

void TaskTable::paintEvent(QPaintEvent *e)
{
    QTreeView::paintEvent(e);
    if (m_filter->rowCount() > 0)
        return;
    const bool none = m_model->rowCount() == 0;
    const QString title = none ? QStringLiteral("Здесь появятся ваши загрузки и раздачи") : QStringLiteral("В этой категории задач нет");
    const QString hint = none ? QStringLiteral("Перетащите сюда файл .torrent или воспользуйтесь кнопками выше:\n"
                                               "Ctrl+O — открыть файл, Ctrl+U — вставить magnet-ссылку, Ctrl+N — раздать своё")
                              : QStringLiteral("Выберите другую категорию слева или очистите строку поиска");
    QPainter p(viewport());
    const QRect area = viewport()->rect().adjusted(px(20), 0, -px(20), 0);
    QFont big = font();
    big.setPointSizeF(big.pointSizeF() * 1.3);
    constexpr int flags = Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap;
    const int h1 = QFontMetrics(big).boundingRect(area, flags, title).height();
    const int h2 = fontMetrics().boundingRect(area, flags, hint).height();
    int y = qMax(4, (area.height() - h1 - h2 - px(8)) / 2);
    p.setPen(colors::textMuted);
    p.setFont(big);
    p.drawText(QRect(area.left(), y, area.width(), h1), flags, title);
    y += h1 + px(8);
    p.setFont(font());
    p.drawText(QRect(area.left(), y, area.width(), h2), flags, hint);
}

} // namespace nord::ui
