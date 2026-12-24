#include "ui/CategoryPanel.h"

#include <QMap>

#include "ui/Icons.h"
#include "ui/Theme.h"

namespace nord::ui {

static constexpr int kCategoryRole = Qt::UserRole + 1;
static constexpr int kLabelRole = Qt::UserRole + 2;
static constexpr int kTitleRole = Qt::UserRole + 3;

CategoryPanel::CategoryPanel(const TaskModel *model, QWidget *parent) : ClassicTree(FullRow, parent), m_model(model)
{
    setObjectName(QStringLiteral("categoryPanel"));
    setAccessibleName(QStringLiteral("Категории"));

    using G = Glyph;
    using C = Category;
    m_torrents = addItem(nullptr, C::All, QStringLiteral("Торренты"), icon(G::Torrents));
    addItem(m_torrents, C::Downloading, QStringLiteral("Загрузка"), icon(G::Downloading));
    addItem(m_torrents, C::Seeding, QStringLiteral("Раздаётся"), icon(G::Seeding));
    addItem(m_torrents, C::Completed, QStringLiteral("Завершено"), icon(G::Completed));
    addItem(m_torrents, C::Active, QStringLiteral("Активные"), icon(G::Active));
    addItem(m_torrents, C::Inactive, QStringLiteral("Неактивные"), icon(G::Inactive));
    addItem(m_torrents, C::Paused, QStringLiteral("Приостановленные"), icon(G::Pause));
    addItem(m_torrents, C::Stopped, QStringLiteral("Остановленные"), icon(G::Stop));
    addItem(m_torrents, C::Error, QStringLiteral("Ошибки"), icon(G::Error));
    m_labelsRoot = addItem(nullptr, C::AnyLabel, QStringLiteral("Метки"), icon(G::Label));
    addItem(m_labelsRoot, C::NoLabel, QStringLiteral("Без метки"), icon(G::Label, colors::idle));
    m_torrents->setExpanded(true);
    m_labelsRoot->setExpanded(true);
    setCurrentItem(m_torrents);

    connect(this, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *item) {
        if (item)
            emit categoryChosen(Category(item->data(0, kCategoryRole).toInt()), item->data(0, kLabelRole).toString());
    });
    connect(model, &TaskModel::contentChanged, this, &CategoryPanel::refresh);
    refresh();
}

QTreeWidgetItem *CategoryPanel::addItem(QTreeWidgetItem *parent, Category c, const QString &title, const QIcon &ic, const QString &label)
{
    auto *item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(this);
    item->setIcon(0, ic);
    item->setData(0, kCategoryRole, int(c));
    item->setData(0, kLabelRole, label);
    item->setData(0, kTitleRole, title);
    if (c != Category::Label)
        m_fixed.insert(int(c), item);
    return item;
}

void CategoryPanel::setCount(QTreeWidgetItem *item, int count)
{
    QString full = item->data(0, kTitleRole).toString();
    if (item != m_labelsRoot)
        full += QStringLiteral(" (%1)").arg(count);
    const QString text = m_compact ? QString() : full;
    if (item->text(0) != text)
        item->setText(0, text);
    if (item->toolTip(0) != full)
        item->setToolTip(0, full);
}

void CategoryPanel::refresh()
{
    QMap<QString, int> labels;
    for (const QString &l : std::as_const(m_fixedLabels))
        labels.insert(l, 0);
    QHash<int, int> counts;
    for (const TaskInfo &t : m_model->all()) {
        for (auto it = m_fixed.cbegin(); it != m_fixed.cend(); ++it)
            counts[it.key()] += matches(t, Category(it.key()), {});
        if (!t.label.isEmpty())
            ++labels[t.label];
    }
    for (auto it = m_fixed.cbegin(); it != m_fixed.cend(); ++it)
        setCount(it.value(), counts.value(it.key()));

    for (int i = m_labelsRoot->childCount() - 1; i >= 1; --i) { // нулевой пункт — «Без метки»
        QTreeWidgetItem *item = m_labelsRoot->child(i);
        const QString label = item->data(0, kLabelRole).toString();
        if (labels.contains(label)) {
            setCount(item, labels.take(label));
            continue;
        }
        if (item == currentItem())
            setCurrentItem(m_torrents);
        delete item;
    }
    for (auto it = labels.cbegin(); it != labels.cend(); ++it) {
        QTreeWidgetItem *item = addItem(m_labelsRoot, Category::Label, it.key(), icon(Glyph::Label), it.key());
        setCount(item, it.value());
        int at = 1; // по алфавиту, но после «Без метки»
        while (at < m_labelsRoot->childCount() - 1
               && m_labelsRoot->child(at)->data(0, kLabelRole).toString().localeAwareCompare(it.key()) < 0)
            ++at;
        m_labelsRoot->insertChild(at, m_labelsRoot->takeChild(m_labelsRoot->indexOfChild(item)));
    }
}

void CategoryPanel::setFixedLabels(const QStringList &labels)
{
    if (labels == m_fixedLabels)
        return;
    m_fixedLabels = labels;
    refresh();
}

QStringList CategoryPanel::labels() const
{
    QStringList out;
    for (int i = 1; i < m_labelsRoot->childCount(); ++i)
        out << m_labelsRoot->child(i)->data(0, kLabelRole).toString();
    return out;
}

void CategoryPanel::choose(Category c, const QString &label)
{
    if (c != Category::Label) {
        setCurrentItem(m_fixed.value(int(c)));
        return;
    }
    for (int i = 1; i < m_labelsRoot->childCount(); ++i)
        if (m_labelsRoot->child(i)->data(0, kLabelRole).toString() == label)
            setCurrentItem(m_labelsRoot->child(i));
}

void CategoryPanel::setCompact(bool on)
{
    m_compact = on;
    setRootIsDecorated(!on);
    setIndentation(on ? 0 : px(16));
    if (on) {
        setFixedWidth(px(16) + px(12) + 2 * frameWidth());
    } else {
        setMinimumWidth(px(110));
        setMaximumWidth(QWIDGETSIZE_MAX);
    }
    refresh();
}

} // namespace nord::ui
