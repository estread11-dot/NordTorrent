// Команды главного окна: меню, контекстное меню и то, что они делают.
#include "ui/MainWindow.h"

#include <QActionGroup>
#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QSplitter>
#include <QThreadPool>
#include <QTimer>
#include <QToolBar>
#include <QUrl>

#include "core/Engine.h"
#include "core/Format.h"
#include "core/Media.h"
#include "core/NetAdapters.h"
#include "core/TorrentMeta.h"
#include "ui/AddTorrentDialog.h"
#include "ui/CategoryPanel.h"
#include "ui/CreateTorrentDialog.h"
#include "ui/DetailsPanel.h"
#include "ui/FileTree.h"
#include "ui/HelpDialogs.h"
#include "ui/Icons.h"
#include "ui/PlayerWindow.h"
#include "ui/SettingsDialog.h"
#include "ui/StatusPanel.h"
#include "ui/TaskDialogs.h"
#include "ui/TaskTable.h"
#include "ui/Theme.h"
#include "ui/ToolDialogs.h"
#include "ui/TorrentFetcher.h"
#include "ui/Widgets.h"

namespace nord::ui {

QAction *MainWindow::act(const char *name, const QString &text, const QIcon &ic, const QString &key, std::function<void()> run, const QString &hint)
{
    auto *a = new QAction(ic, text, this);
    a->setObjectName(QLatin1String(name));
    if (!key.isEmpty())
        a->setShortcut(QKeySequence(key));
    QString tip = text;
    if (tip.endsWith(QStringLiteral("…")))
        tip.chop(1);
    if (!key.isEmpty())
        tip += QStringLiteral(" (%1)").arg(a->shortcut().toString(QKeySequence::NativeText));
    if (!hint.isEmpty())
        tip += QStringLiteral("\n") + hint;
    a->setToolTip(tip);
    if (run)
        connect(a, &QAction::triggered, this, std::move(run));
    a->setShortcutVisibleInContextMenu(false);
    addAction(a);
    m_actions.insert(QLatin1String(name), a);
    return a;
}

QAction *MainWindow::toggle(const char *name, const QString &text, const QString &key, bool on, std::function<void(bool)> run)
{
    QAction *a = act(name, text, {}, key, {});
    a->setCheckable(true);
    a->setChecked(on);
    connect(a, &QAction::toggled, this, std::move(run));
    return a;
}

template <class F>
void MainWindow::withSelection(F f)
{
    const QStringList ids = m_table->selectedIds();
    if (!ids.isEmpty())
        m_engine->post([ids, f](Engine &e) { f(e, ids); });
}

void MainWindow::buildActions()
{
    using G = Glyph;
    using Ids = const QStringList &;

    // Файл
    act("actAddFile", QStringLiteral("Добавить торрент…"), icon(G::AddFile), QStringLiteral("Ctrl+O"), [this] {
        addTorrentFiles(QFileDialog::getOpenFileNames(this, QStringLiteral("Выберите торрент"), m_settings.lastDir, QStringLiteral("Торрент-файлы (*.torrent);;Все файлы (*)")));
    });
    act("actAddFileTo", QStringLiteral("Добавить торрент (с запросом места сохранения)…"), {}, QStringLiteral("Ctrl+D"), [this] {
        const QStringList files = QFileDialog::getOpenFileNames(this, QStringLiteral("Выберите торрент"), m_settings.lastDir, QStringLiteral("Торрент-файлы (*.torrent);;Все файлы (*)"));
        if (files.isEmpty())
            return;
        const QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("Куда сохранить загрузку"), defaultFolder());
        if (!dir.isEmpty())
            addTorrentFiles(files, dir);
    });
    act("actAddMagnet", QStringLiteral("Добавить торрент из URL…"), icon(G::AddMagnet), QStringLiteral("Ctrl+U"), [this] {
        auto *d = new UrlDialog(this);
        connect(d, &UrlDialog::magnetEntered, this, &MainWindow::openMagnet);
        connect(d, &UrlDialog::addressEntered, this, [this](const QString &url) {
            if (!m_settings.bindAdapter.isEmpty() && m_stats.adapterAddresses.isEmpty()) {
                m_info->post(m_stats.hold + QStringLiteral(" Файл .torrent не скачан, чтобы не выдать ваш настоящий адрес."), true);
                return;
            }
            m_status->flash(QStringLiteral("Скачиваем файл .torrent с %1…").arg(QUrl(url).host()));
            m_fetcher->fetch(QUrl(url), m_settings, !m_settings.bindAdapter.isEmpty() ? m_stats.adapterAddresses
                                                    : m_settings.bindAddress.isEmpty() ? QStringList() : QStringList{m_settings.bindAddress});
        });
        d->open();
    }, QStringLiteral("Magnet-ссылка или адрес файла .torrent"));
    act("actCreate", QStringLiteral("Создать новый торрент…"), icon(G::Create), QStringLiteral("Ctrl+N"), [this] { createTorrent(); }, QStringLiteral("Раздать свой файл или папку"));
    act("actExit", QStringLiteral("Выход"), {}, {}, [this] { confirmAndExit(); }, QStringLiteral("Сохранить состояние и полностью завершить программу"));

