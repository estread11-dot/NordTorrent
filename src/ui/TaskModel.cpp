#include "ui/TaskModel.h"

#include <QCollator>
#include <QDir>

#include <compare>
#include <limits>

#include "core/Format.h"
#include "ui/Icons.h"
#include "ui/Theme.h"
#include "ui/Widgets.h"

namespace nord::ui {

namespace {

struct ColumnSpec {
    const char *title;
    const char *hint;
    int width;
    bool hidden;
    bool right;
};

const ColumnSpec kColumns[ColumnCount] = {
    {"№", "Место в очереди", 30, false, true},
    {"Имя", "", 226, false, false},
    {"Смотреть", "Видео и музыку можно включить, не дожидаясь конца загрузки", 26, false, false},
    {"Размер", "Размер выбранных файлов", 70, false, true},
    {"Состояние", "Что происходит с торрентом и сколько уже готово", 190, false, false},
    {"Сиды", "Источники с полным набором: подключено (известно всего)", 58, false, true},
    {"Пиры", "Участники без полного набора: подключено (известно всего)", 58, false, true},
    {"Загрузка", "Скорость приёма", 78, false, true},
    {"Отдача", "Скорость отдачи", 78, false, true},
    {"Время", "Сколько осталось до конца загрузки", 80, false, false},
    {"Соотношение", "Коэффициент раздачи: отдано / загружено", 84, false, true},
    {"Готово", "Доля полученных и проверенных данных", 92, true, false},
    {"Сиды/Пиры", "Сколько источников приходится на одного скачивающего", 76, true, true},
    {"Загружено", "Принято из сети за всё время", 76, true, true},
    {"Отдано", "Отдано в сеть за всё время", 76, true, true},
    {"Добавлен", "Дата добавления", 110, true, false},
    {"Завершён", "Когда загрузка закончилась", 110, true, false},
    {"Время раздачи", "", 96, true, true},
    {"Метка", "", 96, true, false},
    {"Расположение", "Папка, в которой лежат файлы", 220, true, false},
};

QString countText(int connected, int total)
{
    return total > connected ? QStringLiteral("%1 (%2)").arg(connected).arg(total) : QString::number(connected);
}

double seedsPerPeer(const TaskInfo &t) { return t.peersTotal > 0 ? double(t.seedsTotal) / t.peersTotal : (t.seedsTotal > 0 ? std::numeric_limits<double>::infinity() : 0.0); }

int compareText(const QString &a, const QString &b)
{
    static const QCollator collator = [] {
        QCollator c{QLocale{QLocale::Russian}};
        c.setNumericMode(true);
        c.setCaseSensitivity(Qt::CaseInsensitive);
        return c;
    }();
    return collator.compare(a, b);
}

template <class T>
int cmp(const T &a, const T &b) { return a < b ? -1 : (b < a ? 1 : 0); }

} // namespace

QString columnTitle(int c) { return QString::fromUtf8(kColumns[c].title); }
bool columnHiddenByDefault(int c) { return kColumns[c].hidden; }
int columnDefaultWidth(int c) { return px(kColumns[c].width); }

QVariant TaskModel::headerData(int section, Qt::Orientation o, int role) const
{
    if (o != Qt::Horizontal || section < 0 || section >= ColumnCount)
        return {};
    if (section == ColWatch && (role == Qt::DisplayRole || role == Qt::DecorationRole)) // вместо слова — тот же треугольник
        return role == Qt::DisplayRole ? QVariant(QString()) : QVariant(icon(Glyph::Play, colors::idle).pixmap(px(9)));
    if (role == Qt::DisplayRole)
        return columnTitle(section);
    if (role == Qt::ToolTipRole && *kColumns[section].hint)
        return QString::fromUtf8(kColumns[section].hint);
    if (role == Qt::TextAlignmentRole && (section == ColState || section == ColWatch))
        return int(Qt::AlignCenter);
    if (role == Qt::TextAlignmentRole)
        return int((kColumns[section].right ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
    return {};
}

QVariant TaskModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_tasks.size())
        return {};
    const TaskInfo &t = m_tasks.at(index.row());
    const int col = index.column();

    switch (role) {
    case Qt::DisplayRole:
        switch (col) {
        case ColQueue: return t.queuePos > 0 ? QString::number(t.queuePos) : QString();
        case ColName: return t.name;
        case ColSize: return fmt::bytes(t.wantedSize);
        case ColProgress: return fmt::percent(t.progress);
        case ColState:
            // Процент не нужен, только когда всё уже скачано.
            return t.complete && t.state != TaskState::Checking ? fmt::stateText(t) : fmt::stateText(t) + QLatin1Char(' ') + fmt::percent(t.progress);
        case ColSeeds: return countText(t.seedsConnected, t.seedsTotal);
        case ColPeers: return countText(t.peersConnected, t.peersTotal);
        case ColDown: return fmt::rate(t.downRate);
        case ColUp: return fmt::rate(t.upRate);
        case ColEta:
            if (t.state == TaskState::Downloading || t.state == TaskState::Stalled)
                return fmt::duration(t.etaSec);
            return t.state == TaskState::Seeding ? QStringLiteral("∞") : QString();
        case ColRatio: return fmt::ratio(t.ratio);
        case ColSeedsPeers: return t.seedsTotal + t.peersTotal > 0 ? fmt::ratio(seedsPerPeer(t)) : QString();
        case ColDownloaded: return fmt::bytes(t.downloaded);
        case ColUploaded: return fmt::bytes(t.uploaded);
        case ColAdded: return fmt::dateTime(t.addedAt);
        case ColCompleted: return fmt::dateTime(t.completedAt);
        case ColSeedTime: return t.seedingSec > 0 ? fmt::duration(t.seedingSec) : QStringLiteral("—");
        case ColLabel: return t.label;
        case ColFolder: return QDir::toNativeSeparators(t.savePath);
        default: return {};
        }
    case Qt::TextAlignmentRole:
        return int((kColumns[col].right ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
    case Qt::ForegroundRole:
        if ((col == ColSeeds || col == ColPeers || col == ColQueue || col == ColEta) && !(t.downRate || t.upRate))
            return colors::textMuted;
        return {};
    case Qt::ToolTipRole:
        if (col == ColState || col == ColProgress) {
            QString s = fmt::stateText(t);
            if (!t.reason.isEmpty())
                s += QStringLiteral("\n") + t.reason;
            return plainTip(s);
        }
        if (col == ColWatch && t.meta->hasMedia)
            return QStringLiteral("Смотреть или слушать, не дожидаясь конца загрузки");
        if (col == ColName)
            return plainTip(QStringLiteral("%1\n%2").arg(t.name, QDir::toNativeSeparators(t.savePath)));
        if (col == ColFolder)
            return QDir::toNativeSeparators(t.savePath);
        return {};
    case IdRole: return t.id;
    case ProgressRole: return t.progress;
    case StateRole: return int(t.state);
    default: return {};
    }
}

void TaskModel::add(const QVector<TaskInfo> &tasks)
{
    QVector<TaskInfo> fresh;
    for (const TaskInfo &t : tasks)
        if (!m_rows.contains(t.id))
            fresh << t;
    if (!fresh.isEmpty()) {
        beginInsertRows({}, int(m_tasks.size()), int(m_tasks.size() + fresh.size()) - 1);
        for (const TaskInfo &t : std::as_const(fresh)) {
            m_rows.insert(t.id, int(m_tasks.size()));
            m_tasks << t;
        }
        endInsertRows();
    }
    emit contentChanged();
}

void TaskModel::update(const QVector<TaskInfo> &tasks)
{
    for (const TaskInfo &t : tasks) {
        const auto it = m_rows.constFind(t.id);
        if (it == m_rows.constEnd())
            continue;
        m_tasks[*it] = t;
        emit dataChanged(index(*it, 0), index(*it, ColumnCount - 1));
    }
    emit contentChanged();
}

void TaskModel::remove(const QStringList &ids)
{
    for (const QString &id : ids) {
        const int row = m_rows.value(id, -1);
        if (row < 0)
            continue;
        beginRemoveRows({}, row, row);
        m_tasks.removeAt(row);
        m_rows.clear();
        for (int i = 0; i < m_tasks.size(); ++i)
            m_rows.insert(m_tasks.at(i).id, i);
        endRemoveRows();
    }
    emit contentChanged();
}

const TaskInfo *TaskModel::find(const QString &id) const
{
    const auto it = m_rows.constFind(id);
    return it == m_rows.constEnd() ? nullptr : &m_tasks.at(*it);
}

const TaskInfo *TaskModel::findByHashes(const QString &v1, const QString &v2) const
{
    for (const TaskInfo &t : m_tasks)
        if ((!v1.isEmpty() && t.hashV1 == v1) || (!v2.isEmpty() && t.hashV2 == v2))
            return &t;
    return nullptr;
}

QModelIndex TaskModel::indexOf(const QString &id, int column) const
{
    const auto it = m_rows.constFind(id);
    return it == m_rows.constEnd() ? QModelIndex() : index(*it, column);
}

bool matches(const TaskInfo &t, Category c, const QString &label)
{
    const bool failed = t.error != ErrorKind::None;
    const bool active = t.downRate > 0 || t.upRate > 0 || t.state == TaskState::Checking || t.state == TaskState::Moving;
    switch (c) {
    case Category::All: return true;
    case Category::Downloading: return !t.complete && t.mode == RunMode::Running && !failed;
    case Category::Seeding: return t.complete && t.mode == RunMode::Running && !failed;
    case Category::Completed: return t.complete;
    case Category::Active: return active;
    case Category::Inactive: return !active;
    case Category::Paused: return t.mode == RunMode::Paused;
    case Category::Stopped: return t.mode == RunMode::Stopped;
    case Category::Error: return failed;
    case Category::Label: return t.label.compare(label, Qt::CaseInsensitive) == 0;
    case Category::NoLabel: return t.label.isEmpty();
    case Category::AnyLabel: return !t.label.isEmpty();
    }
    return true;
}

TaskFilter::TaskFilter(QObject *parent) : QSortFilterProxyModel(parent) { setDynamicSortFilter(true); }

void TaskFilter::setCategory(Category c, const QString &label)
{
    beginFilterChange();
    m_category = c;
    m_label = label;
    endFilterChange();
}

void TaskFilter::setSearch(const QString &text)
{
    beginFilterChange();
    m_words = text.simplified().toCaseFolded().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    endFilterChange();
}

bool TaskFilter::filterAcceptsRow(int row, const QModelIndex &) const
{
    const TaskInfo &t = tasks()->at(row);
    if (!matches(t, m_category, m_label))
        return false;
    if (m_words.isEmpty())
        return true;
    const QString hay = (t.name + QLatin1Char(' ') + t.label).toCaseFolded();
    for (const QString &w : m_words)
        if (!hay.contains(w))
            return false;
    return true;
}

bool TaskFilter::lessThan(const QModelIndex &l, const QModelIndex &r) const
{
    const TaskInfo &a = tasks()->at(l.row());
    const TaskInfo &b = tasks()->at(r.row());
    const auto eta = [](const TaskInfo &t) { return t.etaSec < 0 ? std::numeric_limits<qint64>::max() : t.etaSec; };
    int c = 0;
    switch (l.column()) {
    case ColQueue: c = cmp(a.queuePos > 0 ? a.queuePos : INT_MAX, b.queuePos > 0 ? b.queuePos : INT_MAX); break;
    case ColName: c = compareText(a.name, b.name); break;
    case ColWatch: c = cmp(b.meta->hasMedia, a.meta->hasMedia); break;
    case ColSize: c = cmp(a.wantedSize, b.wantedSize); break;
    case ColProgress: c = cmp(a.progress, b.progress); break;
    case ColState: c = cmp(int(a.state), int(b.state)); if (!c) c = cmp(a.progress, b.progress); break;
    case ColSeeds: c = cmp(a.seedsConnected, b.seedsConnected); if (!c) c = cmp(a.seedsTotal, b.seedsTotal); break;
    case ColPeers: c = cmp(a.peersConnected, b.peersConnected); if (!c) c = cmp(a.peersTotal, b.peersTotal); break;
    case ColDown: c = cmp(a.downRate, b.downRate); break;
    case ColUp: c = cmp(a.upRate, b.upRate); break;
    case ColEta: c = cmp(eta(a), eta(b)); break;
    case ColRatio: c = cmp(a.ratio, b.ratio); break;
    case ColSeedsPeers: c = cmp(seedsPerPeer(a), seedsPerPeer(b)); break;
    case ColDownloaded: c = cmp(a.downloaded, b.downloaded); break;
    case ColUploaded: c = cmp(a.uploaded, b.uploaded); break;
    case ColAdded: c = cmp(a.addedAt, b.addedAt); break;
    case ColCompleted: c = cmp(a.completedAt, b.completedAt); break;
    case ColSeedTime: c = cmp(a.seedingSec, b.seedingSec); break;
    case ColLabel: c = compareText(a.label, b.label); break;
    case ColFolder: c = compareText(a.savePath, b.savePath); break;
    default: break;
    }
    if (c != 0)
        return c < 0;
    // Равные строки всегда стоят в порядке очереди и не «прыгают» при обновлении.
    return sortOrder() == Qt::AscendingOrder ? a.orderKey < b.orderKey : a.orderKey > b.orderKey;
}

} // namespace nord::ui
