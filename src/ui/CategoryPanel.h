#pragma once
#include <QHash>

#include "ui/ClassicTree.h"
#include "ui/TaskModel.h"

namespace nord::ui {

// Боковая панель: «Торренты» и «Метки» со счётчиками в скобках.
class CategoryPanel : public ClassicTree {
    Q_OBJECT
public:
    CategoryPanel(const TaskModel *model, QWidget *parent = nullptr);
    QStringList labels() const;
    void setFixedLabels(const QStringList &labels); // видны и без торрентов
    void choose(Category c, const QString &label = {});
    void setCompact(bool on); // только пиктограммы
    bool isCompact() const { return m_compact; }

signals:
    void categoryChosen(nord::ui::Category category, const QString &label);

private:
    void refresh();
    QTreeWidgetItem *addItem(QTreeWidgetItem *parent, Category c, const QString &title, const QIcon &icon, const QString &label = {});
    void setCount(QTreeWidgetItem *item, int count);

    const TaskModel *m_model;
    QTreeWidgetItem *m_torrents = nullptr;
    QTreeWidgetItem *m_labelsRoot = nullptr;
    QHash<int, QTreeWidgetItem *> m_fixed;
    QStringList m_fixedLabels;
    bool m_compact = false;
};

} // namespace nord::ui
