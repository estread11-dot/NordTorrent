// Окно настроек: каркас и основные разделы. Остальные разделы — в SettingsExtra.cpp.
#include "ui/SettingsDialog.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QGroupBox>
#include <QHostAddress>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWhatsThis>

#include "core/NetAdapters.h"
#include "platform/Shell.h"
#include "ui/ClassicTree.h"
#include "ui/SettingsRows.h"
#include "ui/Theme.h"

namespace nord::ui {

QGroupBox *settingsGroup(const QString &title, QLayout *layout)
{
    auto *g = new QGroupBox(title);
    layout->setContentsMargins(px(10), px(8), px(10), px(8));
    g->setLayout(layout);
    return g;
}

static QVBoxLayout *column(std::initializer_list<QWidget *> list)
{
    auto *l = new QVBoxLayout;
    for (QWidget *w : list)
        l->addWidget(w);
    return l;
}

// ---------------------------------------------------------------- Строка с папкой

FolderOption::FolderOption(const QString &name, const QString &text, QWidget *beside, QWidget *parent)
    : QWidget(parent), m_on(new QCheckBox(text)), m_path(new QLineEdit), m_browse(new QToolButton), m_beside(beside)
{
    setObjectName(name);
    m_on->setObjectName(name + QStringLiteral("On"));
    m_path->setObjectName(name + QStringLiteral("Path"));
    m_browse->setObjectName(name + QStringLiteral("Browse"));
    m_browse->setText(QStringLiteral("…"));
    m_browse->setToolTip(QStringLiteral("Выбрать папку"));
    m_browse->setFixedWidth(px(28));

    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(px(3));
    auto *top = new QHBoxLayout;
    top->addWidget(m_on);
    if (beside) {
        top->addSpacing(px(10));
        top->addWidget(beside);
    }
    top->addStretch(1);
    l->addLayout(top);
    auto *row = new QHBoxLayout;
    row->setContentsMargins(px(16), 0, 0, 0);
    row->addWidget(m_path, 1);
    row->addWidget(m_browse);
    l->addLayout(row);
    m_browse->setFixedHeight(m_path->sizeHint().height());

    const auto sync = [this] {
        const bool on = m_on->isChecked();
        m_path->setEnabled(on);
        m_browse->setEnabled(on);
        if (m_beside)
            m_beside->setEnabled(on);
    };
    connect(m_on, &QCheckBox::toggled, this, sync);
    connect(m_browse, &QToolButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(window(), QStringLiteral("Выберите папку"), m_path->text());
        if (!dir.isEmpty())
            m_path->setText(QDir::toNativeSeparators(dir));
    });
    sync();
}

void FolderOption::set(bool on, const QString &path)
{
    m_on->setChecked(on);
    m_path->setText(QDir::toNativeSeparators(path));
}

bool FolderOption::isOn() const { return m_on->isChecked(); }
QString FolderOption::path() const { return QDir::toNativeSeparators(m_path->text().trimmed()); }

// ---------------------------------------------------------------- Поля, связанные с настройками

void SettingsDialog::changed()
{
    if (!m_loading && m_apply)
        m_apply->setEnabled(true);
}

QCheckBox *SettingsDialog::check(const char *name, const QString &text, bool Settings::*field, const QString &hint, bool inverted)
{
    auto *c = new QCheckBox(text);
    c->setObjectName(QLatin1String(name));
    c->setToolTip(hint);
    connect(c, &QCheckBox::toggled, this, &SettingsDialog::changed);
    bind([=](const Settings &s) { c->setChecked(s.*field != inverted); }, [=](Settings &s) { s.*field = c->isChecked() != inverted; });
    return c;
}

QSpinBox *SettingsDialog::number(const char *name, int Settings::*field, int from, int to, int unit)
{
    auto *n = new QSpinBox;
    n->setObjectName(QLatin1String(name));
    n->setButtonSymbols(QAbstractSpinBox::NoButtons);
    n->setRange(from, to);
    n->setFixedWidth(px(66));
    connect(n, &QSpinBox::valueChanged, this, &SettingsDialog::changed);
    bind([=](const Settings &s) { n->setValue((s.*field + unit - 1) / unit); },
         [=](Settings &s) {
             if (n->value() != (s.*field + unit - 1) / unit) // нетронутое значение не округляем
                 s.*field = n->value() * unit;
         });
    return n;
}

QComboBox *SettingsDialog::choice(const char *name, int Settings::*field, const QStringList &items)
{
    auto *c = new QComboBox;
    c->setObjectName(QLatin1String(name));
    c->addItems(items);
    connect(c, &QComboBox::currentIndexChanged, this, &SettingsDialog::changed);
    bind([=](const Settings &s) { c->setCurrentIndex(s.*field); }, [=](Settings &s) { s.*field = c->currentIndex(); });
    return c;
}

QLineEdit *SettingsDialog::line(const char *name, QString Settings::*field)
{
    auto *e = new QLineEdit;
    e->setObjectName(QLatin1String(name));
    connect(e, &QLineEdit::textChanged, this, &SettingsDialog::changed);
    bind([=](const Settings &s) { e->setText(s.*field); }, [=](Settings &s) { s.*field = e->text().trimmed(); });
    return e;
}

