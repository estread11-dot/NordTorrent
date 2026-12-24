#pragma once
#include <QTreeView>

#include "ui/TaskModel.h"

class QSettings;

namespace nord::ui {

// Главная таблица: одна строка — одна задача.
class TaskTable : public QTreeView {
    Q_OBJECT
public:
    TaskTable(TaskModel *model, QWidget *parent = nullptr);

    TaskFilter *filter() const { return m_filter; }
    QStringList selectedIds() const;
    QString currentId() const; // задача, чьи подробности показаны внизу
    void selectIds(const QStringList &ids, bool scroll = true);

    void saveState(QSettings &s) const;
    void restoreState(QSettings &s);
    void resetColumns();

signals:
    void selectionMoved();
    void menuRequested(const QPoint &globalPos);
    void toggleRequested();
    void watchRequested(const QString &id);

protected:
    void paintEvent(QPaintEvent *e) override;
    void contextMenuEvent(QContextMenuEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;

private:
    void showHeaderMenu(const QPoint &pos);
    QString watchAt(const QPoint &pos) const; // чью кнопку просмотра нажали
    TaskModel *m_model;
    TaskFilter *m_filter;
};

} // namespace nord::ui
