#include "ui/MainWindow.h"

#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QProcess>
#include <QScreen>
#include <QSettings>
#include <QSplitter>
#include <QPushButton>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include "core/Antivirus.h"
#include "core/Engine.h"
#include "core/Format.h"
#include "core/Version.h"
#include "ui/CategoryPanel.h"
#include "ui/DetailsPanel.h"
#include "ui/FileTree.h"
#include "ui/Icons.h"
#include "ui/PlayerWindow.h"
#include "ui/StatusPanel.h"
#include "ui/TaskTable.h"
#include "ui/Theme.h"
#include "ui/ToolDialogs.h"
#include "ui/TorrentFetcher.h"
#include "ui/Widgets.h"

#include <windows.h>

namespace nord::ui {

enum PowerChoice { PowerNone, PowerExit, PowerSleep, PowerShutdown };

MainWindow::MainWindow(Engine *engine, const Profile &profile, const Settings &settings, QWidget *parent)
    : QMainWindow(parent), m_engine(engine), m_profile(profile), m_settings(settings), m_model(new TaskModel(this)), m_fetcher(new TorrentFetcher(this))
{
    setObjectName(QStringLiteral("mainWindow"));
    setWindowIcon(appIcon());
    setAcceptDrops(true);
    setMinimumSize(760, 440);

    buildActions();
    buildCentral();
    buildMenus();
    buildToolBar();
    buildTray();
    connectEngine();
    restoreUiState();
    applyInterfaceSettings();
    updateActions();
    updateTitle();
    m_status->setStats(m_stats, m_settings);
    updateDiskTargets();
}

MainWindow::~MainWindow() { closePlayer(); }

void MainWindow::updateTitle()
{
    QString t = QStringLiteral("NordTorrent %1").arg(QStringLiteral(NORD_VERSION));
    if (!m_profile.isDefault)
        t += QStringLiteral(" — %1").arg(QFileInfo(m_profile.dir).fileName());
    if (m_settings.speedInTitle)
        t = QStringLiteral("[П: %1 О: %2] ").arg(fmt::rateOrZero(m_stats.downRate), fmt::rateOrZero(m_stats.upRate)) + t;
    if (windowTitle() != t)
        setWindowTitle(t);
}

// ---------------------------------------------------------------- Построение окна

void MainWindow::buildMenus()
{
    const auto add = [this](QMenu *m, std::initializer_list<const char *> names) {
        for (const char *n : names)
            *n ? m->addAction(action(n)) : void(m->addSeparator());
    };
    // Порядок, названия и клавиши — как в µTorrent.
    add(menuBar()->addMenu(QStringLiteral("&Файл")), {"actAddFile", "actAddFileTo", "actAddMagnet", "", "actCreate", "", "actExit"});

    QMenu *options = menuBar()->addMenu(QStringLiteral("&Настройки"));
    add(options, {"actSettings", "actSetup", "", "actViewToolbar", "actViewDetails", "actViewStatus", "actViewSidebar", "actCompactToolbar", "actCompactSidebar", "",
                  "actTabIcons", ""});
    QMenu *power = options->addMenu(QStringLiteral("Завершение работы Windows"));
    power->setObjectName(QStringLiteral("powerMenu"));
    m_power = new QActionGroup(this);
    const std::pair<int, QString> choices[] = {{PowerNone, QStringLiteral("Отключено")},
                                               {PowerExit, QStringLiteral("Выйти из программы, когда загрузки завершатся")},
                                               {PowerSleep, QStringLiteral("Перейти в спящий режим, когда загрузки завершатся")},
                                               {PowerShutdown, QStringLiteral("Выключить компьютер, когда загрузки завершатся")}};
    for (const auto &[what, title] : choices) {
        QAction *a = power->addAction(title);
        a->setObjectName(QStringLiteral("actPower%1").arg(what));
        a->setCheckable(true);
        a->setChecked(what == PowerNone);
        a->setData(what);
        m_power->addAction(a);
        m_actions.insert(a->objectName(), a);
        if (what == PowerNone)
            power->addSeparator();
    }
    connect(m_power, &QActionGroup::triggered, this, [this] {
        m_sawDownloads = false;
        watchDownloads();
    });

    add(menuBar()->addMenu(QStringLiteral("&Справка")), {"actHelp", "actFaq", "", "actStats", "", "actAbout"});
}

void MainWindow::buildToolBar()
{
    m_toolbar = new QToolBar(QStringLiteral("Панель инструментов"), this);
    m_toolbar->setObjectName(QStringLiteral("mainToolBar"));
    m_toolbar->setMovable(false);
    m_toolbar->setFloatable(false);
    m_toolbar->setContextMenuPolicy(Qt::PreventContextMenu);
    m_toolbar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    for (const char *n : {"actAddFile", "actAddMagnet", "", "actCreate", "", "actRemove", "", "actStart", "actPause", "actStop", "", "actUp", "actDown", "", "actWatch"})
        *n ? m_toolbar->addAction(action(n)) : void(m_toolbar->addSeparator());
    auto *space = new QWidget;
    space->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_toolbar->addWidget(space);

    // Поле поиска с зелёной кнопкой.
    auto *frame = new QFrame;
    frame->setObjectName(QStringLiteral("searchFrame"));
    frame->setStyleSheet(QStringLiteral("#searchFrame { background: white; border: 1px solid %1; }").arg(colors::brand.name()));
    auto *fl = new QHBoxLayout(frame);
    fl->setContentsMargins(px(4), 0, 0, 0);
    fl->setSpacing(0);
    m_search = new QLineEdit;
    m_search->setObjectName(QStringLiteral("searchEdit"));
    m_search->setFrame(false);
    m_search->setPlaceholderText(QStringLiteral("Поиск по моим задачам"));
    m_search->setToolTip(QStringLiteral("Поиск по моим задачам (Ctrl+F)"));
    m_search->setClearButtonEnabled(true);
    m_search->setFixedWidth(px(170));
    m_search->setFixedHeight(fontMetrics().height() + px(5));
    auto *go = new QToolButton;
    go->setObjectName(QStringLiteral("searchButton"));
    go->setIcon(icon(Glyph::Search, Qt::white));
    go->setIconSize(QSize(px(12), px(12)));
    go->setStyleSheet(QStringLiteral("QToolButton { background: %1; border: none; padding: 0 %2px; } QToolButton:hover { background: %3; }")
                          .arg(colors::brand.name()).arg(px(6)).arg(colors::brand.darker(112).name()));
    go->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    frame->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed); // иначе панель растягивает поле на всю ширину
    go->setToolTip(QStringLiteral("Поиск по моим задачам (Ctrl+F)"));
    go->setFocusPolicy(Qt::NoFocus);
    connect(go, &QToolButton::clicked, this, [this] {
        m_search->setFocus();
        m_search->selectAll();
    });
    fl->addWidget(m_search);
    fl->addWidget(go);
    connect(m_search, &QLineEdit::textChanged, this, [this](const QString &t) { m_table->filter()->setSearch(t); });
    auto *leave = new QAction(m_search);
    leave->setShortcut(Qt::Key_Escape);
    leave->setShortcutContext(Qt::WidgetShortcut);
    connect(leave, &QAction::triggered, this, [this] {
        m_search->clear();
        m_table->setFocus();
    });
    m_search->addAction(leave);
    m_toolbar->addWidget(frame);
    auto *gap = new QWidget;
    gap->setFixedWidth(px(4));
    m_toolbar->addWidget(gap);
    m_toolbar->addAction(action("actSettings"));
    addToolBar(Qt::TopToolBarArea, m_toolbar);
}