FolderOption *SettingsDialog::folder(const char *name, const QString &text, bool Settings::*on, QString Settings::*path, QWidget *beside)
{
    auto *f = new FolderOption(QLatin1String(name), text, beside);
    connect(f->box(), &QCheckBox::toggled, this, &SettingsDialog::changed);
    connect(f->edit(), &QLineEdit::textChanged, this, &SettingsDialog::changed);
    bind([=](const Settings &s) { f->set(s.*on, s.*path); },
         [=](Settings &s) {
             s.*on = f->isOn();
             s.*path = f->path();
         });
    return f;
}

// ---------------------------------------------------------------- Окно

SettingsDialog::SettingsDialog(Engine *engine, const Settings &settings, const SessionStats &stats, QWidget *parent)
    : BaseDialog(QStringLiteral("Настройки"), parent), m_engine(engine), m_initial(settings), m_stats(stats),
      m_tree(new ClassicTree(ClassicTree::TextLines)), m_pages(new QStackedWidget)
{
    setObjectName(QStringLiteral("settingsDialog"));
    setAttribute(Qt::WA_DeleteOnClose);
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(0);
    auto *row = new QHBoxLayout;
    row->setContentsMargins(px(8), px(10), px(8), px(10));
    row->setSpacing(px(14));
    m_tree->setObjectName(QStringLiteral("settingsTree"));
    row->addWidget(m_tree);
    row->addWidget(m_pages, 1);
    l->addLayout(row, 1);

    pageGeneral();
    pageInterface();
    pageFolders();
    pageConnection();
    pageSpeed();
    pageBitTorrent();
    pageTraffic();
    pageQueue();
    pageScheduler();
    pagePlayback();
    pageLabels();
    pageAdvanced();
    pageExtras();
    pageCache();
    pagePrograms();
    int widest = 0;
    for (const QTreeWidgetItem *i : std::as_const(m_items))
        widest = qMax(widest, fontMetrics().horizontalAdvance(i->text(0)) + (i->parent() ? 2 : 1) * m_tree->indentation());
    m_tree->setFixedWidth(qMax(px(130), widest + px(12)));
    m_items[Advanced]->setExpanded(true);

    auto *line = new QFrame;
    line->setFrameShape(QFrame::HLine);
    line->setFrameShadow(QFrame::Sunken);
    l->addWidget(line);
    auto *box = new QDialogButtonBox;
    auto *ok = box->addButton(QDialogButtonBox::Ok);
    auto *cancel = box->addButton(QDialogButtonBox::Cancel);
    m_apply = box->addButton(QDialogButtonBox::Apply);
    ok->setObjectName(QStringLiteral("settingsOk"));
    cancel->setObjectName(QStringLiteral("settingsCancel"));
    m_apply->setObjectName(QStringLiteral("settingsApply"));
    auto *bottom = new QHBoxLayout;
    bottom->setContentsMargins(px(8), px(8), px(8), px(8));
    bottom->addWidget(box);
    l->addLayout(bottom);
    connect(box, &QDialogButtonBox::accepted, this, [this] { if (!m_apply->isEnabled() || apply()) accept(); });
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_apply, &QPushButton::clicked, this, [this] { if (apply()) m_apply->setEnabled(false); });
    connect(m_tree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *i) {
        if (const qsizetype at = m_items.indexOf(i); at >= 0)
            m_pages->setCurrentIndex(int(at));
    });
    openPage(General);
    for (const Binding &b : std::as_const(m_bindings))
        b.load(settings);
    m_loading = false;
    m_apply->setEnabled(false);
    resizeToFit(px(710), px(545));
}

void SettingsDialog::openPage(Page p) { m_tree->setCurrentItem(m_items.at(int(p))); }

void SettingsDialog::addPage(const QString &title, const QString &help, std::initializer_list<QWidget *> blocks, QTreeWidgetItem *parent)
{
    m_items << (parent ? new QTreeWidgetItem(parent, {title}) : new QTreeWidgetItem(m_tree, {title}));

    auto *page = new QWidget;
    auto *l = new QVBoxLayout(page);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(px(8));

    auto *band = new QFrame;
    band->setObjectName(QStringLiteral("settingsBand"));
    band->setStyleSheet(QStringLiteral("#settingsBand { background: %1; }").arg(colors::accent.name()));
    auto *bl = new QHBoxLayout(band);
    bl->setContentsMargins(px(5), px(5), px(5), px(7));
    auto *name = new QLabel(title);
    name->setStyleSheet(QStringLiteral("color: white; font-weight: 600; background: transparent;"));
    bl->addWidget(name, 1, Qt::AlignTop);
    auto *question = new QToolButton;
    question->setAutoRaise(true);
    question->setText(QStringLiteral("?"));
    question->setToolTip(help);
    question->setAccessibleName(QStringLiteral("Пояснение к разделу"));
    question->setStyleSheet(QStringLiteral("QToolButton { color: %1; background: white; border: none; border-radius: %2px; font-weight: 600; }")
                                .arg(colors::accent.name()).arg(px(8)));
    question->setFixedSize(px(16), px(16));
    connect(question, &QToolButton::clicked, this, [question, help] { QWhatsThis::showText(question->mapToGlobal(QPoint(0, question->height())), help, question); });
    bl->addWidget(question, 0, Qt::AlignVCenter);
    l->addWidget(band);

    auto *body = new QWidget;
    auto *b = new QVBoxLayout(body);
    b->setContentsMargins(0, 0, 0, 0);
    b->setSpacing(px(6));
    for (QWidget *w : blocks)
        b->addWidget(w);
    b->addStretch(1);
    auto *scroll = new QScrollArea; // при очень крупном шрифте страница прокручивается, а не сжимается
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(body);
    l->addWidget(scroll, 1);
    m_pages->addWidget(page);
}