    // Торрент
    act("actStart", QStringLiteral("Пуск"), icon(G::Start), QStringLiteral("F9"), [this] {
        if (confirmThreats())
            withSelection([](Engine &e, Ids ids) { e.startTasks(ids, false); });
    });
    act("actForce", QStringLiteral("Принудительно"), {}, QStringLiteral("Ctrl+Shift+F9"), [this] {
        if (confirmThreats())
            withSelection([](Engine &e, Ids ids) { e.startTasks(ids, true); });
    }, QStringLiteral("Вне очереди и без учёта предела одновременных торрентов"));
    act("actPause", QStringLiteral("Пауза"), icon(G::Pause), QStringLiteral("Shift+F9"), [this] {
        withSelection([](Engine &e, Ids ids) { e.pauseTasks(ids); });
    }, QStringLiteral("Временно: место в очереди остаётся за торрентом"));
    act("actStop", QStringLiteral("Стоп"), icon(G::Stop), QStringLiteral("Ctrl+F9"), [this] {
        withSelection([](Engine &e, Ids ids) { e.stopTasks(ids); });
    }, QStringLiteral("Место в очереди займёт следующий торрент"));
    const auto queue = [this](const char *name, const QString &text, const QIcon &ic, const QString &key, Engine::QueueMove move) {
        act(name, text, ic, key, [this, move] { withSelection([move](Engine &e, Ids ids) { e.moveInQueue(ids, move); }); });
    };
    queue("actUp", QStringLiteral("Вверх в очереди"), icon(G::Up), QStringLiteral("Ctrl+Up"), Engine::QueueMove::Up);
    queue("actDown", QStringLiteral("Вниз в очереди"), icon(G::Down), QStringLiteral("Ctrl+Down"), Engine::QueueMove::Down);
    queue("actTop", QStringLiteral("В начало очереди"), {}, QStringLiteral("Ctrl+Shift+Up"), Engine::QueueMove::Top);
    queue("actBottom", QStringLiteral("В конец очереди"), {}, QStringLiteral("Ctrl+Shift+Down"), Engine::QueueMove::Bottom);

    act("actRecheck", QStringLiteral("Пересчитать хеш"), {}, QStringLiteral("Ctrl+R"), [this] {
        withSelection([](Engine &e, Ids ids) { e.recheck(ids); });
    }, QStringLiteral("Сверить файлы на диске с хешами торрента"));
    act("actScan", QStringLiteral("Проверить антивирусом"), icon(G::Shield), {}, [this] {
        withSelection([](Engine &e, Ids ids) { e.scan(ids); });
        m_status->flash(QStringLiteral("Файлы проверяет антивирус, результат появится на вкладке «Информация»"));
    }, QStringLiteral("Готовые файлы проверит антивирус, который уже есть в Windows"));
    act("actReannounce", QStringLiteral("Обновить трекер"), {}, QStringLiteral("Ctrl+T"), [this] {
        withSelection([](Engine &e, Ids ids) { e.reannounce(ids); });
    });
    act("actSetFolder", QStringLiteral("Указать папку загрузки…"), {}, {}, [this] { chooseFolder(); }, QStringLiteral("Файлы не переносятся, а проверяются на новом месте"));
    act("actMove", QStringLiteral("Перенести данные…"), {}, {}, [this] { moveData(); });
    act("actWatch", QStringLiteral("Смотреть"), icon(G::Film), QStringLiteral("Ctrl+Return"), [this] { watch(m_table->currentId()); },
        QStringLiteral("Видео и музыку можно включить, не дожидаясь конца загрузки"));
    act("actOpen", QStringLiteral("Открыть"), {}, {}, [this] { openContent(); });
    act("actOpenUrl", QStringLiteral("Открыть URL в браузере"), {}, {}, [this] { openPage(); }, QStringLiteral("Страница раздачи, указанная в описании торрента"));
    act("actOpenFolder", QStringLiteral("Открыть папку"), {}, QStringLiteral("Ctrl+E"), [this] { openFolder(); });
    act("actCopyMagnet", QStringLiteral("Копировать Magnet URI"), {}, QStringLiteral("Ctrl+M"), [this] { copyMagnet(); });
    act("actLimits", QStringLiteral("Задать…"), {}, {}, [this] { openLimits(); }, QStringLiteral("Ограничить скорость выбранных торрентов"));
    act("actRemove", QStringLiteral("Удалить"), icon(G::Remove), QStringLiteral("Delete"), [this] { removeSelected(); },
        QStringLiteral("Торрент исчезнет из списка, загруженные файлы останутся"));
    act("actRemoveTorrent", QStringLiteral("Удалить вместе с .torrent"), {}, {}, [this] { removeSelected(true); },
        QStringLiteral("Загруженные файлы останутся, сохранённая копия .torrent попадёт в корзину"));
    act("actRemoveData", QStringLiteral("Удалить вместе с файлами…"), {}, QStringLiteral("Shift+Delete"), [this] { removeSelectedWithData(); });
    act("actProperties", QStringLiteral("Свойства"), {}, QStringLiteral("Alt+Return"), [this] { openProperties(); });
    act("actPauseAll", QStringLiteral("Приостановить все торренты"), {}, {}, [this] {
        QStringList ids;
        for (const TaskInfo &t : m_model->all())
            ids << t.id;
        m_engine->post([ids](Engine &e) { e.pauseTasks(ids); });
    });
    act("actResumeAll", QStringLiteral("Возобновить все торренты"), {}, {}, [this] {
        QStringList ids; // остановленные пользователем не трогаем
        for (const TaskInfo &t : m_model->all())
            if (t.mode == RunMode::Paused)
                ids << t.id;
        m_engine->post([ids](Engine &e) { e.startTasks(ids, false); });
    });