void MainWindow::applyCompactToolBar(bool on) { m_toolbar->setIconSize(QSize(px(on ? 16 : 26), px(on ? 16 : 26))); }

void MainWindow::buildCentral()
{
    auto *central = new QWidget;
    auto *l = new QVBoxLayout(central);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(0);
    m_info = new InfoBar;
    l->addWidget(m_info);

    m_table = new TaskTable(m_model);
    m_categories = new CategoryPanel(m_model);
    m_details = new DetailsPanel(m_engine, m_model, &m_history);

    m_down = new QSplitter(Qt::Vertical);
    m_down->setObjectName(QStringLiteral("splitDown"));
    m_down->addWidget(m_table);
    m_down->addWidget(m_details);
    m_down->setStretchFactor(0, 1);
    m_down->setStretchFactor(1, 0);
    m_down->setCollapsible(0, false);
    m_down->setCollapsible(1, false);
    m_across = new QSplitter(Qt::Horizontal);
    m_across->setObjectName(QStringLiteral("splitAcross"));
    m_across->addWidget(m_categories);
    m_across->addWidget(m_down);
    m_across->setStretchFactor(0, 0);
    m_across->setStretchFactor(1, 1);
    m_across->setCollapsible(0, false);
    m_across->setCollapsible(1, false);
    m_categories->setMinimumWidth(px(110));
    m_table->setMinimumHeight(90);
    m_details->setMinimumHeight(110);
    l->addWidget(m_across, 1);

    m_status = new StatusPanel;
    l->addWidget(m_status);
    setCentralWidget(central);

    connect(m_categories, &CategoryPanel::categoryChosen, this, [this](Category c, const QString &label) { m_table->filter()->setCategory(c, label); });
    connect(m_table, &TaskTable::selectionMoved, this, [this] {
        const QString id = m_table->currentId();
        if (!id.isEmpty())
            m_lastTask = id;
        m_details->setTask(id);
        updateActions();
        updateDiskTargets();
    });
    connect(m_table, &TaskTable::menuRequested, this, &MainWindow::showTaskMenu);
    connect(m_table, &TaskTable::watchRequested, this, [this](const QString &id) { watch(id); });
    connect(m_table, &TaskTable::toggleRequested, this, [this] { // пробел: запустить или приостановить
        if (const TaskInfo *t = m_model->find(m_table->currentId()))
            action(t->isRunnable() ? "actPause" : "actStart")->trigger();
    });
    connect(m_table, &QTreeView::activated, this, &MainWindow::doubleClicked);
    connect(m_details, &DetailsPanel::editTrackersRequested, this, &MainWindow::openProperties);
    connect(m_details, &DetailsPanel::relocateRequested, this, &MainWindow::chooseFolder);
    connect(m_details, &DetailsPanel::openFileRequested, this, [this](const QString &path) {
        if (const TaskInfo *t = m_model->find(m_table->currentId()))
            openFile(*t, path, m_settings.player, this);
    });
    connect(m_details, &DetailsPanel::watchRequested, this, &MainWindow::watch);
    connect(m_details, &DetailsPanel::hideRequested, this, [this] { action("actViewDetails")->setChecked(false); });
    connect(m_status, &StatusPanel::downLimitChosen, this, [this](int v) { setGlobalLimit(true, v); });
    connect(m_status, &StatusPanel::upLimitChosen, this, [this](int v) { setGlobalLimit(false, v); });
    connect(m_status, &StatusPanel::speedSettingsRequested, this, [this] { openSettings(4); });

    connect(m_fetcher, &TorrentFetcher::fetched, this, [this](const QByteArray &torrent, const QString &name) { openTorrentData(torrent, name); });
    connect(m_fetcher, &TorrentFetcher::redirectedToMagnet, this, &MainWindow::openMagnet);
    connect(m_fetcher, &TorrentFetcher::failed, this, [this](const QString &host, const QString &why) {
        m_info->post(QStringLiteral("Не удалось скачать файл .torrent с %1: %2.").arg(host, why), true);
    });
}