// ---------------------------------------------------------------- Общие

void SettingsDialog::pageGeneral()
{
    auto *v = new QVBoxLayout;
    auto *buttons = new QHBoxLayout;
    auto *file = new QPushButton(QStringLiteral("Связать с файлами .torrent"));
    file->setObjectName(QStringLiteral("setAssocTorrent"));
    auto *magnet = new QPushButton(QStringLiteral("Связать с magnet-ссылками"));
    magnet->setObjectName(QStringLiteral("setAssocMagnet"));
    connect(file, &QPushButton::clicked, this, [this] { associate(true, false); });
    connect(magnet, &QPushButton::clicked, this, [this] { associate(false, true); });
    buttons->addWidget(file);
    buttons->addWidget(magnet);
    buttons->addStretch(1);
    v->addLayout(buttons);
    m_assocState = mutedLabel({});
    m_assocState->setObjectName(QStringLiteral("setAssocState"));
    v->addWidget(m_assocState);
    v->addWidget(check("setCheckAssoc", QStringLiteral("Проверять связь с файлами .torrent при запуске"), &Settings::checkAssociations));
    m_autostart = new QCheckBox(QStringLiteral("Запускать NordTorrent вместе с Windows"));
    m_autostart->setObjectName(QStringLiteral("setAutostart"));
    m_autostart->setChecked(shell::autostartEnabled()); // хранится в самой Windows
    connect(m_autostart, &QCheckBox::toggled, this, &SettingsDialog::changed);
    v->addWidget(m_autostart);
    v->addWidget(check("setStartMin", QStringLiteral("Запускать свёрнутым"), &Settings::startMinimized));

    auto *d = column({check("setNoSleep", QStringLiteral("Не давать компьютеру засыпать, пока идёт загрузка"), &Settings::preventSleep),
                      check("setScan", QStringLiteral("Проверять загруженное антивирусом, который есть в Windows"), &Settings::scanOnDone,
                            QStringLiteral("Если найдена угроза, раздача остановится и программа предупредит вас. Сама она ничего не удаляет.")),
                      check("setMotw", QStringLiteral("Помечать загруженные файлы как полученные из интернета"), &Settings::markOfTheWeb,
                            QStringLiteral("Windows предупредит перед запуском загруженных программ. Содержимое файлов не меняется."))});

    addPage(QStringLiteral("Общие"), QStringLiteral("Связь с Windows: открытие файлов .torrent и magnet-ссылок, автозапуск."),
            {settingsGroup(QStringLiteral("Интеграция с Windows"), v), settingsGroup(QStringLiteral("При загрузке"), d)});
    refreshAssociations();
}

void SettingsDialog::associate(bool torrent, bool magnet)
{
    const QString exe = QCoreApplication::applicationFilePath();
    if (!shell::makeDefault(exe, torrent, magnet)) {
        QMessageBox::warning(this, windowTitle(), QStringLiteral("Windows не разрешила записать сведения о программе."));
        return;
    }
    const bool done = (!torrent || shell::isDefaultFor(QStringLiteral(".torrent"))) && (!magnet || shell::isDefaultFor(QStringLiteral("magnet")));
    if (!done) {
        QMessageBox::information(this, windowTitle(),
                                 QStringLiteral("Для %1 в Windows уже выбрана другая программа. Изменить этот выбор можете только вы.\n\n"
                                                "Сейчас откроются параметры Windows на странице NordTorrent: щёлкните строку «%2» и выберите NordTorrent.")
                                     .arg(torrent ? QStringLiteral("файлов .torrent") : QStringLiteral("magnet-ссылок"), torrent ? QStringLiteral(".torrent") : QStringLiteral("MAGNET")));
        shell::openDefaultAppsSettings();
    }
    refreshAssociations();
}

void SettingsDialog::refreshAssociations()
{
    const auto state = [](const QString &title, const QString &what) {
        return QStringLiteral("%1: %2").arg(title, shell::isDefaultFor(what)  ? QStringLiteral("открывает NordTorrent")
                                                   : shell::hasHandler(what) ? QStringLiteral("открывает другая программа")
                                                                             : QStringLiteral("не связаны ни с одной программой"));
    };
    m_assocState->setText(state(QStringLiteral("Файлы .torrent"), QStringLiteral(".torrent")) + QLatin1Char('\n')
                          + state(QStringLiteral("Magnet-ссылки"), QStringLiteral("magnet")));
}

// ---------------------------------------------------------------- Интерфейс