    // Настройки
    act("actSettings", QStringLiteral("Настройки программы"), icon(G::Settings), QStringLiteral("Ctrl+P"), [this] { openSettings(); });
    act("actSetup", QStringLiteral("Помощник настройки"), {}, QStringLiteral("Ctrl+G"), [this] {
        auto *d = new SetupDialog(m_engine, m_settings, m_stats, this);
        connect(d, &SetupDialog::applied, this, &MainWindow::applySettings);
        d->open();
    });
    toggle("actViewToolbar", QStringLiteral("Панель инструментов"), QStringLiteral("F4"), true, [this](bool on) { m_toolbar->setVisible(on); });
    toggle("actViewDetails", QStringLiteral("Подробная информация"), QStringLiteral("F5"), true, [this](bool on) { m_details->setVisible(on); });
    toggle("actViewStatus", QStringLiteral("Строка состояния"), QStringLiteral("F6"), true, [this](bool on) { m_status->setVisible(on); });
    toggle("actViewSidebar", QStringLiteral("Боковая панель"), QStringLiteral("F7"), true, [this](bool on) { m_categories->setVisible(on); });
    toggle("actCompactToolbar", QStringLiteral("Сжать панель инструментов"), QStringLiteral("F11"), true, [this](bool on) { applyCompactToolBar(on); });
    toggle("actCompactSidebar", QStringLiteral("Свернуть список категорий"), QStringLiteral("F12"), false, [this](bool on) {
        if (on)
            m_sideWidth = m_categories->width();
        m_categories->setCompact(on);
        if (!on) {
            const int side = m_sideWidth > px(60) ? m_sideWidth : px(190);
            m_across->setSizes({side, qMax(300, m_across->width() - side)});
        }
    });
    toggle("actTabIcons", QStringLiteral("Значки на вкладках"), {}, true, [this](bool on) { m_details->setTabIcons(on); });
    act("actSearch", QStringLiteral("Поиск по моим задачам"), icon(G::Search), QStringLiteral("Ctrl+F"), [this] {
        action("actViewToolbar")->setChecked(true);
        m_search->setFocus();
        m_search->selectAll();
    });

    // Справка
    act("actHelp", QStringLiteral("Как пользоваться NordTorrent"), {}, QStringLiteral("F1"), [this] { (new HelpDialog(HelpDialog::Guide, this))->show(); });
    act("actFaq", QStringLiteral("Типичные вопросы и ответы"), {}, {}, [this] { (new HelpDialog(HelpDialog::Faq, this))->show(); });
    act("actStats", QStringLiteral("Статистика"), {}, {}, [this] { (new StatsDialog(m_engine, m_stats, this))->show(); });
    act("actAbout", QStringLiteral("О программе"), {}, {}, [this] { (new AboutDialog(this))->open(); });
}

// ---------------------------------------------------------------- Меню торрента

void MainWindow::updateActions()
{
    const QStringList ids = m_table->selectedIds();
    bool start = false, pause = false, stop = false, pub = false, online = false, copies = false;
    for (const QString &id : ids) {
        const TaskInfo *t = m_model->find(id);
        if (!t)
            continue;
        start |= t->mode != RunMode::Running || t->error != ErrorKind::None || t->forced;
        pause |= t->mode == RunMode::Running;
        stop |= t->mode != RunMode::Stopped;
        pub |= !t->isPrivate;
        online |= t->online;
        copies |= !t->torrentCopy.isEmpty();
    }
    const bool any = !ids.isEmpty(), one = ids.size() == 1;
    const auto en = [this](const char *n, bool on) { action(n)->setEnabled(on); };
    en("actStart", start);
    en("actPause", pause);
    en("actStop", stop);
    en("actForce", any);
    en("actRecheck", any);
    en("actScan", any);
    en("actReannounce", online);
    en("actCopyMagnet", pub);
    en("actRemoveTorrent", copies);
    for (const char *n : {"actUp", "actDown", "actTop", "actBottom", "actRemove", "actRemoveData", "actLimits"})
        en(n, any);
    for (const char *n : {"actSetFolder", "actMove", "actOpenFolder", "actProperties"})
        en(n, one);
    const TaskInfo *t = one ? m_model->find(ids.first()) : nullptr;
    en("actOpen", t && t->complete && !t->meta->multiFile && t->error == ErrorKind::None);
    en("actWatch", t && t->online && t->meta->hasMedia);
    en("actOpenUrl", t && !pageUrl(*t).isEmpty());
    const bool tasks = m_model->rowCount() > 0;
    en("actPauseAll", tasks);
    en("actResumeAll", tasks);
}

void MainWindow::fillTaskMenu(QMenu *menu)
{
    const auto add = [this](QMenu *m, std::initializer_list<const char *> names) {
        for (const char *n : names)
            *n ? m->addAction(action(n)) : void(m->addSeparator());
    };
    add(menu, {"actWatch", "actOpen", "actOpenFolder", "", "actCopyMagnet", "actOpenUrl", "", "actForce", "actStart", "actPause", "actStop", "", "actUp", "actDown"});
    QMenu *label = menu->addMenu(QStringLiteral("Метки"));
    label->setObjectName(QStringLiteral("labelMenu"));
    fillLabelMenu(label);
    menu->addSeparator();
    QMenu *band = menu->addMenu(QStringLiteral("Ограничение скорости"));
    band->setObjectName(QStringLiteral("bandMenu"));
    fillSpeedMenu(band->addMenu(QStringLiteral("Скорость приёма")), true);
    fillSpeedMenu(band->addMenu(QStringLiteral("Скорость отдачи")), false);
    band->addSeparator();
    add(band, {"actLimits"});
    menu->addSeparator();
    add(menu, {"actRemove"});
    QMenu *removing = menu->addMenu(QStringLiteral("Удалить выборочно"));
    removing->setObjectName(QStringLiteral("removeMenu"));
    add(removing, {"actRemoveTorrent", "actRemoveData"});
    menu->addSeparator();
    add(menu, {"actRecheck", "actScan"});
    QMenu *more = menu->addMenu(QStringLiteral("Дополнительно"));
    more->setObjectName(QStringLiteral("moreMenu"));
    add(more, {"actSetFolder", "actMove", "", "actTop", "actBottom"});
    menu->addSeparator();
    add(menu, {"actReannounce", "", "actProperties"});
}