void MainWindow::buildTray()
{
    m_tray = new QSystemTrayIcon(appIcon(), this);
    auto *menu = new QMenu(this);
    QAction *show = menu->addAction(QStringLiteral("Показать NordTorrent"), this, &MainWindow::bringToFront);
    menu->setDefaultAction(show);
    menu->addSeparator();
    for (const char *n : {"actPauseAll", "actResumeAll"})
        menu->addAction(action(n));
    menu->addSeparator();
    menu->addAction(action("actExit"));
    m_tray->setContextMenu(menu);
    connect(m_tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason r) {
        if (r != QSystemTrayIcon::Trigger)
            return;
        if (isVisible() && !isMinimized() && isActiveWindow() && m_settings.minimizeToTray)
            hide();
        else
            bringToFront();
    });
    connect(m_tray, &QSystemTrayIcon::messageClicked, this, [this] {
        bringToFront();
        if (!m_model->find(m_trayTask))
            return;
        m_search->clear();
        m_categories->choose(Category::All); // иначе торрент мог бы оказаться скрыт
        m_table->selectIds({m_trayTask});
    });
}

// task — торрент, который выделится, если щёлкнуть уведомление.
void MainWindow::notify(const QString &task, const QString &title, const QString &text, int ms, bool warning)
{
    if (!m_tray->isVisible())
        return;
    m_trayTask = task;
    if (testNotices)
        *testNotices << title;
    else if (warning)
        m_tray->showMessage(title, text, QSystemTrayIcon::Warning, ms);
    else
        m_tray->showMessage(title, text, appIcon(), ms);
}