void SettingsDialog::pageInterface()
{
    auto *tray = new QGridLayout;
    tray->addWidget(check("setCloseTray", QStringLiteral("Закрывать в трей"), &Settings::closeToTray,
                          QStringLiteral("Крестик прячет окно, программа продолжает работать возле часов. Полностью завершает её «Выход»: в меню значка или в меню «Файл».")), 0, 0);
    tray->addWidget(check("setMinTray", QStringLiteral("Сворачивать в трей"), &Settings::minimizeToTray), 0, 1);
    tray->addWidget(check("setTrayAlways", QStringLiteral("Всегда показывать значок"), &Settings::trayAlways), 1, 0);
    tray->addWidget(check("setNotify", QStringLiteral("Сообщать о завершении загрузок"), &Settings::notifyOnComplete), 1, 1);

    const QStringList actions = {QStringLiteral("Показать свойства"), QStringLiteral("Запустить или остановить"), QStringLiteral("Открыть папку"),
                                 QStringLiteral("Показать подробную информацию")};
    auto *click = new SettingsRows;
    click->field(QStringLiteral("Для раздающихся торрентов:"), choice("setClickSeed", &Settings::doubleClickSeed, actions))
        ->field(QStringLiteral("Для загружаемых торрентов:"), choice("setClickDown", &Settings::doubleClickDownload, actions));

    addPage(QStringLiteral("Интерфейс"), QStringLiteral("Вид окна, значок возле часов и то, что происходит при добавлении и двойном щелчке."),
            {settingsGroup(QStringLiteral("Параметры отображения"),
                           column({check("setConfirmRemove", QStringLiteral("Подтверждать удаление торрентов из списка"), &Settings::confirmRemove),
                                   check("setConfirmExit", QStringLiteral("Подтверждать выход из программы"), &Settings::confirmExit),
                                   check("setAlternate", QStringLiteral("Чередовать цвет фона списков"), &Settings::alternateRows),
                                   check("setSpeedTitle", QStringLiteral("Показывать скорость в заголовке окна"), &Settings::speedInTitle)})),
             settingsGroup(QStringLiteral("Системный трей"), tray),
             settingsGroup(QStringLiteral("При добавлении торрентов"),
                           column({check("setShowAdd", QStringLiteral("Показывать окно с файлами внутри торрента"), &Settings::showAddDialog,
                                         QStringLiteral("Если выключить, торрент добавляется сразу: все файлы, в папку по умолчанию.")),
                                   check("setNoStart", QStringLiteral("Не начинать загрузку автоматически"), &Settings::startTasksImmediately, {}, true),
                                   check("setRememberDir", QStringLiteral("Предлагать последнюю выбранную папку"), &Settings::rememberLastDir)})),
             settingsGroup(QStringLiteral("Действия по двойному щелчку"), click)});
}

// ---------------------------------------------------------------- Папки

void SettingsDialog::pageFolders()
{
    auto *files = new QVBoxLayout;
    auto *place = new FolderOption(QStringLiteral("setFolder"), QStringLiteral("Помещать загружаемые файлы в:"));
    place->setToolTip(QStringLiteral("Если не отмечено, используется папка «Загрузки» Windows."));
    connect(place->box(), &QCheckBox::toggled, this, &SettingsDialog::changed);
    connect(place->edit(), &QLineEdit::textChanged, this, &SettingsDialog::changed);
    bind([=](const Settings &s) { place->set(s.downloadDirOn, s.downloadDirOn ? s.downloadDir : QString()); },
         [=](Settings &s) {
             s.downloadDirOn = place->isOn();
             if (place->isOn())
                 s.downloadDir = place->path();
         });
    FolderOption *done = folder("setDone", QStringLiteral("Перемещать завершённые загрузки в:"), &Settings::moveDoneOn, &Settings::moveDoneDir,
                                check("setDoneLabel", QStringLiteral("Добавлять метку к пути"), &Settings::moveDoneLabel,
                                      QStringLiteral("Торрент с меткой «Музыка» окажется в подпапке «Музыка».")));
    QCheckBox *onlyDefault = check("setDoneOnlyDefault", QStringLiteral("Перемещать только из папки загрузок по умолчанию"), &Settings::moveDoneOnlyDefault);
    connect(done->box(), &QCheckBox::toggled, onlyDefault, &QWidget::setEnabled);
    onlyDefault->setEnabled(false);
    files->addWidget(place);
    files->addSpacing(px(4));
    files->addWidget(done);
    auto *sub = new QHBoxLayout;
    sub->setContentsMargins(px(16), 0, 0, 0);
    sub->addWidget(onlyDefault);
    files->addLayout(sub);

    auto *torrents = new QVBoxLayout;
    m_copyDir = folder("setCopy", QStringLiteral("Сохранять в:"), &Settings::torrentCopyOn, &Settings::torrentCopyDir);
    m_copyDoneDir = folder("setCopyDone", QStringLiteral("Перемещать завершённые в:"), &Settings::torrentDoneOn, &Settings::torrentDoneDir);
    FolderOption *watch = folder("setAuto", QStringLiteral("Автоматически загружать .torrent из:"), &Settings::autoLoadOn, &Settings::autoLoadDir,
                                 check("setAutoDelete", QStringLiteral("Удалять загруженные торренты"), &Settings::autoLoadDelete,
                                       QStringLiteral("Иначе обработанные файлы получают окончание «.loaded».")));
    for (QWidget *w : {m_copyDir, m_copyDoneDir, watch}) {
        torrents->addWidget(w);
        torrents->addSpacing(px(4));
    }

    addPage(QStringLiteral("Папки"),
            QStringLiteral("Куда сохранять загрузки и что делать с ними после завершения. Если папка загрузок не указана, используется папка «Загрузки» Windows."),
            {settingsGroup(QStringLiteral("Расположение загруженных файлов"), files), settingsGroup(QStringLiteral("Расположение файлов .torrent"), torrents)});
}