void MainWindow::fillSpeedMenu(QMenu *menu, bool down)
{
    const TaskInfo *cur = m_model->find(m_table->currentId());
    const int now = cur ? (down ? cur->options.downLimit : cur->options.upLimit) : 0;
    for (const int bytes : m_settings.speedChoices(down)) {
        QAction *a = menu->addAction(bytes == 0 ? QStringLiteral("Неограничено") : fmt::limitValue(bytes), this, [this, down, bytes] {
            const QStringList ids = m_table->selectedIds();
            for (const QString &id : ids) // второй предел у каждого торрента свой — не трогаем его
                if (const TaskInfo *t = m_model->find(id)) {
                    TorrentOptions o = t->options;
                    (down ? o.downLimit : o.upLimit) = bytes;
                    m_engine->post([id, o](Engine &e) { e.setOptions({id}, o); });
                }
        });
        a->setCheckable(true);
        a->setChecked(bytes == now);
    }
}

void MainWindow::fillLabelMenu(QMenu *menu)
{
    const TaskInfo *cur = m_model->find(m_table->currentId());
    const auto set = [this](const QString &label) {
        withSelection([label](Engine &e, const QStringList &ids) { e.setLabel(ids, label); });
    };
    menu->addAction(QStringLiteral("Новая метка…"), this, &MainWindow::requestLabel);
    QAction *none = menu->addAction(QStringLiteral("Снять метку"), this, [set] { set({}); });
    none->setEnabled(cur && !cur->label.isEmpty());
    const QStringList labels = knownLabels();
    if (!labels.isEmpty())
        menu->addSeparator();
    for (const QString &l : labels) {
        QAction *a = menu->addAction(QString(l).replace(QLatin1Char('&'), QLatin1String("&&")), this, [set, l] { set(l); });
        a->setCheckable(true);
        a->setChecked(cur && cur->label == l);
    }
}

// Метки из списка, постоянные и те, что упомянуты в правилах.
QStringList MainWindow::knownLabels() const
{
    QStringList out = m_categories->labels();
    if (m_settings.labelRulesOn)
        for (const QString &r : m_settings.labelRules + m_settings.labelFolders)
            out << r.section(QLatin1Char('|'), 0, 0);
    QSet<QString> seen;
    out.removeIf([&](const QString &l) { return l.isEmpty() || (seen.contains(l.toCaseFolded()) || (seen.insert(l.toCaseFolded()), false)); });
    return out;
}

void MainWindow::requestLabel()
{
    auto *d = new QInputDialog(this);
    d->setObjectName(QStringLiteral("labelDialog"));
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowTitle(QStringLiteral("Метка"));
    d->setLabelText(QStringLiteral("Введите метку, например «Музыка»:"));
    if (const TaskInfo *t = m_model->find(m_table->currentId()))
        d->setTextValue(t->label);
    connect(d, &QInputDialog::textValueSelected, this, [this](const QString &s) {
        withSelection([s](Engine &e, const QStringList &ids) { e.setLabel(ids, s.simplified().left(60)); });
    });
    d->open();
}

void MainWindow::showTaskMenu(const QPoint &pos)
{
    QMenu menu(this);
    menu.setObjectName(QStringLiteral("taskMenu"));
    if (m_table->selectedIds().isEmpty()) {
        for (const char *n : {"actAddFile", "actAddMagnet", "actCreate"})
            menu.addAction(action(n));
        menu.addSeparator();
        for (const char *n : {"actPauseAll", "actResumeAll"})
            menu.addAction(action(n));
    } else {
        fillTaskMenu(&menu);
    }
    menu.exec(pos);
}

void MainWindow::doubleClicked()
{
    const TaskInfo *t = m_model->find(m_table->currentId());
    if (!t)
        return;
    switch (t->complete ? m_settings.doubleClickSeed : m_settings.doubleClickDownload) {
    case Settings::ClickToggle: action(t->mode == RunMode::Stopped ? "actStart" : "actStop")->trigger(); break;
    case Settings::ClickOpenFolder: openFolder(); break;
    case Settings::ClickDetails: action("actViewDetails")->setChecked(true); break;
    default: openProperties(); break;
    }
}

// ---------------------------------------------------------------- Добавление

void MainWindow::openArguments(const QStringList &args)
{
    for (const QString &a : args) {
        if (a.startsWith(QLatin1String("magnet:"), Qt::CaseInsensitive))
            openMagnet(a);
        else if (a.endsWith(QLatin1String(".torrent"), Qt::CaseInsensitive))
            openTorrentFile(a);
        else if (QFileInfo::exists(a))
            createTorrent(a);
        else
            m_info->post(QStringLiteral("Не удалось открыть «%1»: нужен файл .torrent или magnet-ссылка.").arg(a.left(200)), true);
    }
}

void MainWindow::addTorrentFiles(const QStringList &paths, const QString &folder)
{
    if (paths.isEmpty())
        return;
    m_settings.lastDir = QFileInfo(paths.first()).absolutePath();
    for (const QString &p : paths)
        openTorrentFile(p, folder);
}

void MainWindow::openTorrentFile(const QString &path, const QString &folder)
{
    QPointer<MainWindow> self(this);
    QThreadPool::globalInstance()->start([self, path, folder] {
        QString error;
        QByteArray data;
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
            error = f.errorString();
        else if (f.size() > 64LL * 1024 * 1024)
            error = QStringLiteral("файл слишком большой для .torrent");
        else
            data = f.readAll();
        QMetaObject::invokeMethod(qApp, [self, path, folder, data, error] {
            if (!self)
                return;
            if (!error.isEmpty())
                self->m_info->post(QStringLiteral("Не удалось открыть «%1»: %2").arg(QFileInfo(path).fileName(), error), true);
            else
                self->openTorrentData(data, QFileInfo(path).fileName(), folder);
        }, Qt::QueuedConnection);
    });
}