// Применяет всё, что настраивается в разделе «Интерфейс».
void MainWindow::applyInterfaceSettings()
{
    m_table->setAlternatingRowColors(m_settings.alternateRows);
    m_details->setAlternatingRows(m_settings.alternateRows);
    m_categories->setFixedLabels(m_settings.labelsFixed);
    const bool tray = m_settings.trayAlways || m_settings.closeToTray || m_settings.minimizeToTray || m_settings.startMinimized;
    m_tray->setVisible(tray && (testTray || QSystemTrayIcon::isSystemTrayAvailable()));
    updateTitle();
    watchDownloads();
}

// ---------------------------------------------------------------- Связь с движком

void MainWindow::connectEngine()
{
    connect(m_engine, &Engine::started, this, [this](const QStringList &problems) {
        for (const QString &p : problems)
            m_info->post(p, true);
        // Сведения о торренте видны сразу: выбираем тот, что был выбран в прошлый раз.
        if (m_table->currentId().isEmpty() && m_model->rowCount() > 0) {
            const bool known = m_model->find(m_lastTask) != nullptr;
            m_table->selectIds({known ? m_lastTask : m_table->model()->index(0, 0).data(TaskModel::IdRole).toString()});
        }
        QTimer::singleShot(1500, this, [this] {
            checkAssociation();
            offerVpn();
        });
    });
    connect(m_engine, &Engine::tasksAdded, this, [this](const QVector<TaskInfo> &t) {
        m_model->add(t);
        updateActions();
        watchDownloads();
    });
    connect(m_engine, &Engine::tasksUpdated, this, [this](const QVector<TaskInfo> &t) {
        m_model->update(t);
        m_details->refresh();
        updateActions();
        watchDownloads();
    });
    connect(m_engine, &Engine::tasksRemoved, this, [this](const QStringList &ids) {
        for (const QString &id : ids)
            m_history.remove(id);
        m_model->remove(ids);
        m_details->setTask(m_table->currentId());
        updateActions();
        watchDownloads();
    });
    connect(m_engine, &Engine::statsUpdated, this, [this](const SessionStats &s) {
        m_stats = s;
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        m_history.add(QString(), int(s.downRate), int(s.upRate), now);
        for (const TaskInfo &t : m_model->all())
            m_history.add(t.id, t.downRate, t.upRate, now);
        m_status->setStats(s, m_settings);
        m_details->refreshGraph(s.downLimit, s.upLimit);
        updateTitle();
        m_tray->setToolTip(QStringLiteral("NordTorrent %1\nПриём: %2\nОтдача: %3").arg(QStringLiteral(NORD_VERSION), fmt::rateOrZero(s.downRate), fmt::rateOrZero(s.upRate)));
    });
    connect(m_engine, &Engine::detailsUpdated, m_details, &DetailsPanel::setDetails);
    connect(m_engine, &Engine::logReset, m_details, &DetailsPanel::resetLog);
    connect(m_engine, &Engine::logAppended, m_details, &DetailsPanel::appendLog);
    connect(m_engine, &Engine::disksProbed, this, [this](const QHash<QString, DiskInfo> &d) {
        m_disks = d;
        updateDiskTargets();
    });
    connect(m_engine, &Engine::notice, this, [this](const QString &t) { m_status->flash(t); });
    connect(m_engine, &Engine::addFinished, this, [this](quint64 token, const QString &id, const QString &error, bool duplicate) {
        if (token != m_silentToken) // прочие добавления ведёт своё окно
            return;
        if (duplicate)
            offerExisting(id);
        else if (!error.isEmpty())
            m_info->post(QStringLiteral("Не удалось добавить торрент: %1").arg(error), true);
        else
            m_table->selectIds({id});
    });
    connect(m_engine, &Engine::taskCompleted, this, [this](const QString &id, const QString &name, const QString &) {
        m_status->flash(QStringLiteral("Загрузка завершена: %1").arg(name));
        if (m_settings.notifyOnComplete)
            notify(id, QStringLiteral("Загрузка завершена"), name, 6000);
    });
    connect(m_engine, &Engine::taskFailed, this, [this](const QString &id, const QString &name, const QString &text) {
        if (const TaskInfo *t = m_model->find(id); t && t->state == TaskState::Moving && std::exchange(m_exitWhenMoved, false))
            bringToFront(); // не удался перенос, которого мы ждали; закрываться молча нельзя
        m_status->flash(QStringLiteral("%1: %2").arg(name, text));
        m_info->post(QStringLiteral("«%1». %2").arg(name.left(80), text), true,
                     {{QStringLiteral("Показать"), [this, id] {
                           m_categories->choose(Category::All);
                           m_table->selectIds({id});
                       }}});
    });
    connect(m_engine, &Engine::threatFound, this, [this](const QString &id, const QString &name, const QString &text) {
        const auto select = [this, id] {
            m_categories->choose(Category::All);
            m_table->selectIds({id});
        };
        m_info->post(QStringLiteral("Антивирус нашёл угрозу в «%1»: %2. Раздача остановлена, файлы не открывайте.").arg(name.left(80), text), true,
                     {{QStringLiteral("Удалить вместе с файлами…"), [this, select] {
                           select();
                           removeSelectedWithData();
                       }},
                      {QStringLiteral("Показать"), select},
                      {QStringLiteral("Безопасность Windows"), [] { antivirus::openSecurityCenter(); }}});
        notify(id, QStringLiteral("Антивирус нашёл угрозу"), name, 15000, true);
    });
    connect(m_engine, &Engine::deletePlanReady, this, [this](quint64 token, const DeletePlan &plan) {
        if (token == m_deleteToken && !plan.items.isEmpty())
            confirmDelete(plan);
    });
    connect(m_engine, &Engine::deleteFinished, this, [this](const DeleteReport &r) {
        if (r.deleted > 0)
            m_status->flash(QStringLiteral("%1: %2 (%3)").arg(r.toTrash ? QStringLiteral("Перемещено в корзину") : QStringLiteral("Удалено"),
                                                              fmt::plural(r.deleted, "файл", "файла", "файлов"), fmt::bytes(r.bytes)));
        if (!r.failed.isEmpty())
            m_info->post(QStringLiteral("Не удалось удалить %1. Первый: %2").arg(fmt::plural(r.failed.size(), "файл", "файла", "файлов"), r.failed.first()), true);
    });
    connect(m_engine, &Engine::streamOpened, this, [this](quint64 token, const StreamInfo &info, const QString &error) {
        if (token != m_externalToken || !token)
            return;
        m_externalToken = 0;
        if (!error.isEmpty())
            m_info->post(error, true);
        else if (!QProcess::startDetached(m_settings.player, {info.url}))
            m_info->post(QStringLiteral("Не удалось запустить %1.").arg(QFileInfo(m_settings.player).fileName()), true);
        else
            m_status->flash(QStringLiteral("«%1» открывается в программе %2").arg(info.name, QFileInfo(m_settings.player).completeBaseName()));
    });
    connect(m_engine, &Engine::magnetsReady, this, [this](quint64 token, const QStringList &uris, const QStringList &priv) {
        if (token == m_magnetToken)
            putMagnets(uris, priv);
    });
}