// ---------------------------------------------------------------- Соединение

void SettingsDialog::pageConnection()
{
    // Порт
    auto *port = new QGridLayout;
    port->setColumnStretch(0, 1);
    port->setColumnStretch(1, 1);
    auto *row = new QHBoxLayout;
    auto *portLabel = new QLabel(QStringLiteral("Порт входящих соединений:"));
    QSpinBox *portEdit = number("setPort", &Settings::port, 1, 65535);
    portLabel->setBuddy(portEdit);
    auto *generate = new QPushButton(QStringLiteral("Генерировать"));
    generate->setObjectName(QStringLiteral("setPortRandom"));
    generate->setToolTip(QStringLiteral("Подобрать случайный порт"));
    connect(generate, &QPushButton::clicked, this, [portEdit] { portEdit->setValue(randomListenPort()); });
    row->addWidget(portLabel, 1);
    row->addWidget(portEdit);
    row->addWidget(generate);
    port->addLayout(row, 0, 0, 1, 2);
    port->addWidget(check("setUpnp", QStringLiteral("Переадресация UPnP"), &Settings::upnp, QStringLiteral("Просит роутер открыть порт автоматически.")), 1, 0);
    port->addWidget(check("setRandomPort", QStringLiteral("Случайный порт при запуске"), &Settings::randomPort), 1, 1);
    port->addWidget(check("setNatpmp", QStringLiteral("Переадресация NAT-PMP"), &Settings::natpmp, QStringLiteral("То же для роутеров, которые не знают UPnP.")), 2, 0);
    QString state;
    if (m_stats.listening)
        state = QStringLiteral("Сейчас открыт порт %1. %2").arg(m_stats.listenPort).arg(m_stats.portMapping).trimmed();
    else
        state = m_stats.listenError.isEmpty() ? QStringLiteral("Порт ещё не открыт.") : m_stats.listenError;
    port->addWidget(mutedLabel(state), 3, 0, 1, 2);

    // Прокси
    auto *proxy = new QGridLayout;
    proxy->setHorizontalSpacing(px(8));
    m_proxyType = choice("setProxyType", &Settings::proxyType, {QStringLiteral("(нет)"), QStringLiteral("SOCKS4"), QStringLiteral("SOCKS5"), QStringLiteral("HTTP")});
    m_proxyHost = line("setProxyHost", &Settings::proxyHost);
    QSpinBox *proxyPort = number("setProxyPort", &Settings::proxyPort, 1, 65535);
    QCheckBox *auth = check("setProxyAuth", QStringLiteral("Аутентификация"), &Settings::proxyAuth);
    QLineEdit *user = line("setProxyUser", &Settings::proxyUser);
    QLineEdit *password = line("setProxyPassword", &Settings::proxyPassword);
    password->setEchoMode(QLineEdit::Password);
    password->setToolTip(QStringLiteral("Хранится зашифрованным: прочитать его может только ваша учётная запись Windows."));
    QCheckBox *names = check("setProxyNames", QStringLiteral("Сопоставлять хост-имена через прокси"), &Settings::proxyHostnames,
                             QStringLiteral("Адреса трекеров узнаёт прокси, а не ваш компьютер. SOCKS4 этого не умеет."));
    QCheckBox *peers = check("setProxyPeers", QStringLiteral("Использовать прокси для P2P-соединений"), &Settings::proxyPeers,
                             QStringLiteral("Обмениваться с участниками тоже через прокси. Входящие соединения при этом невозможны."));
    const auto label = [](const QString &text, QWidget *buddy) {
        auto *l = new QLabel(text);
        l->setBuddy(buddy);
        return l;
    };
    QLabel *hostLabel = label(QStringLiteral("Прокси:"), m_proxyHost), *proxyPortLabel = label(QStringLiteral("Порт:"), proxyPort);
    QLabel *userLabel = label(QStringLiteral("Имя:"), user), *passwordLabel = label(QStringLiteral("Пароль:"), password);
    auto *r1 = new QHBoxLayout;
    r1->addWidget(label(QStringLiteral("Тип:"), m_proxyType));
    r1->addWidget(m_proxyType);
    r1->addSpacing(px(8));
    r1->addWidget(hostLabel);
    r1->addWidget(m_proxyHost, 1);
    r1->addWidget(proxyPortLabel);
    r1->addWidget(proxyPort);
    auto *r2 = new QHBoxLayout;
    r2->addWidget(auth);
    r2->addSpacing(px(8));
    r2->addWidget(userLabel);
    r2->addWidget(user, 1);
    r2->addWidget(passwordLabel);
    r2->addWidget(password, 1);
    proxy->addLayout(r1, 0, 0);
    proxy->addLayout(r2, 1, 0);
    proxy->addWidget(names, 2, 0);
    proxy->addWidget(peers, 3, 0);

    QCheckBox *dns = check("setProxyNoDns", QStringLiteral("Запрет всех локальных DNS-запросов"), &Settings::proxyNoLocalDns);
    QCheckBox *leaks = check("setProxyNoLeaks", QStringLiteral("Запрет функций с утечкой идентификационных данных"), &Settings::proxyNoLeaks,
                             QStringLiteral("Не сообщать название программы и адреса компьютера, не искать участников в локальной сети."));
    QCheckBox *strict = check("setProxyStrict", QStringLiteral("Запрет соединений, не поддерживаемых прокси"), &Settings::proxyStrict,
                              QStringLiteral("Обмен с участниками — только через прокси. DHT и трекеры UDP работают лишь через SOCKS5."));
    const auto sync = [=, this] {
        const int type = m_proxyType->currentIndex();
        const bool on = type != Settings::ProxyNone, login = on && auth->isChecked();
        for (QWidget *w : std::initializer_list<QWidget *>{hostLabel, m_proxyHost, proxyPortLabel, proxyPort, auth, names, peers, dns, leaks, strict})
            w->setEnabled(on);
        names->setEnabled(on && type != Settings::ProxySocks4 && !dns->isChecked());
        peers->setEnabled(on && !strict->isChecked());
        userLabel->setEnabled(login);
        user->setEnabled(login);
        passwordLabel->setEnabled(login && type != Settings::ProxySocks4);
        password->setEnabled(login && type != Settings::ProxySocks4);
    };
    connect(m_proxyType, &QComboBox::currentIndexChanged, this, sync);
    for (QCheckBox *c : {auth, dns, strict})
        connect(c, &QCheckBox::toggled, this, sync);
    sync();

    // Сетевое подключение. Запоминаем имя, а не адрес: у VPN адрес каждый раз может быть новым.
    m_bindTo = new QComboBox;
    m_bindTo->setObjectName(QStringLiteral("setBind"));
    m_bindTo->addItem(QStringLiteral("Любое подключение"), QString());
    const QString kAdapter = QStringLiteral("adapter:"), kAddress = QStringLiteral("address:");
    for (const net::Adapter &a : net::adapters())
        m_bindTo->addItem(QStringLiteral("%1%2 — %3").arg(a.vpn ? QStringLiteral("Только VPN: ") : QStringLiteral("Только "), a.name, a.addresses.first()), kAdapter + a.name);
    if (const QString vpn = net::installedVpn(); !vpn.isEmpty() && m_bindTo->findData(kAdapter + vpn) < 0)
        m_bindTo->insertItem(1, QStringLiteral("Только VPN: %1 — сейчас отключён").arg(vpn), kAdapter + vpn);
    connect(m_bindTo, &QComboBox::currentIndexChanged, this, &SettingsDialog::changed);
    bind([=, this](const Settings &s) {
             const QString data = !s.bindAdapter.isEmpty() ? kAdapter + s.bindAdapter : (s.bindAddress.isEmpty() ? QString() : kAddress + s.bindAddress);
             int at = m_bindTo->findData(data);
             if (at < 0) { // сейчас не подключено — сохраняем выбор пользователя
                 m_bindTo->addItem(s.bindAdapter.isEmpty() ? QStringLiteral("Только адрес %1").arg(s.bindAddress)
                                   : s.bindIsVpn           ? QStringLiteral("Только VPN: %1 — сейчас отключён").arg(s.bindAdapter)
                                                           : QStringLiteral("Только %1 — сейчас отключено").arg(s.bindAdapter),
                                   data);
                 at = m_bindTo->count() - 1;
             }
             m_bindTo->setCurrentIndex(at);
         },
         [=, this](Settings &s) {
             const QString data = m_bindTo->currentData().toString();
             s.bindAdapter = data.startsWith(kAdapter) ? data.mid(kAdapter.size()) : QString();
             s.bindAddress = data.startsWith(kAddress) ? data.mid(kAddress.size()) : QString();
             s.bindIsVpn = !s.bindAdapter.isEmpty() && m_bindTo->currentText().startsWith(QStringLiteral("Только VPN"));
         });
    auto *net = new QVBoxLayout;
    auto *netRow = new QHBoxLayout;
    netRow->addWidget(label(QStringLiteral("Работать через:"), m_bindTo));
    netRow->addWidget(m_bindTo, 1);
    net->addLayout(netRow);
    net->addWidget(mutedLabel(QStringLiteral("Выберите здесь VPN, если ваш настоящий адрес не должен увидеть никто. Когда VPN отключится, обмен сразу остановится, а когда вернётся — продолжится.")));

    addPage(QStringLiteral("Соединение"),
            QStringLiteral("Открытый порт увеличивает число участников, с которыми можно обмениваться данными. Если программа не получает входящих соединений, разрешите её в брандмауэре Windows."),
            {settingsGroup(QStringLiteral("Настройки порта"), port), settingsGroup(QStringLiteral("VPN и сетевое подключение"), net),
             settingsGroup(QStringLiteral("Прокси-сервер"), proxy), settingsGroup(QStringLiteral("Конфиденциальность прокси"), column({dns, leaks, strict}))});
}

