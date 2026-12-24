#include "ui/DetailsPanel.h"

#include <QApplication>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QStandardItemModel>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

#include <algorithm>

#include "core/Engine.h"
#include "core/Format.h"
#include "ui/Delegates.h"
#include "ui/FileTree.h"
#include "ui/Icons.h"
#include "ui/InfoTab.h"
#include "ui/PiecesMap.h"
#include "ui/SpeedGraph.h"
#include "ui/TaskModel.h"
#include "ui/Theme.h"
#include "ui/Widgets.h"

namespace nord::ui {

namespace {

QVariant show(const QString &s, int role) { return role == Qt::DisplayRole ? QVariant(s) : QVariant(); }
QString orDash(int v) { return v >= 0 ? QString::number(v) : QStringLiteral("—"); }

RowModel<PeerRow> *makePeerModel(QObject *parent)
{
    using R = PeerRow;
    using Def = RowModel<R>::ColumnDef;
    const auto size = [](qint64 v) { return v ? fmt::bytes(v) : QString(); };
    QVector<Def> cols;
    cols << Def{QStringLiteral("IP"), 130, false, [](const R &r, int role) { return show(r.address, role); },
                [](const R &a, const R &b) { return a.address < b.address; }};
    cols << Def{QStringLiteral("Клиент"), 170, false, [](const R &r, int role) { return show(r.client, role); },
                [](const R &a, const R &b) { return a.client < b.client; }};
    cols << Def{QStringLiteral("Флаги"), 62, false,
                [](const R &r, int role) { return role == Qt::ToolTipRole ? QVariant(r.flagsHint) : show(r.flags, role); },
                [](const R &a, const R &b) { return a.flags < b.flags; }};
    cols << Def{QStringLiteral("%"), 56, true, [](const R &r, int role) { return show(fmt::percent(r.progress), role); },
                [](const R &a, const R &b) { return a.progress < b.progress; }};
    cols << Def{QStringLiteral("Загрузка"), 84, true, [](const R &r, int role) { return show(fmt::rate(r.downRate), role); },
                [](const R &a, const R &b) { return a.downRate < b.downRate; }};
    cols << Def{QStringLiteral("Отдача"), 84, true, [](const R &r, int role) { return show(fmt::rate(r.upRate), role); },
                [](const R &a, const R &b) { return a.upRate < b.upRate; }};
    cols << Def{QStringLiteral("Запросы"), 64, false,
                [](const R &r, int role) {
                    if (role == Qt::ToolTipRole)
                        return QVariant(QStringLiteral("Сколько блоков заказали мы | сколько ждёт он"));
                    return show(r.requestsOut || r.requestsIn ? QStringLiteral("%1 | %2").arg(r.requestsOut).arg(r.requestsIn) : QString(), role);
                },
                [](const R &a, const R &b) { return a.requestsOut + a.requestsIn < b.requestsOut + b.requestsIn; }};
    cols << Def{QStringLiteral("Отдано"), 84, true, [size](const R &r, int role) { return show(size(r.uploaded), role); },
                [](const R &a, const R &b) { return a.uploaded < b.uploaded; }};
    cols << Def{QStringLiteral("Загружено"), 84, true, [size](const R &r, int role) { return show(size(r.downloaded), role); },
                [](const R &a, const R &b) { return a.downloaded < b.downloaded; }};
    cols << Def{QStringLiteral("Порт"), 52, true, [](const R &r, int role) { return show(r.port ? QString::number(r.port) : QString(), role); },
                [](const R &a, const R &b) { return a.port < b.port; }};
    cols << Def{QStringLiteral("Связь"), 52, false, [](const R &r, int role) { return show(r.connection, role); },
                [](const R &a, const R &b) { return a.connection < b.connection; }};
    cols << Def{QStringLiteral("Источник адреса"), 130, false, [](const R &r, int role) { return show(r.source, role); },
                [](const R &a, const R &b) { return a.source < b.source; }};
    return new RowModel<R>(cols, [](const R &r) { return r.address + QLatin1Char('|') + QString::number(r.port) + r.connection; }, parent);
}

RowModel<TrackerRow> *makeTrackerModel(QObject *parent)
{
    using R = TrackerRow;
    using Def = RowModel<R>::ColumnDef;
    QVector<Def> cols;
    cols << Def{QStringLiteral("Имя"), 240, false, [](const R &r, int role) { return role == Qt::ToolTipRole ? QVariant(plainTip(r.url)) : show(r.url, role); }, {}};
    cols << Def{QStringLiteral("Состояние"), 130, false,
                [](const R &r, int role) {
                    if (role == Qt::ForegroundRole)
                        return r.failing ? QVariant(colors::error) : (r.working ? QVariant() : QVariant(colors::textMuted));
                    return show(r.status, role);
                },
                {}};
    cols << Def{QStringLiteral("Обновление"), 86, false,
                [](const R &r, int role) {
                    if (role == Qt::ToolTipRole)
                        return QVariant(QStringLiteral("Через сколько трекер будет опрошен снова"));
                    return show(r.nextAnnounceSec >= 0 ? fmt::duration(r.nextAnnounceSec) : QString(), role);
                },
                {}};
    cols << Def{QStringLiteral("Сиды"), 50, true, [](const R &r, int role) { return show(orDash(r.seeds), role); }, {}};
    cols << Def{QStringLiteral("Пиры"), 50, true, [](const R &r, int role) { return show(orDash(r.peers), role); }, {}};
    cols << Def{QStringLiteral("Загрузок"), 70, true,
                [](const R &r, int role) {
                    if (role == Qt::ToolTipRole)
                        return QVariant(QStringLiteral("Сколько раз раздачу скачали целиком, по данным трекера"));
                    return show(r.builtin ? QString() : orDash(r.downloads), role);
                },
                {}};
    cols << Def{QStringLiteral("Ответ"), 320, false,
                [](const R &r, int role) { return role == Qt::ToolTipRole && !r.message.isEmpty() ? QVariant(plainTip(r.message)) : show(r.message, role); }, {}};
    return new RowModel<R>(cols, [](const R &r) { return r.url; }, parent);
}

} // namespace

DetailsPanel::DetailsPanel(Engine *engine, const TaskModel *model, const SpeedHistory *history, QWidget *parent)
    : QTabWidget(parent), m_engine(engine), m_model(model), m_history(history)
{
    setObjectName(QStringLiteral("detailsPanel"));
    setIconSize(QSize(px(14), px(14)));
    auto *hideButton = new QToolButton;
    hideButton->setObjectName(QStringLiteral("detailsHide"));
    hideButton->setText(QStringLiteral("»"));
    hideButton->setAutoRaise(true);
    hideButton->setIcon(icon(Glyph::Collapse));
    hideButton->setIconSize(QSize(px(12), px(12)));
    hideButton->setToolTip(QStringLiteral("Скрыть подробную информацию (F5)"));
    connect(hideButton, &QToolButton::clicked, this, &DetailsPanel::hideRequested);
    setCornerWidget(hideButton, Qt::TopRightCorner);

    m_files = new FileTreeView(true);
    m_files->setObjectName(QStringLiteral("detailsFiles"));
    addTab(m_files, QStringLiteral("Файлы"));
    connect(m_files, &FileTreeView::openRequested, this, &DetailsPanel::openFileRequested);
    connect(m_files, &FileTreeView::watchRequested, this, [this](int file) { emit watchRequested(m_id, file); });
    connect(m_files->files(), &FileTreeModel::edited, this, [this] {
        m_filesEditedAt = QDateTime::currentMSecsSinceEpoch();
        m_engine->post([id = m_id, p = m_files->files()->priorities()](Engine &e) { e.setFilePriorities(id, p); });
    });

    m_info = new InfoTab;
    addTab(m_info, QStringLiteral("Информация"));
    connect(m_info, &InfoTab::relocateRequested, this, &DetailsPanel::relocateRequested);

    m_peers = makePeerModel(this);
    m_peersView = makeTable(new RowSorter<PeerRow>(m_peers, this), QStringLiteral("peersView"), m_peers->widths());
    m_peersView->sortByColumn(4, Qt::DescendingOrder);
    addTab(m_peersView, QStringLiteral("Пиры"));
    connect(m_peersView, &QTreeView::customContextMenuRequested, this, [this](const QPoint &pos) {
        QMenu menu(this);
        menu.addAction(QStringLiteral("Копировать"), this, [this] { copyRows(m_peersView); })->setEnabled(m_peersView->selectionModel()->hasSelection());
        menu.exec(m_peersView->viewport()->mapToGlobal(pos));
    });

    m_trackers = makeTrackerModel(this);
    m_trackersView = makeTable(m_trackers, QStringLiteral("trackersView"), m_trackers->widths());
    addTab(m_trackersView, QStringLiteral("Трекеры"));
    connect(m_trackersView, &QTreeView::customContextMenuRequested, this, [this](const QPoint &pos) {
        if (m_id.isEmpty())
            return;
        QMenu menu(this);
        menu.addAction(icon(Glyph::Recheck), QStringLiteral("Обновить сейчас"), this, [this] {
            m_engine->post([id = m_id](Engine &e) { e.reannounce({id}); });
        });
        menu.addAction(icon(Glyph::Tracker), QStringLiteral("Изменить список трекеров…"), this, &DetailsPanel::editTrackersRequested);
        menu.addSeparator();
        menu.addAction(QStringLiteral("Копировать"), this, [this] { copyRows(m_trackersView); })->setEnabled(m_trackersView->selectionModel()->hasSelection());
        menu.exec(m_trackersView->viewport()->mapToGlobal(pos));
    });

    m_pieces = new PiecesMap;
    addTab(m_pieces, QStringLiteral("Части"));
    addTab(buildGraphs(), QStringLiteral("Графики"));

    m_log = new QStandardItemModel(0, 2, this);
    m_log->setHorizontalHeaderLabels({QStringLiteral("Время"), QStringLiteral("Событие")});
    m_logView = makeTable(m_log, QStringLiteral("logView"), {134, 700});
    m_logView->header()->setStretchLastSection(true);
    connect(m_logView, &QTreeView::customContextMenuRequested, this, [this](const QPoint &pos) {
        QMenu menu(this);
        menu.addAction(QStringLiteral("Копировать выделенное"), this, [this] { copyRows(m_logView); })->setEnabled(m_logView->selectionModel()->hasSelection());
        menu.addAction(QStringLiteral("Копировать весь журнал"), this, [this] { copyText(logText()); });
        menu.exec(m_logView->viewport()->mapToGlobal(pos));
    });
    addTab(m_logView, QStringLiteral("Журнал"));
    setTabIcons(true);
    setCurrentIndex(Info);

    connect(this, &QTabWidget::currentChanged, this, &DetailsPanel::updateWatch);
    setTask({});
}

QTreeView *DetailsPanel::makeTable(QAbstractItemModel *model, const QString &name, const QVector<int> &widths)
{
    auto *v = new QTreeView;
    v->setObjectName(name);
    v->setModel(model);
    v->setRootIsDecorated(false);
    v->setItemsExpandable(false);
    v->setUniformRowHeights(true);
    v->setSelectionMode(QAbstractItemView::ExtendedSelection);
    v->setEditTriggers(QAbstractItemView::NoEditTriggers);
    v->setFrameShape(QFrame::NoFrame);
    v->setSortingEnabled(qobject_cast<QSortFilterProxyModel *>(model) != nullptr);
    v->setItemDelegate(new FractionDelegate(v));
    v->setContextMenuPolicy(Qt::CustomContextMenu);
    v->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    v->header()->setHighlightSections(false);
    v->header()->setStretchLastSection(false);
    v->header()->setSectionsMovable(true);
    for (int i = 0; i < widths.size(); ++i)
        v->header()->resizeSection(i, px(widths[i]));
    auto *copy = new QShortcut(QKeySequence(QKeySequence::Copy), v);
    copy->setContext(Qt::WidgetShortcut);
    connect(copy, &QShortcut::activated, this, [v] { copyRows(v); });
    return v;
}

void DetailsPanel::copyRows(QTreeView *view)
{
    QModelIndexList rows = view->selectionModel()->selectedRows();
    std::sort(rows.begin(), rows.end(), [](const QModelIndex &a, const QModelIndex &b) { return a.row() < b.row(); });
    QStringList lines;
    for (const QModelIndex &r : std::as_const(rows)) {
        QStringList cells;
        for (int c = 0; c < view->model()->columnCount(); ++c)
            cells << r.siblingAtColumn(c).data().toString();
        lines << cells.join(QLatin1Char('\t'));
    }
    if (!lines.isEmpty())
        copyText(lines.join(QLatin1Char('\n')));
}

void DetailsPanel::setTabIcons(bool on)
{
    static const Glyph glyphs[] = {Glyph::Folder, Glyph::Info, Glyph::Peers, Glyph::Tracker, Glyph::Pieces, Glyph::Graph, Glyph::Log};
    for (int i = 0; i < count(); ++i)
        setTabIcon(i, on ? ui::tabIcon(glyphs[i]) : QIcon());
}

int DetailsPanel::comfortableHeight() const { return m_info->fullHeight() + tabBar()->sizeHint().height() + px(8); }

QWidget *DetailsPanel::buildGraphs()
{
    auto *page = new QWidget;
    auto *l = new QVBoxLayout(page);
    l->setContentsMargins(0, px(2), 0, 0);
    l->setSpacing(px(3));
    auto *bar = new QHBoxLayout;
    bar->setContentsMargins(px(5), 0, px(5), 0);
    bar->setSpacing(px(6));
    m_graphKind = new QComboBox;
    m_graphKind->setObjectName(QStringLiteral("graphKind"));
    m_graphKind->addItems({QStringLiteral("Отдача и загрузка: торрент"), QStringLiteral("Отдача и загрузка: вся программа")});
    m_graphStep = new QComboBox;
    m_graphStep->setObjectName(QStringLiteral("graphStep"));
    m_graphStep->setMinimumWidth(px(90));
    for (int s : {1, 2, 5, 15})
        m_graphStep->addItem(fmt::duration(s), s);
    m_graphStep->setToolTip(QStringLiteral("Одна точка графика — средняя скорость за это время"));
    auto *kind = new QLabel(QStringLiteral("График:")), *step = new QLabel(QStringLiteral("Обновление:"));
    kind->setBuddy(m_graphKind);
    step->setBuddy(m_graphStep);
    bar->addWidget(kind);
    bar->addWidget(m_graphKind);
    bar->addSpacing(px(4));
    bar->addWidget(step);
    bar->addWidget(m_graphStep);
    bar->addStretch(1);
    l->addLayout(bar);
    m_graph = new SpeedGraph(m_history);
    l->addWidget(m_graph, 1);
    connect(m_graphStep, &QComboBox::currentIndexChanged, this, [this] { m_graph->setStep(m_graphStep->currentData().toInt()); });
    connect(m_graphKind, &QComboBox::currentIndexChanged, this, &DetailsPanel::retargetGraph);
    return page;
}

void DetailsPanel::retargetGraph()
{
    m_graph->setSource(m_graphKind->currentIndex() == 1 ? QString() : (m_id.isEmpty() ? QStringLiteral("-") : m_id));
}

void DetailsPanel::setTask(const QString &id)
{
    if (id == m_id && !id.isEmpty())
        return;
    m_id = id;
    m_metaFor.clear();
    m_filesEditedAt = 0;
    m_files->setMeta(nullptr, {});
    m_peers->setRows({});
    m_trackers->setRows({});
    m_pieces->clear();
    m_info->showPieces({}, {}, 0);
    m_log->removeRows(0, m_log->rowCount());
    retargetGraph();
    refresh();
    updateWatch();
    if (!id.isEmpty())
        m_engine->post([id](Engine &e) { e.requestLog(id); });
}

void DetailsPanel::updateWatch()
{
    unsigned need = 0;
    if (isVisible()) {
        switch (currentIndex()) {
        case Files: need = PartFiles | PartPieces; break;
        case Info: need = PartPieces; break; // полосы «Загружено» и «Доступно»
        case Peers: need = PartPeers; break;
        case Trackers: need = PartTrackers; break;
        case Pieces: need = PartPieces; break;
        default: break;
        }
    }
    m_engine->post([id = m_id, need](Engine &e) { e.watch(id, need); });
}

void DetailsPanel::showEvent(QShowEvent *e)
{
    QTabWidget::showEvent(e);
    updateWatch();
}

void DetailsPanel::hideEvent(QHideEvent *e)
{
    QTabWidget::hideEvent(e);
    updateWatch();
}

void DetailsPanel::refreshGraph(int downLimit, int upLimit)
{
    if (m_graphKind->currentIndex() == 0)
        if (const TaskInfo *t = m_model->find(m_id)) {
            downLimit = t->options.downLimit;
            upLimit = t->options.upLimit;
        }
    m_graph->refresh(downLimit, upLimit);
}

void DetailsPanel::setAlternatingRows(bool on)
{
    for (QTreeView *v : {static_cast<QTreeView *>(m_files), m_peersView, m_trackersView, m_logView})
        v->setAlternatingRowColors(on);
}

void DetailsPanel::refresh()
{
    const TaskInfo *t = m_id.isEmpty() ? nullptr : m_model->find(m_id);
    m_info->showTask(t);
    if (!t)
        return;
    if (m_metaFor != t->id) {
        m_metaFor = t->id;
        m_files->setMeta(t->meta, t->priorities);
    }
    m_files->setBaseFolder(t->savePath);
    // Свежий выбор пользователя не перебиваем ответом, отправленным до него.
    if (QDateTime::currentMSecsSinceEpoch() - m_filesEditedAt > 1500)
        m_files->files()->setPrioritiesSilently(t->priorities);
}

void DetailsPanel::setDetails(const DetailsData &d)
{
    if (d.id != m_id)
        return;
    if (d.parts & PartPeers)
        m_peers->setRows(d.peers);
    if (d.parts & PartTrackers)
        m_trackers->setRows(d.trackers);
    if (d.parts & PartFiles)
        m_files->files()->setDone(d.fileDone);
    if (d.parts & PartPieces) {
        const TaskInfo *t = m_model->find(m_id);
        m_pieces->setData(d.pieces, d.availability, d.distributedCopies, t ? t->pieceLength : 0);
        m_info->showPieces(d.pieces, d.availability, d.distributedCopies);
        m_files->files()->setPieces(d.pieces);
    }
}

static QList<QStandardItem *> logRow(const LogLine &l)
{
    auto *time = new QStandardItem(QDateTime::fromMSecsSinceEpoch(l.time).toString(QStringLiteral("dd.MM.yyyy HH:mm:ss")));
    auto *text = new QStandardItem(l.text);
    time->setForeground(colors::textMuted);
    if (l.level == LogLevel::Error)
        text->setForeground(colors::error);
    else if (l.level == LogLevel::Warning)
        text->setForeground(colors::warning);
    text->setToolTip(plainTip(l.text));
    return {time, text};
}

void DetailsPanel::resetLog(const QString &id, const QVector<LogLine> &lines)
{
    if (id != m_id)
        return;
    m_log->removeRows(0, m_log->rowCount());
    for (const LogLine &l : lines)
        m_log->appendRow(logRow(l));
    m_logView->scrollToBottom();
}

void DetailsPanel::appendLog(const QString &id, const LogLine &line)
{
    if (id != m_id)
        return;
    const QScrollBar *bar = m_logView->verticalScrollBar();
    const bool atEnd = bar->value() >= bar->maximum() - 4;
    m_log->appendRow(logRow(line));
    if (m_log->rowCount() > 500)
        m_log->removeRows(0, 100);
    if (atEnd)
        m_logView->scrollToBottom();
}

QString DetailsPanel::logText() const
{
    QStringList out;
    for (int i = 0; i < m_log->rowCount(); ++i)
        out << m_log->item(i, 0)->text() + QLatin1Char('\t') + m_log->item(i, 1)->text();
    return out.join(QLatin1Char('\n'));
}

void DetailsPanel::saveState(QSettings &s) const
{
    s.setValue(QStringLiteral("details/tab"), currentIndex());
    s.setValue(QStringLiteral("details/peers"), m_peersView->header()->saveState());
    s.setValue(QStringLiteral("details/trackers"), m_trackersView->header()->saveState());
    s.setValue(QStringLiteral("details/files"), m_files->header()->saveState());
    s.setValue(QStringLiteral("details/graphStep"), m_graphStep->currentIndex());
    s.setValue(QStringLiteral("details/graphKind"), m_graphKind->currentIndex());
}

void DetailsPanel::restoreState(QSettings &s)
{
    setCurrentIndex(qBound(0, s.value(QStringLiteral("details/tab"), int(Info)).toInt(), count() - 1));
    m_peersView->header()->restoreState(s.value(QStringLiteral("details/peers")).toByteArray());
    m_trackersView->header()->restoreState(s.value(QStringLiteral("details/trackers")).toByteArray());
    m_files->header()->restoreState(s.value(QStringLiteral("details/files")).toByteArray());
    m_graphStep->setCurrentIndex(qBound(0, s.value(QStringLiteral("details/graphStep"), 1).toInt(), m_graphStep->count() - 1));
    m_graphKind->setCurrentIndex(qBound(0, s.value(QStringLiteral("details/graphKind"), 0).toInt(), 1));
}

} // namespace nord::ui
