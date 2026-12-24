#include "ui/AddTorrentDialog.h"

#include <QApplication>
#include <QCheckBox>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QStackedWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include "core/Engine.h"
#include "core/Format.h"
#include "core/PathGuard.h"
#include "core/TorrentMeta.h"
#include "ui/FileTree.h"
#include "ui/TaskDialogs.h"
#include "ui/Theme.h"

namespace nord::ui {

quint64 nextToken()
{
    static quint64 n = 0;
    return ++n;
}

static void setTextColor(QLabel *l, const QColor &c)
{
    QPalette p = l->palette();
    p.setColor(QPalette::WindowText, c);
    l->setPalette(p);
}

// ---------------------------------------------------------------- Адрес или magnet-ссылка

static bool isTorrentAddress(const QString &text)
{
    const QUrl u(text, QUrl::StrictMode);
    return u.isValid() && !u.host().isEmpty() && (u.scheme() == QLatin1String("http") || u.scheme() == QLatin1String("https"));
}

UrlDialog::UrlDialog(QWidget *parent) : BaseDialog(QStringLiteral("Добавить торрент из URL"), parent)
{
    setObjectName(QStringLiteral("magnetDialog"));
    setAttribute(Qt::WA_DeleteOnClose);
    auto *l = new QVBoxLayout(this);
    l->setSpacing(px(7));
    l->addWidget(new QLabel(QStringLiteral("Введите magnet-ссылку или адрес файла .torrent:")));
    m_edit = new QLineEdit;
    m_edit->setObjectName(QStringLiteral("magnetEdit"));
    m_edit->setPlaceholderText(QStringLiteral("magnet:?xt=urn:btih:…"));
    m_edit->setClearButtonEnabled(true);
    m_edit->setMinimumWidth(px(470));
    l->addWidget(m_edit);
    m_hint = mutedLabel({});
    m_hint->setObjectName(QStringLiteral("magnetHint"));
    m_hint->setMinimumHeight(fontMetrics().height() * 2);
    l->addWidget(m_hint);
    auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_ok = box->button(QDialogButtonBox::Ok);
    m_ok->setObjectName(QStringLiteral("magnetOk"));
    l->addWidget(box);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(box, &QDialogButtonBox::accepted, this, [this] {
        const QString text = m_edit->text().trimmed();
        // Сначала закрываемся: следующее окно не должно открыться поверх этого.
        if (isTorrentAddress(text)) {
            accept();
            emit addressEntered(text);
            return;
        }
        const MagnetInfo info = parseMagnet(text);
        if (info.valid) {
            accept();
            emit magnetEntered(info.uri);
        }
    });
    connect(m_edit, &QLineEdit::textChanged, this, &UrlDialog::check);

    // Если ссылка уже скопирована, вставляем её сами.
    const QString clip = clipboardText().trimmed();
    const bool torrentUrl = isTorrentAddress(clip) && QUrl(clip).path().endsWith(QLatin1String(".torrent"), Qt::CaseInsensitive);
    if (clip.size() < 8192 && (clip.startsWith(QLatin1String("magnet:"), Qt::CaseInsensitive) || torrentUrl)) {
        m_edit->setText(clip);
        m_edit->selectAll();
    }
    check();
}

void UrlDialog::check()
{
    const QString text = m_edit->text().trimmed();
    if (isTorrentAddress(text)) {
        m_ok->setEnabled(true);
        m_hint->setText(QStringLiteral("Программа скачает файл .torrent по этому адресу и покажет его содержимое."));
        setTextColor(m_hint, colors::textMuted);
        return;
    }
    const MagnetInfo info = parseMagnet(text);
    m_ok->setEnabled(info.valid);
    if (text.isEmpty()) {
        m_hint->setText(QStringLiteral("По magnet-ссылке программа сначала получит описание раздачи от участников. Загрузка начнётся после выбора файлов."));
        setTextColor(m_hint, colors::textMuted);
    } else if (!info.valid) {
        m_hint->setText(text.startsWith(QLatin1String("magnet:"), Qt::CaseInsensitive) ? info.error
                                                                                       : QStringLiteral("Нужна ссылка, которая начинается с «magnet:» или «http»."));
        setTextColor(m_hint, colors::error);
    } else {
        m_hint->setText(info.name.isEmpty() ? QStringLiteral("Ссылка распознана.") : QStringLiteral("Ссылка распознана: %1").arg(info.name));
        setTextColor(m_hint, colors::textMuted);
    }
}

// ---------------------------------------------------------------- Добавление

AddTorrentDialog::AddTorrentDialog(Engine *engine, const Defaults &defaults, QWidget *parent)
    : BaseDialog(QStringLiteral("Добавить новый торрент"), parent), m_engine(engine), m_defaults(defaults)
{
    setObjectName(QStringLiteral("addTorrentDialog"));
    setAttribute(Qt::WA_DeleteOnClose);
    auto *l = new QVBoxLayout(this);
    m_pages = new QStackedWidget;
    m_pages->addWidget(buildWaiting());
    m_pages->addWidget(buildFiles());
    l->addWidget(m_pages);

    connect(engine, &Engine::metadataProgress, this, [this](const MetaProgress &p) {
        if (p.token == m_fetchToken)
            m_progress = p;
    });
    connect(engine, &Engine::metadataReady, this, [this](quint64 token, const TorrentMetaPtr &meta) {
        if (token != m_fetchToken)
            return;
        m_waitClock->stop();
        showMeta(meta);
    });
    connect(engine, &Engine::metadataFailed, this, [this](quint64 token, const QString &error, const QString &existing) {
        if (token != m_fetchToken)
            return;
        m_fetchOpen = false;
        m_waitClock->stop();
        if (!existing.isEmpty()) {
            offerExisting(existing);
            return;
        }
        m_waitBar->setRange(0, 1);
        m_waitTitle->setText(QStringLiteral("Не удалось получить описание раздачи"));
        m_waitStatus->setText(error);
        setTextColor(m_waitStatus, colors::error);
    });
    connect(engine, &Engine::addFinished, this, [this](quint64 token, const QString &id, const QString &error, bool duplicate) {
        if (token != m_addToken)
            return;
        m_addToken = 0;
        if (duplicate) {
            m_fetchOpen = false;
            offerExisting(id);
            return;
        }
        if (!error.isEmpty()) {
            fail(error);
            return;
        }
        m_fetchOpen = false;
        if (m_dontShow->isChecked())
            emit dontShowAgain();
        emit added(id, m_folder->path());
        if (m_watch->isChecked() && m_meta->hasMedia)
            emit watchRequested(id);
        accept();
    });
}

AddTorrentDialog::~AddTorrentDialog()
{
    if (m_fetchOpen)
        m_engine->post([t = m_fetchToken](Engine &e) { e.cancelFetch(t); });
}

QWidget *AddTorrentDialog::buildWaiting()
{
    auto *page = new QWidget;
    auto *l = new QVBoxLayout(page);
    l->setSpacing(px(9));
    m_waitTitle = headline(QStringLiteral("Получаем описание раздачи"));
    m_waitTitle->setObjectName(QStringLiteral("waitTitle"));
    l->addWidget(m_waitTitle);
    l->addWidget(mutedLabel(QStringLiteral("В magnet-ссылке нет списка файлов — его присылают участники раздачи. Сами файлы пока не скачиваются.")));
    m_waitBar = new QProgressBar;
    m_waitBar->setRange(0, 0);
    m_waitBar->setTextVisible(false);
    l->addWidget(m_waitBar);
    m_waitStatus = new QLabel;
    m_waitStatus->setObjectName(QStringLiteral("waitStatus"));
    m_waitStatus->setWordWrap(true);
    l->addWidget(m_waitStatus);
    m_waitTracker = mutedLabel({});
    m_waitTracker->setObjectName(QStringLiteral("waitTracker"));
    l->addWidget(m_waitTracker);
    l->addStretch(1);
    auto *row = new QHBoxLayout;
    row->addStretch(1);
    auto *cancel = new QPushButton(QStringLiteral("Отмена"));
    cancel->setObjectName(QStringLiteral("waitCancel"));
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    row->addWidget(cancel);
    l->addLayout(row);

    m_waitClock = new QTimer(this);
    m_waitClock->setInterval(500);
    connect(m_waitClock, &QTimer::timeout, this, [this] {
        const qint64 sec = QDateTime::currentSecsSinceEpoch() - m_waitStarted;
        QString s = QStringLiteral("Прошло %1 · подключено участников: %2 · известно адресов: %3")
                        .arg(fmt::duration(sec)).arg(m_progress.peers).arg(m_progress.knownPeers);
        if (m_progress.dhtEnabled)
            s += QStringLiteral(" · узлов DHT: %1").arg(m_progress.dhtNodes);
        if (sec > 60 && m_progress.peers == 0)
            s += QStringLiteral("\nУчастников пока нет. Можно подождать или отменить.");
        m_waitStatus->setText(s);
        m_waitTracker->setText(m_progress.trackerMessage);
    });
    return page;
}

QWidget *AddTorrentDialog::buildFiles()
{
    auto *page = new QWidget;
    auto *outer = new QVBoxLayout(page);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(px(8));
    auto *columns = new QHBoxLayout;
    columns->setSpacing(px(10));
    auto *left = new QVBoxLayout;
    left->setSpacing(px(8));

    const auto group = [](const QString &title, QLayout *layout) {
        auto *g = new QGroupBox(title);
        layout->setContentsMargins(px(8), px(8), px(8), px(8));
        g->setLayout(layout);
        return g;
    };

    auto *save = new QVBoxLayout;
    m_folder = new FolderEdit;
    m_folder->setObjectName(QStringLiteral("addFolder"));
    m_folder->setRecent(m_defaults.recentFolders);
    m_folder->setPath(m_defaults.folder);
    m_subfolder = new QCheckBox(QStringLiteral("Создать подпапку"));
    m_subfolder->setObjectName(QStringLiteral("addSubfolder"));
    m_subfolder->setToolTip(QStringLiteral("Файлы раздачи лягут в отдельную папку с её именем"));
    m_subfolder->setChecked(true);
    save->addWidget(m_folder);
    save->addWidget(m_subfolder);
    left->addWidget(group(QStringLiteral("Сохранить в"), save));

    auto *naming = new QVBoxLayout;
    m_name = new QLineEdit;
    m_name->setObjectName(QStringLiteral("addName"));
    m_name->setMaxLength(200);
    m_name->setToolTip(QStringLiteral("Под этим именем торрент появится в списке и на диске"));
    naming->addWidget(m_name);
    left->addWidget(group(QStringLiteral("Имя"), naming));

    auto *settings = new QGridLayout;
    settings->setHorizontalSpacing(px(18));
    settings->setVerticalSpacing(px(9));
    m_skipCheck = new QCheckBox(QStringLiteral("Не проверять хеш"));
    m_skipCheck->setObjectName(QStringLiteral("addSkipCheck"));
    m_skipCheck->setToolTip(QStringLiteral("Только если все файлы уже лежат в папке и вы уверены, что они верные"));
    m_start = new QCheckBox(QStringLiteral("Запустить сразу"));
    m_start->setObjectName(QStringLiteral("addStart"));
    m_start->setChecked(m_defaults.settings.startTasksImmediately);
    m_top = new QCheckBox(QStringLiteral("Добавить в начало очереди"));
    m_top->setObjectName(QStringLiteral("addTop"));
    m_watch = new QCheckBox(QStringLiteral("Сразу смотреть"));
    m_watch->setObjectName(QStringLiteral("addWatch"));
    m_watch->setToolTip(QStringLiteral("Плеер откроется, как только загрузится начало: ждать весь файл не нужно"));
    connect(m_watch, &QCheckBox::toggled, this, [this](bool on) { // без загрузки смотреть нечего
        if (on)
            m_start->setChecked(true);
    });
    connect(m_start, &QCheckBox::toggled, this, [this](bool on) {
        if (!on)
            m_watch->setChecked(false);
    });
    m_label = new QComboBox;
    m_label->setObjectName(QStringLiteral("addLabel"));
    m_label->setEditable(true);
    m_label->addItem(QString());
    m_label->addItems(m_defaults.labels);
    m_label->setMinimumWidth(px(140));
    settings->addWidget(m_skipCheck, 0, 0);
    auto *labelRow = new QHBoxLayout;
    labelRow->addWidget(new QLabel(QStringLiteral("Метка:")));
    labelRow->addWidget(m_label, 1);
    settings->addLayout(labelRow, 0, 1);
    settings->addWidget(m_start, 1, 0);
    settings->addWidget(m_top, 1, 1);
    settings->addWidget(m_watch, 2, 0, 1, 2);
    settings->setColumnStretch(1, 1);
    left->addWidget(group(QStringLiteral("Настройки торрента"), settings));
    left->addStretch(1);
    columns->addLayout(left, 1);

    auto *content = new QVBoxLayout;
    auto *info = new QGridLayout;
    info->setHorizontalSpacing(px(10));
    info->setVerticalSpacing(px(4));
    info->setColumnStretch(1, 1);
    const auto line = [&](int row, const QString &title, const char *name) {
        auto *v = new QLabel;
        v->setObjectName(QLatin1String(name));
        v->setTextFormat(Qt::PlainText);
        v->setTextInteractionFlags(Qt::TextSelectableByMouse);
        v->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        info->addWidget(new QLabel(title), row, 0);
        info->addWidget(v, row, 1);
        return v;
    };
    m_infoName = line(0, QStringLiteral("Имя:"), "addInfoName");
    m_infoComment = line(1, QStringLiteral("Описание:"), "addInfoComment");
    m_infoSize = line(2, QStringLiteral("Размер:"), "addInfoSize");
    m_infoDate = line(3, QStringLiteral("Дата:"), "addInfoDate");
    content->addLayout(info);
    auto *pick = new QHBoxLayout;
    m_selected = mutedLabel({});
    m_selected->setObjectName(QStringLiteral("selectedSummary"));
    pick->addWidget(m_selected, 1);
    auto *all = new QPushButton(QStringLiteral("Выбрать всё"));
    all->setObjectName(QStringLiteral("selectAll"));
    auto *none = new QPushButton(QStringLiteral("Снять выделение"));
    none->setObjectName(QStringLiteral("selectNone"));
    pick->addWidget(all);
    pick->addWidget(none);
    content->addLayout(pick);
    m_tree = new FileTreeView(false);
    m_tree->setObjectName(QStringLiteral("addTree"));
    m_tree->setMinimumHeight(px(150));
    content->addWidget(m_tree, 1);
    columns->addWidget(group(QStringLiteral("Содержимое торрента"), content), 1);
    outer->addLayout(columns, 1);

    m_error = new QLabel;
    m_error->setTextFormat(Qt::PlainText);
    m_error->setObjectName(QStringLiteral("addError"));
    m_error->setWordWrap(true);
    setTextColor(m_error, colors::error);
    m_error->hide();
    outer->addWidget(m_error);

    auto *bottom = new QHBoxLayout;
    auto *more = new QPushButton(QStringLiteral("Ещё…"));
    more->setObjectName(QStringLiteral("addMore"));
    more->setToolTip(QStringLiteral("Трекеры, скорость и другие свойства торрента"));
    m_dontShow = new QCheckBox(QStringLiteral("Больше не показывать"));
    m_dontShow->setObjectName(QStringLiteral("addDontShow"));
    m_dontShow->setToolTip(QStringLiteral("Следующие торренты будут добавляться сразу. Вернуть окно: Настройки → Интерфейс"));
    bottom->addWidget(more);
    bottom->addWidget(m_dontShow);
    bottom->addStretch(1);
    auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_add = box->button(QDialogButtonBox::Ok);
    m_add->setObjectName(QStringLiteral("addOk"));
    box->button(QDialogButtonBox::Cancel)->setObjectName(QStringLiteral("addCancel"));
    bottom->addWidget(box);
    outer->addLayout(bottom);

    connect(box, &QDialogButtonBox::accepted, this, &AddTorrentDialog::submit);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(more, &QPushButton::clicked, this, &AddTorrentDialog::openMore);
    connect(all, &QPushButton::clicked, this, [this] { m_tree->files()->setAll(PrioNormal); });
    connect(none, &QPushButton::clicked, this, [this] { m_tree->files()->setAll(PrioSkip); });
    connect(m_tree->files(), &FileTreeModel::edited, this, &AddTorrentDialog::updateSummary);
    connect(m_folder, &FolderEdit::changed, this, &AddTorrentDialog::updateSummary);
    connect(m_folder, &FolderEdit::diskChanged, this, &AddTorrentDialog::updateSummary);
    connect(m_name, &QLineEdit::textChanged, this, &AddTorrentDialog::updateSummary);
    connect(m_label, &QComboBox::currentTextChanged, this, &AddTorrentDialog::followLabel);
    return page;
}

void AddTorrentDialog::openTorrent(const QByteArray &torrent, const TorrentMetaPtr &meta)
{
    m_data = torrent;
    showMeta(meta);
}

void AddTorrentDialog::openMagnet(const QString &uri, const QString &name)
{
    m_dontShow->hide(); // для ссылок окно показывается всегда
    m_pages->setCurrentIndex(0);
    resizeToFit(px(540), px(240));
    if (!name.isEmpty())
        m_waitTitle->setText(QStringLiteral("Получаем описание раздачи «%1»").arg(name));
    m_fetchToken = nextToken();
    m_fetchOpen = true;
    m_waitStarted = QDateTime::currentSecsSinceEpoch();
    m_waitStatus->setText(QStringLiteral("Ищем участников…"));
    m_waitClock->start();
    m_engine->post([t = m_fetchToken, uri](Engine &e) { e.fetchMetadata(t, uri); });
}

void AddTorrentDialog::showMeta(const TorrentMetaPtr &meta)
{
    m_meta = meta;
    setWindowTitle(QStringLiteral("%1 — Добавить новый торрент").arg(meta->name));
    m_name->setText(meta->name);
    m_subfolder->setEnabled(meta->multiFile);
    m_watch->setVisible(meta->hasMedia);
    m_infoName->setText(meta->name);
    m_infoName->setToolTip(plainTip(meta->name));
    const QString comment = meta->comment.simplified();
    m_infoComment->setText(comment.isEmpty() ? QStringLiteral("—") : comment);
    m_infoComment->setToolTip(plainTip(comment));
    m_infoDate->setText(meta->created.isValid() ? meta->created.toString(QStringLiteral("dd.MM.yyyy H:mm:ss")) : QStringLiteral("—"));
    m_tree->setMeta(meta, {});
    m_options = m_defaults.settings.newTorrentOptions();
    m_autoFolder = m_folder->path();
    m_label->setCurrentText(m_defaults.settings.labelFor(meta->files));
    m_pages->setCurrentIndex(1);
    resizeToFit(px(900), px(480));
    updateSummary();
    m_add->setFocus();
}

// Метка задаёт папку, пока пользователь не выбрал её сам.
void AddTorrentDialog::followLabel()
{
    if (!m_meta || m_folder->path() != m_autoFolder)
        return;
    const QString own = m_defaults.settings.folderFor(m_label->currentText().trimmed());
    m_folder->setPath(own.isEmpty() ? m_defaults.folder : own);
    m_autoFolder = m_folder->path();
}

void AddTorrentDialog::updateSummary()
{
    if (!m_meta)
        return;
    const FileTreeModel *f = m_tree->files();
    const DiskInfo &d = m_folder->disk();
    const qint64 need = f->selectedSize();
    QString size = need == m_meta->totalSize ? fmt::bytes(need) : QStringLiteral("%1 из %2").arg(fmt::bytes(need), fmt::bytes(m_meta->totalSize));
    bool bad = false;
    if (!m_folder->isValid()) {
        size += QStringLiteral(" (укажите полный путь к папке)");
        bad = true;
    } else if (!m_folder->isProbed()) {
        size += QStringLiteral(" (проверяем диск…)");
    } else if (!d.rootExists) {
        size += QStringLiteral(" (диск или сетевая папка недоступны)");
        bad = true;
    } else if (d.freeBytes >= 0 && need > d.freeBytes) {
        size += QStringLiteral(" (свободно на диске: %1, не хватает %2)").arg(fmt::bytes(d.freeBytes), fmt::bytes(need - d.freeBytes));
        bad = true;
    } else if (d.freeBytes >= 0) {
        size += QStringLiteral(" (свободно на диске: %1)").arg(fmt::bytes(d.freeBytes));
    }
    m_infoSize->setText(size);
    m_infoSize->setToolTip(size);
    setTextColor(m_infoSize, bad ? colors::error : colors::text);
    m_selected->setText(QStringLiteral("Выбрано файлов: %1 из %2").arg(f->selectedCount()).arg(f->fileCount()));

    // Имя станет именем файла или папки, поэтому проверяем его сразу.
    QString why;
    const QString name = m_name->text().trimmed();
    const bool plain = !name.contains(QLatin1Char('/')) && !name.contains(QLatin1Char('\\'));
    const bool nameOk = !name.isEmpty() && plain && (name == m_meta->name || paths::isSafeRelative(name, &why));
    m_error->setVisible(!nameOk);
    if (name.isEmpty())
        m_error->setText(QStringLiteral("Введите имя торрента."));
    else if (!nameOk)
        m_error->setText(QStringLiteral("Такое имя недопустимо в Windows: %1.").arg(plain ? why : QStringLiteral("недопустимый знак в имени")));

    // Нехватку места показываем, но не запрещаем: часть файлов может уже лежать в папке.
    m_add->setEnabled(nameOk && f->selectedCount() > 0 && m_folder->isValid() && m_folder->isProbed() && d.rootExists && m_addToken == 0);
}

void AddTorrentDialog::openMore()
{
    auto *d = new PropertiesDialog(m_name->text(), m_meta->isPrivate, m_options, this);
    d->setSources(m_trackers.value_or(m_meta->trackers), m_webSeeds.value_or(m_meta->webSeeds));
    connect(d, &PropertiesDialog::saved, this, [this](const PropertiesDialog::Values &v) {
        m_options = v.options;
        m_trackers = v.trackers;
        m_webSeeds = v.webSeeds;
    });
    d->open();
}

void AddTorrentDialog::submit()
{
    if (!m_add->isEnabled())
        return;
    AddRequest r;
    r.torrentData = m_data;
    r.fetchToken = m_data.isEmpty() ? m_fetchToken : 0;
    r.savePath = m_folder->path();
    r.priorities = m_tree->files()->priorities();
    r.label = m_label->currentText().trimmed();
    r.start = m_start->isChecked();
    r.toTop = m_top->isChecked();
    r.subfolder = m_subfolder->isChecked();
    r.skipCheck = m_skipCheck->isChecked();
    r.title = m_name->text().trimmed();
    r.options = m_options;
    r.trackers = m_trackers;
    r.webSeeds = m_webSeeds;
    m_addToken = nextToken();
    m_add->setEnabled(false);
    m_engine->post([r, t = m_addToken](Engine &e) { e.add(r, t); });
}

void AddTorrentDialog::fail(const QString &text)
{
    updateSummary();
    m_error->setText(text);
    m_error->show();
}

void AddTorrentDialog::offerExisting(const QString &id)
{
    hide();
    emit duplicateFound(id);
    reject();
}

} // namespace nord::ui