// ---------------------------------------------------------------- Скорость

void SettingsDialog::pageSpeed()
{
    auto *up = new SettingsRows;
    QCheckBox *seedOnly = check("setSeedOnlyOn", QStringLiteral("Скорость отдачи, если нет загрузок, КБ/с:"), &Settings::seedOnlyLimitOn);
    QSpinBox *seedOnlyUp = kilobytes("setSeedOnlyUp", &Settings::seedOnlyUpLimit);
    connect(seedOnly, &QCheckBox::toggled, seedOnlyUp, &QWidget::setEnabled);
    seedOnlyUp->setEnabled(false);
    up->field(QStringLiteral("Макс. скорость отдачи, КБ/с (0 = неограниченно):"), kilobytes("setUp", &Settings::upLimit))->field(seedOnly, seedOnlyUp);

    auto *down = new SettingsRows;
    down->field(QStringLiteral("Макс. скорость загрузок, КБ/с (0 = неограниченно):"), kilobytes("setDown", &Settings::downLimit));

    auto *opt = column({check("setOverhead", QStringLiteral("Применить ограничение к служебному трафику"), &Settings::limitOverhead),
                        check("setLimitUtp", QStringLiteral("Применить ограничение к uTP-соединениям"), &Settings::limitUtp),
                        check("setStopOnActivity", QStringLiteral("Остановка передач при активности пользователя"), &Settings::stopOnActivity,
                              QStringLiteral("Обмен идёт, только когда вы минуту не трогали мышь и клавиатуру."))});

    auto *conn = new SettingsRows;
    QSpinBox *slots_ = number("setSlots", &Settings::uploadSlots, 0, 1000);
    slots_->setToolTip(QStringLiteral("Скольким участникам одновременно отдаёт один торрент; 0 — без предела"));
    conn->field(QStringLiteral("Максимум соединений:"), number("setMaxConn", &Settings::maxConnections, 10, 5000))
        ->field(QStringLiteral("Максимум присоединённых пиров на один торрент:"), number("setMaxConnTask", &Settings::maxConnectionsPerTask, 2, 2000))
        ->field(QStringLiteral("Слотов отдачи на один торрент:"), slots_)
        ->full(check("setExtraSlots", QStringLiteral("Добавлять слоты, если скорость отдачи < 90%"), &Settings::extraSlots), px(14));

    addPage(QStringLiteral("Скорость"),
            QStringLiteral("Пределы для всей программы. Их можно быстро менять правым щелчком по скорости внизу окна, а для одного торрента — в его меню."),
            {settingsGroup(QStringLiteral("Общее ограничение скорости отдачи"), up), settingsGroup(QStringLiteral("Общее ограничение скорости приёма"), down),
             settingsGroup(QStringLiteral("Общие настройки ограничения скорости"), opt), settingsGroup(QStringLiteral("Соединения"), conn)});
}