// Обычно окно добавления не мешает пользоваться остальной программой. Но если сейчас открыты,
// например, настройки, оно оказалось бы под ними заблокированным.
static void present(QDialog *d)
{
    if (QApplication::activeModalWidget())
        d->setWindowModality(Qt::WindowModal);
    d->show();
}

void MainWindow::stayOpen()
{
    if (std::exchange(m_exitWhenMoved, false))
        m_status->flash(QStringLiteral("Программа снова нужна, поэтому после переноса файлов не закроется"));
}

void MainWindow::openTorrentData(const QByteArray &torrent, const QString &name, const QString &folder)
{
    stayOpen();
    QString error;
    const TorrentMetaPtr meta = parseTorrent(torrent, &error);
    if (!meta) {
        m_info->post(QStringLiteral("Не удалось открыть «%1»: %2").arg(name, error), true);
        return;
    }
    if (const TaskInfo *t = m_model->findByHashes(meta->hashV1, meta->hashV2)) {
        offerExisting(t->id);
        return;
    }
    if (!m_settings.showAddDialog) {
        addSilently(torrent, *meta, folder);
        return;
    }
    auto *dlg = new AddTorrentDialog(m_engine, {folder.isEmpty() ? defaultFolder() : folder, m_recentFolders, knownLabels(), m_settings}, this);
    connect(dlg, &AddTorrentDialog::added, this, [this](const QString &id, const QString &where) {
        rememberFolder(where);
        m_table->selectIds({id});
    });
    connect(dlg, &AddTorrentDialog::watchRequested, this, [this](const QString &id) { watch(id); });
    connect(dlg, &AddTorrentDialog::duplicateFound, this, &MainWindow::offerExisting);
    connect(dlg, &AddTorrentDialog::dontShowAgain, this, [this] {
        Settings s = m_settings;
        s.showAddDialog = false;
        applySettings(s);
    });
    dlg->openTorrent(torrent, meta);
    present(dlg);
}

// Окно добавления отключено: все файлы, папка по умолчанию.
void MainWindow::addSilently(const QByteArray &torrent, const TorrentMeta &meta, const QString &folder)
{
    AddRequest r;
    r.torrentData = torrent;
    r.options = m_settings.newTorrentOptions();
    r.label = m_settings.labelFor(meta.files);
    const QString byLabel = m_settings.folderFor(r.label);
    r.savePath = !folder.isEmpty() ? folder : (byLabel.isEmpty() ? m_settings.effectiveDownloadDir() : byLabel);
    r.start = m_settings.startTasksImmediately;
    m_silentToken = nextToken();
    m_engine->post([r, t = m_silentToken](Engine &e) { e.add(r, t); });
}

void MainWindow::openMagnet(const QString &uri)
{
    stayOpen();
    const MagnetInfo info = parseMagnet(uri);
    if (!info.valid) {
        m_info->post(QStringLiteral("Не удалось открыть magnet-ссылку: %1").arg(info.error), true);
        return;
    }
    if (const TaskInfo *t = m_model->findByHashes(info.hashV1, info.hashV2)) {
        offerExisting(t->id);
        return;
    }
    // По ссылке состав раздачи неизвестен, поэтому окно показываем всегда.
    auto *dlg = new AddTorrentDialog(m_engine, {defaultFolder(), m_recentFolders, knownLabels(), m_settings}, this);
    connect(dlg, &AddTorrentDialog::added, this, [this](const QString &id, const QString &where) {
        rememberFolder(where);
        m_table->selectIds({id});
    });
    connect(dlg, &AddTorrentDialog::watchRequested, this, [this](const QString &id) { watch(id); });
    connect(dlg, &AddTorrentDialog::duplicateFound, this, &MainWindow::offerExisting);
    dlg->openMagnet(info.uri, info.name);
    present(dlg);
}

QString MainWindow::defaultFolder() const
{
    return m_settings.rememberLastDir && !m_recentFolders.isEmpty() ? m_recentFolders.first() : m_settings.effectiveDownloadDir();
}

void MainWindow::rememberFolder(const QString &folder)
{
    const QString f = QDir::cleanPath(QDir::fromNativeSeparators(folder));
    for (qsizetype i = m_recentFolders.size() - 1; i >= 0; --i)
        if (m_recentFolders.at(i).compare(f, Qt::CaseInsensitive) == 0)
            m_recentFolders.removeAt(i);
    m_recentFolders.prepend(f);
    while (m_recentFolders.size() > 10)
        m_recentFolders.removeLast();
}

void MainWindow::offerExisting(const QString &id)
{
    const TaskInfo *t = m_model->find(id);
    if (!t)
        return;
    auto *box = new QMessageBox(QMessageBox::Information, QStringLiteral("Такой торрент уже есть"),
                                QStringLiteral("«%1» уже есть в списке.\nСостояние: %2.").arg(t->name, fmt::stateText(*t).toLower()), QMessageBox::NoButton, this);
    box->setObjectName(QStringLiteral("duplicateBox"));
    box->setTextFormat(Qt::PlainText);
    box->setAttribute(Qt::WA_DeleteOnClose);
    QPushButton *go = box->addButton(QStringLiteral("Перейти к нему"), QMessageBox::AcceptRole);
    go->setObjectName(QStringLiteral("duplicateGo"));
    box->addButton(QStringLiteral("Закрыть"), QMessageBox::RejectRole);
    connect(go, &QPushButton::clicked, this, [this, id] {
        m_search->clear();
        m_categories->choose(Category::All);
        m_table->selectIds({id});
        m_table->setFocus();
    });
    box->open();
}