// ---------------------------------------------------------------- Сон и завершение работы

void MainWindow::watchDownloads()
{
    bool working = false, pending = false;
    for (const TaskInfo &t : m_model->all()) {
        working |= t.state == TaskState::Downloading || t.state == TaskState::Checking || t.state == TaskState::Moving || t.scan.state == ScanInfo::Running;
        // Ошибка (нет места, недоступна папка) — тоже незаконченная загрузка: выключать рано.
        pending |= !t.complete && t.mode == RunMode::Running;
    }
    if (m_exitWhenMoved && std::none_of(m_model->all().begin(), m_model->all().end(), [](const TaskInfo &t) { return t.state == TaskState::Moving; })) {
        m_exitWhenMoved = false;
        m_exiting = true;
        emit exitRequested();
        return;
    }
    const bool awake = working && m_settings.preventSleep;
    if (awake != m_awake) {
        m_awake = awake;
        shell::keepAwake(awake);
    }

    const int what = m_power && m_power->checkedAction() ? m_power->checkedAction()->data().toInt() : PowerNone;
    if (what == PowerNone)
        return;
    if (pending || working) {
        m_sawDownloads = true;
        return;
    }
    if (!m_sawDownloads)
        return; // ждём хотя бы одной загрузки
    m_sawDownloads = false;
    action("actPower0")->setChecked(true); // действует один раз
    const QString text = what == PowerExit    ? QStringLiteral("NordTorrent завершит работу")
                         : what == PowerSleep ? QStringLiteral("Компьютер перейдёт в спящий режим")
                                              : QStringLiteral("Компьютер выключится");
    auto *d = new CountdownDialog(text, 60, this);
    connect(d, &CountdownDialog::elapsed, this, [this, what] { finishPower(what); });
    d->open(); // даже если открыто другое окно, например настройки: отменить нужно успеть
    d->raise();
    d->activateWindow();
}