// ---------------------------------------------------------------- BitTorrent

void SettingsDialog::pageBitTorrent()
{
    auto *grid = new QGridLayout;
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(1, 1);
    const auto put = [grid](int row, int col, QWidget *w) { grid->addWidget(w, row, col); };
    put(0, 0, check("setDht", QStringLiteral("Включить сеть DHT"), &Settings::dht, QStringLiteral("Поиск участников без трекера.")));
    put(0, 1, check("setScrape", QStringLiteral("Включить scrape-запросы"), &Settings::scrape, QStringLiteral("Узнавать у трекера число участников для торрентов, которые ждут очереди или остановлены.")));
    put(1, 0, check("setDhtNew", QStringLiteral("Вкл. DHT для новых торрентов"), &Settings::dhtNew));
    put(1, 1, check("setPex", QStringLiteral("Включить обмен пирами"), &Settings::pex, QStringLiteral("Участники сообщают друг другу известные адреса.")));
    put(2, 0, check("setLsd", QStringLiteral("Поиск локальных пиров"), &Settings::lsd, QStringLiteral("Поиск участников в вашей домашней сети.")));
    put(2, 1, check("setLimitLocal", QStringLiteral("Лимит скорости локальных пиров"), &Settings::limitLocalPeers, QStringLiteral("Ограничения скорости действуют и в домашней сети.")));
    put(3, 0, check("setUtp", QStringLiteral("Управлять скоростью [uTP]"), &Settings::utp, QStringLiteral("Уступает канал остальным программам, когда сеть загружена.")));
    auto *ip = line("setAnnounceIp", &Settings::announceIp);
    ip->setToolTip(QStringLiteral("Почти всегда нужно оставить пустым: трекер видит адрес сам."));
    auto *ipLabel = new QLabel(QStringLiteral("IP/имя хоста для отчёта трекеру:"));
    ipLabel->setBuddy(ip);
    auto *row = new QHBoxLayout;
    row->addWidget(ipLabel);
    row->addWidget(ip, 1);
    grid->addLayout(row, 4, 0, 1, 2);
    grid->addWidget(mutedLabel(QStringLiteral("В приватных торрентах DHT, обмен пирами и локальный поиск отключены всегда.")), 5, 0, 1, 2);

    auto *crypt = new QHBoxLayout;
    QComboBox *out = choice("setCrypt", &Settings::encryption, {QStringLiteral("Отключено"), QStringLiteral("Включено"), QStringLiteral("Принудительно")});
    out->setToolTip(QStringLiteral("Помогает, если провайдер замедляет торренты. Анонимности не даёт: участники видят ваш адрес."));
    auto *outLabel = new QLabel(QStringLiteral("Исходящие:"));
    outLabel->setBuddy(out);
    crypt->addWidget(outLabel);
    crypt->addWidget(out);
    crypt->addSpacing(px(8));
    crypt->addWidget(check("setPlainIn", QStringLiteral("Разрешить входящие без шифрования"), &Settings::plainIncoming), 1);

    addPage(QStringLiteral("BitTorrent"), QStringLiteral("Способы поиска участников и шифрование протокола."),
            {settingsGroup(QStringLiteral("Возможности BitTorrent"), grid), settingsGroup(QStringLiteral("Шифрование протокола"), crypt)});
}