void MainWindow::createTorrent(const QString &source)
{
    stayOpen();
    QString dir = m_settings.lastDir;
    if (dir.isEmpty() || !QFileInfo::exists(dir))
        dir = m_settings.effectiveDownloadDir();
    auto *d = new CreateTorrentDialog(m_engine, QDir::cleanPath(QDir::fromNativeSeparators(dir)), this);
    connect(d, &CreateTorrentDialog::added, this, [this](const QString &id) { m_table->selectIds({id}); });
    connect(d, &CreateTorrentDialog::saved, this, [this](const QString &where) { m_settings.lastDir = where; });
    if (!source.isEmpty())
        d->setSource(source);
    d->show();
}

// ---------------------------------------------------------------- Действия с торрентами

void MainWindow::removeSelected(bool torrentCopies)
{
    const QStringList ids = m_table->selectedIds();
    if (ids.isEmpty())
        return;
    if (m_settings.confirmRemove) {
        const TaskInfo *t = m_model->find(ids.first());
        const QString what = ids.size() == 1 && t ? QStringLiteral("«%1»").arg(t->name) : fmt::plural(ids.size(), "торрент", "торрента", "торрентов");
        QMessageBox box(QMessageBox::Question, QStringLiteral("Удалить из списка"),
                        QStringLiteral("Удалить %1 из списка? Загруженные файлы останутся на диске.").arg(what), QMessageBox::Yes | QMessageBox::No, this);
        box.setTextFormat(Qt::PlainText);
        if (box.exec() != QMessageBox::Yes)
            return;
    }
    m_engine->post([ids, torrentCopies](Engine &e) { e.remove(ids, torrentCopies); });
    m_status->flash(QStringLiteral("Удалено из списка: %1. Загруженные файлы остались на диске").arg(ids.size()));
}

void MainWindow::removeSelectedWithData()
{
    const QStringList ids = m_table->selectedIds();
    if (ids.isEmpty())
        return;
    m_deleteToken = nextToken();
    m_engine->post([ids, t = m_deleteToken](Engine &e) { e.planDelete(ids, t); });
}

void MainWindow::confirmDelete(const DeletePlan &plan)
{
    bool copies = false;
    for (const DeletePlan::Item &i : plan.items)
        if (const TaskInfo *t = m_model->find(i.id))
            copies |= !t->torrentCopy.isEmpty();
    auto *d = new DeleteDataDialog(plan, copies, this);
    connect(d, &DeleteDataDialog::confirmed, this, [this](const DeletePlan &p, bool trash, bool withCopies) {
        m_engine->post([p, trash, withCopies](Engine &e) { e.removeWithData(p, trash, withCopies); });
    });
    d->open();
}

void MainWindow::openProperties()
{
    const TaskInfo *t = m_model->find(m_table->currentId());
    if (!t)
        return;
    const QString id = t->id;
    auto *d = new PropertiesDialog(t->name, t->isPrivate, t->options, this);
    const quint64 token = nextToken();
    connect(m_engine, &Engine::sourcesReady, d, [d, token](quint64 got, const QVector<TrackerEntry> &trackers, const QStringList &seeds) {
        if (got == token)
            d->setSources(trackers, seeds);
    });
    connect(d, &PropertiesDialog::saved, this, [this, id](const PropertiesDialog::Values &v) {
        m_engine->post([id, v](Engine &e) {
            e.setOptions({id}, v.options);
            if (v.trackersChanged)
                e.setTrackers(id, v.trackers);
            if (v.webSeedsChanged)
                e.setWebSeeds(id, v.webSeeds);
        });
    });
    m_engine->post([id, token](Engine &e) { e.requestSources(id, token); });
    d->show();
}

void MainWindow::openLimits()
{
    const QStringList ids = m_table->selectedIds();
    const TaskInfo *t = ids.isEmpty() ? nullptr : m_model->find(ids.first());
    if (!t)
        return;
    auto *d = new LimitsDialog(ids.size() == 1 ? t->name : QStringLiteral("Для выбранных торрентов: %1").arg(ids.size()), t->options.downLimit, t->options.upLimit, this);
    connect(d, &LimitsDialog::chosen, this, [this, ids](int down, int up) { m_engine->post([=](Engine &e) { e.setLimits(ids, down, up); }); });
    d->open();
}

void MainWindow::chooseFolder()
{
    const TaskInfo *t = m_model->find(m_table->currentId());
    if (!t)
        return;
    const QString id = t->id, top = t->meta->files.value(0).path.section(QLatin1Char('/'), 0, 0);
    const bool multi = t->meta->multiFile;
    const QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("Где лежит «%1»").arg(top), t->savePath);
    if (dir.isEmpty())
        return;
    // Частая ошибка — выбрать саму папку раздачи вместо той, в которой она лежит.
    QString chosen = dir;
    if (!QFileInfo::exists(dir + QLatin1Char('/') + top)) {
        if (multi && QFileInfo(dir).fileName().compare(top, Qt::CaseInsensitive) == 0) {
            chosen = QFileInfo(dir).absolutePath();
        } else {
            QMessageBox box(QMessageBox::Question, QStringLiteral("Указать папку загрузки"),
                            QStringLiteral("В выбранной папке нет «%1». Использовать её и скачать недостающее заново?").arg(top), QMessageBox::Yes | QMessageBox::No, this);
            box.setTextFormat(Qt::PlainText);
            if (box.exec() != QMessageBox::Yes)
                return;
        }
    }
    m_engine->post([id, chosen](Engine &e) { e.relocate(id, chosen); });
}