void MainWindow::finishPower(int what)
{
    if (std::any_of(m_model->all().begin(), m_model->all().end(), [](const TaskInfo &t) { return t.state == TaskState::Moving || t.scan.state == ScanInfo::Running; })) {
        action(QByteArray("actPower" + QByteArray::number(what)).constData())->setChecked(true);
        m_sawDownloads = true; // файлы ещё проверяются или переносятся: отсчёт начнётся заново, когда всё закончится
        return;
    }
    if (what == PowerExit) {
        m_exiting = true;
        emit exitRequested();
        return;
    }
    m_engine->post([](Engine &e) { e.saveNow(); }); // на случай, если компьютер не проснётся
    QTimer::singleShot(1500, this, [this, what] {
        QString error;
        if (!powerHandler(what == PowerSleep ? shell::PowerAction::Sleep : shell::PowerAction::Shutdown, &error))
            m_info->post(QStringLiteral("Windows не выполнила команду (код %1).").arg(error), true);
    });
}

// ---------------------------------------------------------------- Окно

void MainWindow::defaultLayout()
{
    const int side = m_categories->isCompact() ? m_categories->width() : px(190);
    m_across->setSizes({side, qMax(400, width() - side)});
    // Около четверти высоты, но при возможности — столько, чтобы «Информация» была видна целиком.
    const int h = m_down->height() > 100 ? m_down->height() : height();
    const int details = qBound(h * 26 / 100, m_details->comfortableHeight(), h * (h < 650 ? 44 : 55) / 100);
    m_down->setSizes({h - details, details});
}