// ---------------------------------------------------------------- Очерёдность

void SettingsDialog::pageQueue()
{
    auto *queue = new SettingsRows;
    queue->field(QStringLiteral("Максимум активных торрентов (отдач или загрузок):"), number("setMaxActive", &Settings::maxActive, 0, 1000))
        ->field(QStringLiteral("Максимум одновременных загрузок:"), number("setMaxDown", &Settings::maxActiveDownloads, 0, 1000))
        ->field(QStringLiteral("Максимум одновременных раздач (0 = без отдельного предела):"), number("setMaxSeed", &Settings::maxActiveSeeds, 0, 1000))
        ->full(check("setSlow", QStringLiteral("Не считать торренты, которые простаивают больше минуты"), &Settings::ignoreSlow));

    auto *goal = new SettingsRows;
    auto *ratio = new QSpinBox;
    ratio->setObjectName(QStringLiteral("setGoalRatio"));
    ratio->setButtonSymbols(QAbstractSpinBox::NoButtons);
    ratio->setRange(0, 1'000'000);
    ratio->setFixedWidth(px(66));
    connect(ratio, &QSpinBox::valueChanged, this, &SettingsDialog::changed);
    bind([=](const Settings &s) { ratio->setValue(qRound(s.ratioGoal * 100)); }, [=](Settings &s) { s.ratioGoal = ratio->value() / 100.0; });
    goal->field(QStringLiteral("Минимальное соотношение (%):"), ratio)
        ->field(QStringLiteral("Минимальное время раздачи (мин):"), number("setGoalTime", &Settings::seedTimeGoalMin, 0, 60 * 24 * 365))
        ->field(QStringLiteral("Минимум доступных раздач:"), number("setGoalSeeds", &Settings::seedsGoal, 0, 100000))
        ->full(check("setSeedsFirst", QStringLiteral("Приоритет раздач перед загрузками"), &Settings::seedsFirst))
        ->full(mutedLabel(QStringLiteral("Цель достигнута, когда выполнены все условия. Ноль — условие не учитывается.")));

    auto *then = new SettingsRows;
    QCheckBox *limit = check("setGoalLimitOn", QStringLiteral("Ограничивать скорость отдачи, КБ/с [0 = стоп]:"), &Settings::goalLimitOn,
                             QStringLiteral("Если не отмечено, раздача продолжается, но уступает место в очереди остальным."));
    QSpinBox *value = kilobytes("setGoalLimit", &Settings::goalUpLimit);
    connect(limit, &QCheckBox::toggled, value, &QWidget::setEnabled);
    value->setEnabled(false);
    then->field(limit, value);

    addPage(QStringLiteral("Очерёдность"), QStringLiteral("Сколько торрентов работает одновременно и когда раздачу можно считать законченной. Для отдельного торрента цель меняется в его свойствах."),
            {settingsGroup(QStringLiteral("Настройка очерёдности"), queue), settingsGroup(QStringLiteral("Цель раздачи (по умолчанию)"), goal),
             settingsGroup(QStringLiteral("По достижении цели раздачи"), then)});
}

// ---------------------------------------------------------------- Применение

bool SettingsDialog::refuse(Page page, QWidget *field, const QString &why)
{
    openPage(page);
    if (field)
        field->setFocus();
    QMessageBox::warning(this, windowTitle(), why);
    return false;
}

bool SettingsDialog::apply()
{
    for (FolderOption *f : m_pages->findChildren<FolderOption *>())
        if (f->isOn() && !QDir::isAbsolutePath(f->path()))
            return refuse(Folders, f->edit(), QStringLiteral("«%1» Укажите полный путь к папке, например D:\\Загрузки, или снимите галочку.").arg(f->box()->text()));
    if (m_copyDoneDir->isOn() && !m_copyDir->isOn())
        return refuse(Folders, m_copyDir->box(), QStringLiteral("Чтобы переносить файлы .torrent завершённых загрузок, включите и их сохранение: «Сохранять в»."));
    if (m_proxyType->currentIndex() != Settings::ProxyNone && m_proxyHost->text().trimmed().isEmpty())
        return refuse(Connection, m_proxyHost, QStringLiteral("Укажите адрес прокси-сервера или выберите тип «(нет)»."));
    for (QLineEdit *e : {m_runDone, m_runState}) {
        const QStringList parts = QProcess::splitCommand(e->text().trimmed());
        if (!parts.isEmpty() && !(QFileInfo(parts.first()).isAbsolute() && QFileInfo(parts.first()).isFile()))
            return refuse(Programs, e, QStringLiteral("Программа не найдена. Укажите полный путь в кавычках, например \"C:\\Программы\\имя.exe\" \"%D\"."));
    }

    if (m_autostart->isChecked() != shell::autostartEnabled())
        shell::setAutostart(m_autostart->isChecked(), QCoreApplication::applicationFilePath());
    Settings s = m_initial;
    for (const Binding &b : std::as_const(m_bindings))
        b.store(s);
    m_initial = s;
    emit applied(s);
    return true;
}

} // namespace nord::ui