void MainWindow::moveData()
{
    const TaskInfo *t = m_model->find(m_table->currentId());
    if (!t)
        return;
    const QString id = t->id;
    const QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("Куда перенести «%1»").arg(t->name), t->savePath);
    if (!dir.isEmpty())
        m_engine->post([id, dir](Engine &e) { e.moveStorage(id, dir); });
}

void MainWindow::openFolder()
{
    const TaskInfo *t = m_model->find(m_table->currentId());
    if (!t)
        return;
    if (!QFileInfo::exists(t->savePath)) {
        m_status->flash(QStringLiteral("Папка недоступна: %1").arg(QDir::toNativeSeparators(t->savePath)));
        return;
    }
    revealInExplorer(t->savePath + QLatin1Char('/') + t->meta->files.value(0).path.section(QLatin1Char('/'), 0, 0));
}

// Открывает загруженный файл; только по команде пользователя.
void MainWindow::openContent()
{
    const TaskInfo *t = m_model->find(m_table->currentId());
    if (t && t->complete && !t->meta->multiFile && !t->meta->files.isEmpty())
        openFile(*t, t->savePath + QLatin1Char('/') + t->meta->files.first().path, m_settings.player, this);
}

void MainWindow::openFile(const TaskInfo &t, const QString &path, const QString &player, QWidget *parent)
{
    if (t.scan.state == ScanInfo::Threat) {
        // Пока вопрос открыт, программу могут закрыть, а вместе с ней и окно плеера со всем его содержимым.
        const QPointer<QMessageBox> box = new QMessageBox(QMessageBox::Warning, QStringLiteral("В торренте найдена угроза"),
                                                          QStringLiteral("Антивирус нашёл в «%1» угрозу: %2.\n\nОткрывать файлы из него опасно. Всё равно открыть?").arg(t.name, t.scan.text),
                                                          QMessageBox::Yes | QMessageBox::No, parent);
        box->setTextFormat(Qt::PlainText);
        box->setDefaultButton(QMessageBox::No);
        const int answer = box->exec();
        if (!box)
            return;
        delete box;
        if (answer != QMessageBox::Yes)
            return;
    }
    openUserFile(parent, path, player);
}

// Заражённый торрент запускается снова, только если пользователь на этом настаивает.
bool MainWindow::confirmThreats()
{
    for (const QString &id : m_table->selectedIds()) {
        const TaskInfo *t = m_model->find(id);
        if (!t || t->error != ErrorKind::Threat)
            continue;
        QMessageBox box(QMessageBox::Warning, QStringLiteral("В торренте найдена угроза"),
                        QStringLiteral("Антивирус нашёл в «%1» угрозу: %2.\n\nЕсли запустить торрент, заражённые файлы получат и другие. Всё равно запустить?").arg(t->name, t->scan.text),
                        QMessageBox::Yes | QMessageBox::No, this);
        box.setTextFormat(Qt::PlainText);
        box.setDefaultButton(QMessageBox::No);
        return box.exec() == QMessageBox::Yes;
    }
    return true;
}

// Видео и музыка прямо из торрента. Чем открывать — выбрано в настройках.
void MainWindow::watch(const QString &id, int file)
{
    const TaskInfo *t = m_model->find(id);
    if (!t)
        return;
    const QString player = m_settings.player;
    if (!player.isEmpty()) {
        const FileEntry *entry = nullptr;
        const QVector<FileEntry> list = media::playlist(*t->meta);
        for (const FileEntry &f : file < 0 ? list : t->meta->files)
            if (!entry && (file < 0 || f.index == file))
                entry = &f;
        const bool program = player != Settings::kSystemPlayer && QFileInfo(player).isFile();
        if (entry && (t->complete || program)) {
            const QString path = t->savePath + QLatin1Char('/') + entry->path;
            if (t->complete && t->priorities.value(entry->index, PrioNormal) > 0) {
                openFile(*t, path, player, this);
                return;
            }
            if (program) { // сторонний плеер получит местный адрес
                m_externalToken = nextToken();
                m_engine->post([id, number = entry->index, token = m_externalToken](Engine &e) { e.openStream(id, number, token, true); });
                return;
            }
        }
        m_status->flash(QStringLiteral("Файл ещё загружается, поэтому открыт во встроенном плеере"));
    }
    if (!m_player) {
        m_player = new PlayerWindow(m_engine, m_model, m_settings, m_profile.uiStateFile());
        connect(m_player, &PlayerWindow::elsewhereRequested, this, [this](const QString &task, const QString &path) {
            if (const TaskInfo *t = m_model->find(task))
                openFile(*t, path, Settings::kSystemPlayer, m_player);
            else // торрент убрали из списка, а файл остался
                openUserFile(m_player, path, Settings::kSystemPlayer);
        });
    }
    m_player->setSettings(m_settings);
    m_player->play(id, file);
    m_player->isMinimized() ? m_player->showNormal() : m_player->show();
    m_player->raise();
    m_player->activateWindow();
}

void MainWindow::closePlayer()
{
    if (m_player) {
        m_player->close();
        delete m_player;
    }
}