void MainWindow::restoreUiState()
{
    QSettings s(m_profile.uiStateFile(), QSettings::IniFormat);
    const QByteArray geometry = s.value(QStringLiteral("window/geometry")).toByteArray();
    if (geometry.isEmpty() || !restoreGeometry(geometry)) {
        const QRect area = screen()->availableGeometry();
        resize(qMin(px(1180), area.width() * 9 / 10), qMin(px(780), area.height() * 9 / 10));
        move(area.center() - rect().center());
    }
    m_sideWidth = s.value(QStringLiteral("window/side")).toInt();
    m_layoutReady = m_across->restoreState(s.value(QStringLiteral("window/across")).toByteArray())
                    && m_down->restoreState(s.value(QStringLiteral("window/down")).toByteArray());
    m_table->restoreState(s);
    m_details->restoreState(s);
    const std::pair<const char *, bool> views[] = {{"actViewToolbar", true}, {"actViewSidebar", true}, {"actViewDetails", true}, {"actViewStatus", true},
                                                   {"actCompactToolbar", true}, {"actCompactSidebar", false}, {"actTabIcons", true}};
    for (const auto &[name, def] : views)
        action(name)->setChecked(s.value(QStringLiteral("view/%1").arg(QLatin1String(name)), def).toBool());
    applyCompactToolBar(action("actCompactToolbar")->isChecked());
    m_recentFolders = s.value(QStringLiteral("recentFolders")).toStringList();
    m_trayHintShown = s.value(QStringLiteral("trayHintShown")).toBool();
    m_lastTask = s.value(QStringLiteral("lastTask")).toString();
}

void MainWindow::saveUiState()
{
    QSettings s(m_profile.uiStateFile(), QSettings::IniFormat);
    s.setValue(QStringLiteral("window/geometry"), saveGeometry());
    if (m_layoutReady) {
        s.setValue(QStringLiteral("window/across"), m_across->saveState());
        s.setValue(QStringLiteral("window/down"), m_down->saveState());
    }
    s.setValue(QStringLiteral("window/side"), m_sideWidth);
    m_table->saveState(s);
    m_details->saveState(s);
    for (const char *n : {"actViewToolbar", "actViewSidebar", "actViewDetails", "actViewStatus", "actCompactToolbar", "actCompactSidebar", "actTabIcons"})
        s.setValue(QStringLiteral("view/%1").arg(QLatin1String(n)), action(n)->isChecked());
    s.setValue(QStringLiteral("recentFolders"), m_recentFolders);
    s.setValue(QStringLiteral("trayHintShown"), m_trayHintShown);
    s.setValue(QStringLiteral("lastTask"), m_lastTask);
    s.sync();
    m_settings.save(m_profile.settingsFile());
}

void MainWindow::showEvent(QShowEvent *e)
{
    QMainWindow::showEvent(e);
    if (!m_layoutReady) {
        m_layoutReady = true;
        QTimer::singleShot(0, this, &MainWindow::defaultLayout); // когда окно получит настоящий размер
    }
}

void MainWindow::showAtStart(bool minimized)
{
    if (minimized && m_tray->isVisible()) { // останется возле часов
        winId(); // без созданного окна Windows не предупредит нас о завершении работы
        return;
    }
    minimized ? showMinimized() : show();
}

void MainWindow::bringToFront()
{
    if (isMinimized())
        setWindowState(windowState() & ~Qt::WindowMinimized);
    show();
    raise();
    activateWindow();
}