// Адрес страницы раздачи обычно записан в описании торрента.
QString MainWindow::pageUrl(const TaskInfo &t)
{
    static const QRegularExpression address(QStringLiteral(R"(https?://[^\s<>"']+)"), QRegularExpression::CaseInsensitiveOption);
    const QUrl url(address.match(t.comment).captured(), QUrl::StrictMode);
    return url.isValid() && !url.host().isEmpty() ? url.toString(QUrl::FullyEncoded) : QString();
}

void MainWindow::openPage()
{
    const TaskInfo *t = m_model->find(m_table->currentId());
    if (const QString url = t ? pageUrl(*t) : QString(); !url.isEmpty())
        QDesktopServices::openUrl(QUrl(url, QUrl::StrictMode));
}

void MainWindow::copyMagnet()
{
    const QStringList ids = m_table->selectedIds();
    if (ids.isEmpty())
        return;
    m_magnetToken = nextToken();
    m_engine->post([ids, t = m_magnetToken](Engine &e) { e.requestMagnets(ids, t); });
}

void MainWindow::putMagnets(const QStringList &uris, const QStringList &privateNames)
{
    if (!uris.isEmpty()) {
        copyText(uris.join(QLatin1Char('\n')));
        m_status->flash(uris.size() == 1 ? QStringLiteral("Magnet-ссылка скопирована") : QStringLiteral("Скопировано ссылок: %1").arg(uris.size()));
    } else if (!privateNames.isEmpty()) {
        m_status->flash(QStringLiteral("У приватного торрента нет magnet-ссылки: передавайте файл .torrent"));
    }
}

// ---------------------------------------------------------------- Настройки

void MainWindow::openSettings(int page)
{
    auto *d = new SettingsDialog(m_engine, m_settings, m_stats, this);
    if (page >= 0)
        d->openPage(SettingsDialog::Page(page));
    connect(d, &SettingsDialog::applied, this, &MainWindow::applySettings);
    d->open();
}

void MainWindow::applySettings(const Settings &s)
{
    Settings fresh = s;
    fresh.lastDir = m_settings.lastDir;
    fresh.sanitize();
    if (!fresh.bindAdapter.isEmpty())
        fresh.vpnOffered = true; // вопрос уже решён
    const bool newFolder = fresh.effectiveDownloadDir() != m_settings.effectiveDownloadDir();
    m_settings = fresh;
    if (newFolder)
        rememberFolder(fresh.effectiveDownloadDir()); // новая папка предлагается первой
    if (m_player)
        m_player->setSettings(m_settings);
    QString error;
    if (!m_settings.save(m_profile.settingsFile(), &error))
        m_info->post(QStringLiteral("Не удалось сохранить настройки: %1").arg(error), true);
    m_engine->post([fresh](Engine &e) { e.applySettings(fresh); });
    applyInterfaceSettings();
    m_status->setStats(m_stats, m_settings);
    updateDiskTargets();
}

void MainWindow::setGlobalLimit(bool down, int v)
{
    Settings s = m_settings;
    (down ? s.downLimit : s.upLimit) = v;
    applySettings(s);
}

void MainWindow::updateDiskTargets()
{
    const TaskInfo *t = m_model->find(m_table->currentId());
    const QString def = m_settings.effectiveDownloadDir();
    const QString folder = QDir::cleanPath(QDir::fromNativeSeparators(t ? t->savePath : def));
    const auto it = m_disks.constFind(folder);
    if (it != m_disks.constEnd())
        m_status->setDisk(folder, *it);
    m_engine->post([def](Engine &e) { e.setExtraDisks({def}); });
}

// На компьютере есть VPN-программа: предлагаем один раз качать только через неё.
void MainWindow::offerVpn()
{
    const QString vpn = net::installedVpn();
    if (m_settings.vpnOffered || vpn.isEmpty() || !m_settings.bindAdapter.isEmpty() || !m_settings.bindAddress.isEmpty() || !m_profile.isDefault)
        return;
    const auto answer = [this](const QString &adapter) {
        Settings s = m_settings;
        s.vpnOffered = true;
        if (!adapter.isEmpty()) { // «Нет» ничего не отменяет: подключение могли уже выбрать в настройках
            s.bindAdapter = adapter;
            s.bindIsVpn = true;
        }
        applySettings(s);
    };
    m_info->post(QStringLiteral("У вас установлен %1 VPN. Загружать только через него? Когда VPN отключён, обмен будет стоять, и ваш настоящий адрес никто не увидит.").arg(vpn), false,
                 {{QStringLiteral("Да, только через VPN"), [answer, vpn] { answer(vpn); }}, {QStringLiteral("Нет"), [answer] { answer({}); }}});
}

// Напоминает, если .torrent открывает другая программа. Сама программа ничего не меняет.
void MainWindow::checkAssociation()
{
    if (m_profile.isDefault)
        shell::repairAssociations(QCoreApplication::applicationFilePath());
    if (!m_settings.checkAssociations || !m_profile.isDefault || shell::isDefaultFor(QStringLiteral(".torrent")))
        return;
    m_info->post(shell::hasHandler(QStringLiteral(".torrent")) ? QStringLiteral("Файлы .torrent сейчас открывает другая программа. Открывать их в NordTorrent?")
                                                               : QStringLiteral("Файлы .torrent пока не открывает ни одна программа. Открывать их в NordTorrent?"), false,
                 {{QStringLiteral("Да…"), [this] {
                       // О magnet-ссылках не спрашивали: берём их, только если они ничьи.
                       shell::makeDefault(QCoreApplication::applicationFilePath(), true, !shell::hasHandler(QStringLiteral("magnet")));
                       if (!shell::isDefaultFor(QStringLiteral(".torrent"))) {
                           m_info->post(QStringLiteral("В открывшемся окне параметров Windows щёлкните «.torrent» и выберите NordTorrent."), false);
                           shell::openDefaultAppsSettings();
                       }
                   }},
                  {QStringLiteral("Не сейчас"), [] {}},
                  {QStringLiteral("Не спрашивать"), [this] {
                       Settings s = m_settings;
                       s.checkAssociations = false;
                       applySettings(s);
                   }}});
}

} // namespace nord::ui