void MainWindow::confirmAndExit()
{
    QStringList moving;
    for (const TaskInfo &t : m_model->all())
        if (t.state == TaskState::Moving)
            moving << t.name;
    if (!moving.isEmpty()) {
        QMessageBox box(QMessageBox::Question, QStringLiteral("Выход из NordTorrent"),
                        QStringLiteral("Файлы ещё переносятся в другую папку: «%1»%2.\n\nЗакрыть программу, когда перенос закончится?")
                            .arg(moving.first().left(80), moving.size() > 1 ? QStringLiteral(" и ещё %1").arg(moving.size() - 1) : QString()),
                        QMessageBox::NoButton, this);
        box.setObjectName(QStringLiteral("movingBox"));
        box.setTextFormat(Qt::PlainText);
        QPushButton *later = box.addButton(QStringLiteral("Закрыть после переноса"), QMessageBox::AcceptRole);
        later->setObjectName(QStringLiteral("movingLater"));
        box.addButton(QStringLiteral("Не закрывать"), QMessageBox::RejectRole);
        box.setDefaultButton(later);
        m_exitWhenMoved = false; // спрашиваем заново
        box.exec();
        m_exitWhenMoved = box.clickedButton() == later;
        if (!m_exitWhenMoved)
            return;
        m_info->post(QStringLiteral("Программа закроется сама, когда закончится перенос файлов."), false,
                     {{QStringLiteral("Не закрывать"), [this] { m_exitWhenMoved = false; }}});
        m_tray->isVisible() ? hide() : showMinimized();
        watchDownloads(); // перенос мог закончиться, пока мы спрашивали
        return;
    }
    if (m_settings.confirmExit) {
        int active = 0;
        for (const TaskInfo &t : m_model->all())
            active += t.mode == RunMode::Running;
        const QString text = active > 0 ? QStringLiteral("Сейчас работает %1. Завершить программу?").arg(fmt::plural(active, "торрент", "торрента", "торрентов"))
                                        : QStringLiteral("Завершить программу?");
        if (QMessageBox::question(this, QStringLiteral("Выход из NordTorrent"), text) != QMessageBox::Yes)
            return;
    }
    m_exiting = true;
    emit exitRequested();
}

void MainWindow::closeEvent(QCloseEvent *e)
{
    if (m_exiting) {
        e->accept();
        return;
    }
    e->ignore();
    if (m_settings.closeToTray && m_tray->isVisible()) {
        hide();
        if (!m_trayHintShown) {
            m_trayHintShown = true;
            notify({}, QStringLiteral("NordTorrent продолжает работать"),
                   QStringLiteral("Значок программы остался возле часов. Чтобы полностью завершить её, щёлкните по значку правой кнопкой и выберите «Выход»."), 8000);
        }
        return;
    }
    confirmAndExit();
}

void MainWindow::changeEvent(QEvent *e)
{
    QMainWindow::changeEvent(e);
    if (e->type() == QEvent::WindowStateChange && isMinimized() && m_settings.minimizeToTray && m_tray->isVisible())
        QTimer::singleShot(0, this, &QWidget::hide);
}

bool MainWindow::nativeEvent(const QByteArray &type, void *message, qintptr *result)
{
    const MSG *msg = static_cast<const MSG *>(message);
    if (msg->message == WM_ENDSESSION && msg->wParam) {
        saveUiState();
        emit sessionEnding();
    }
    return QMainWindow::nativeEvent(type, message, result);
}

// ---------------------------------------------------------------- Перетаскивание

static QStringList droppedItems(const QMimeData *m)
{
    QStringList out;
    for (const QUrl &u : m->urls()) {
        if (u.isLocalFile())
            out << u.toLocalFile();
        else if (u.scheme() == QLatin1String("magnet"))
            out << u.toString(QUrl::FullyEncoded);
    }
    if (out.isEmpty() && m->hasText()) {
        for (const QString &line : m->text().split(QLatin1Char('\n')))
            if (line.trimmed().startsWith(QLatin1String("magnet:"), Qt::CaseInsensitive))
                out << line.trimmed();
    }
    return out;
}

void MainWindow::dragEnterEvent(QDragEnterEvent *e)
{
    if (!droppedItems(e->mimeData()).isEmpty())
        e->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *e)
{
    const QStringList items = droppedItems(e->mimeData());
    if (items.isEmpty())
        return;
    e->setDropAction(Qt::CopyAction);
    e->accept();
    // Отпускаем Проводник сразу, а окна открываем после.
    QTimer::singleShot(0, this, [this, items] {
        bringToFront();
        openArguments(items);
    });
}

} // namespace nord::ui
