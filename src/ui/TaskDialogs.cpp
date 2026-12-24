#include "ui/TaskDialogs.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <cmath>

#include "core/Format.h"
#include "ui/Theme.h"

namespace nord::ui {

static void colorize(QLabel *l, const QColor &c)
{
    QPalette p = l->palette();
    p.setColor(QPalette::WindowText, c);
    l->setPalette(p);
}

static QGroupBox *group(const QString &title, QLayout *layout)
{
    auto *g = new QGroupBox(title);
    layout->setContentsMargins(px(10), px(6), px(10), px(8));
    g->setLayout(layout);
    return g;
}

// ---------------------------------------------------------------- Скорость

LimitsDialog::LimitsDialog(const QString &what, int down, int up, QWidget *parent)
    : BaseDialog(QStringLiteral("Ограничить скорость"), parent), m_down(new RateSpin), m_up(new RateSpin)
{
    setObjectName(QStringLiteral("limitsDialog"));
    setAttribute(Qt::WA_DeleteOnClose);
    auto *l = new QVBoxLayout(this);
    auto *title = new QLabel(what);
    title->setTextFormat(Qt::PlainText);
    title->setWordWrap(true);
    l->addWidget(title);
    auto *f = new QFormLayout;
    m_down->setObjectName(QStringLiteral("limitDown"));
    m_up->setObjectName(QStringLiteral("limitUp"));
    m_down->setBytesPerSec(down);
    m_up->setBytesPerSec(up);
    f->addRow(QStringLiteral("Макс. скорость приёма:"), m_down);
    f->addRow(QStringLiteral("Макс. скорость отдачи:"), m_up);
    l->addLayout(f);
    l->addWidget(mutedLabel(QStringLiteral("Общий лимит программы продолжает действовать.")));
    auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    box->button(QDialogButtonBox::Ok)->setObjectName(QStringLiteral("limitsOk"));
    l->addWidget(box);
    connect(box, &QDialogButtonBox::accepted, this, [this] {
        emit chosen(m_down->bytesPerSec(), m_up->bytesPerSec());
        accept();
    });
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    setMinimumWidth(px(360));
}

// ---------------------------------------------------------------- Свойства

PropertiesDialog::PropertiesDialog(const QString &name, bool isPrivate, const TorrentOptions &options, QWidget *parent)
    : BaseDialog(QStringLiteral("%1 — Свойства торрента").arg(name), parent), m_private(isPrivate), m_before(options), m_tabs(new QTabWidget)
{
    setObjectName(QStringLiteral("propertiesDialog"));
    setAttribute(Qt::WA_DeleteOnClose);
    auto *l = new QVBoxLayout(this);
    m_tabs->setObjectName(QStringLiteral("propertiesTabs"));
    m_tabs->addTab(pageGeneral(options), QStringLiteral("Общие"));
    m_tabs->addTab(pageAdvanced(options), QStringLiteral("Дополнительно"));
    l->addWidget(m_tabs, 1);
    auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    box->button(QDialogButtonBox::Ok)->setObjectName(QStringLiteral("propertiesOk"));
    l->addWidget(box);
    connect(box, &QDialogButtonBox::accepted, this, [this] { if (save()) accept(); });
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    resizeToFit(px(440), px(590));
}

void PropertiesDialog::openPage(Page p) { m_tabs->setCurrentIndex(int(p)); }

QString programHelp(bool onStateChange)
{
    QStringList l = {QStringLiteral("%F — имя загруженного файла (для торрентов с одним файлом)"), QStringLiteral("%D — папка с сохранёнными файлами"),
                     QStringLiteral("%N — название торрента")};
    if (onStateChange)
        l << QStringLiteral("%P — предыдущее состояние торрента");
    l << QStringLiteral("%S — состояние торрента") << QStringLiteral("%L — метка") << QStringLiteral("%T — трекер")
      << QStringLiteral("%M — строка состояния (столбец «Состояние»)") << QStringLiteral("%I — хеш в hex-формате")
      << QStringLiteral("%K — вид торрента (single|multi)") << QString()
      << QStringLiteral("Состояние — это сочетание из: начато=1, проверка=2, проверено=8, ошибка=16, приостановлено=32, авто=64, загружено=128.") << QString()
      << QStringLiteral("Сами загруженные файлы NordTorrent не запускает никогда.");
    return l.join(QLatin1Char('\n'));
}

// Поле для числа без стрелок, выровненное по правому краю группы.
static QSpinBox *number(QGridLayout *grid, const char *name, const QString &title, int max, int value)
{
    auto *s = new QSpinBox;
    s->setObjectName(QLatin1String(name));
    s->setRange(0, max);
    s->setButtonSymbols(QAbstractSpinBox::NoButtons);
    s->setValue(value);
    s->setFixedWidth(px(74));
    const int row = grid->rowCount();
    auto *label = new QLabel(title);
    label->setBuddy(s);
    grid->addWidget(label, row, 0);
    grid->addWidget(s, row, 1);
    return s;
}

QWidget *PropertiesDialog::pageGeneral(const TorrentOptions &o)
{
    auto *page = new QWidget;
    auto *l = new QVBoxLayout(page);
    l->setSpacing(px(6));

    auto *tr = new QVBoxLayout;
    m_trackers = new QPlainTextEdit;
    m_trackers->setObjectName(QStringLiteral("propertiesTrackers"));
    m_trackers->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_trackers->setTabChangesFocus(true);
    m_trackers->setEnabled(false); // до прихода списка от движка
    m_trackers->setMinimumHeight(fontMetrics().height() * 5);
    tr->addWidget(m_trackers, 1);
    m_trackerHint = mutedLabel({});
    m_trackerHint->setObjectName(QStringLiteral("propertiesTrackerHint"));
    tr->addWidget(m_trackerHint);
    l->addWidget(group(QStringLiteral("Трекеры (разделять пустой строкой)"), tr), 1);
    connect(m_trackers, &QPlainTextEdit::textChanged, this, &PropertiesDialog::checkText);

    const auto grid = [] {
        auto *g = new QGridLayout;
        g->setColumnStretch(0, 1);
        g->setVerticalSpacing(px(5));
        return g;
    };
    const auto kb = [](int bytes) { return (bytes + 1023) / 1024; };
    auto *speed = grid();
    m_up = number(speed, "propertiesUp", QStringLiteral("Макс. скорость отдачи, КБ/с (0 = по умолчанию):"), 2'000'000, kb(o.upLimit));
    m_down = number(speed, "propertiesDown", QStringLiteral("Макс. скорость приёма, КБ/с (0 = по умолчанию):"), 2'000'000, kb(o.downLimit));
    m_uploads = number(speed, "propertiesSlots", QStringLiteral("Слотов отдачи (0 = по умолчанию):"), 1000, o.uploadSlots);
    l->addWidget(group(QStringLiteral("Настройки скорости"), speed));

    auto *goal = grid();
    m_override = new QCheckBox(QStringLiteral("Переопределить настройки"));
    m_override->setObjectName(QStringLiteral("propertiesOverride"));
    m_override->setToolTip(QStringLiteral("Раздача остановится, когда выполнены все условия. Ноль — условие не учитывается."));
    m_override->setChecked(o.ownGoal);
    goal->addWidget(m_override, 0, 0, 1, 2);
    m_ratio = number(goal, "propertiesRatio", QStringLiteral("Минимальное соотношение (%):"), 1'000'000, int(std::lround(o.ratioGoal * 100)));
    m_time = number(goal, "propertiesTime", QStringLiteral("Минимальное время раздачи (мин):"), 60 * 24 * 365, o.seedTimeGoalMin);
    m_goalSeeds = number(goal, "propertiesGoalSeeds", QStringLiteral("Минимум доступных раздач:"), 100000, o.seedsGoal);
    const auto sync = [this](bool on) {
        for (QWidget *w : {m_ratio, m_time, m_goalSeeds})
            w->setEnabled(on);
    };
    sync(o.ownGoal);
    connect(m_override, &QCheckBox::toggled, this, sync);
    l->addWidget(group(QStringLiteral("Цель раздачи"), goal));

    auto *other = new QGridLayout;
    const auto flag = [](const char *name, const QString &text, bool on, const QString &hint) {
        auto *c = new QCheckBox(text);
        c->setObjectName(QLatin1String(name));
        c->setChecked(on);
        c->setToolTip(hint);
        return c;
    };
    m_superSeed = flag("propertiesSuperSeed", QStringLiteral("Супер-сид"), o.superSeed,
                       QStringLiteral("Для первой раздачи новых файлов: каждая часть отдаётся по возможности только один раз"));
    m_dht = flag("propertiesDht", QStringLiteral("Вкл. DHT"), o.dht && !m_private, QStringLiteral("Поиск участников без трекера"));
    m_pex = flag("propertiesPex", QStringLiteral("Обмен пирами"), o.pex && !m_private, QStringLiteral("Участники сообщают друг другу известные адреса"));
    m_lsd = flag("propertiesLsd", QStringLiteral("Поиск локальных пиров"), o.lsd && !m_private, QStringLiteral("Поиск участников в вашей домашней сети"));
    other->addWidget(m_superSeed, 0, 0);
    other->addWidget(m_pex, 0, 1);
    other->addWidget(m_dht, 1, 0);
    other->addWidget(m_lsd, 1, 1);
    if (m_private) {
        for (QCheckBox *c : {m_dht, m_pex, m_lsd})
            c->setEnabled(false);
        other->addWidget(mutedLabel(QStringLiteral("Торрент приватный: участников сообщает только трекер.")), 2, 0, 1, 2);
    }
    l->addWidget(group(QStringLiteral("Другие настройки"), other));
    return page;
}

QWidget *PropertiesDialog::pageAdvanced(const TorrentOptions &o)
{
    auto *page = new QWidget;
    auto *l = new QVBoxLayout(page);
    l->setSpacing(px(6));

    auto *seeds = new QVBoxLayout;
    m_seeds = new QPlainTextEdit;
    m_seeds->setObjectName(QStringLiteral("propertiesWebSeeds"));
    m_seeds->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_seeds->setTabChangesFocus(true);
    m_seeds->setEnabled(false);
    m_seeds->setMinimumHeight(fontMetrics().height() * 4);
    seeds->addWidget(m_seeds);
    m_seedHint = mutedLabel(QStringLiteral("Обычные веб-серверы, где лежат те же файлы. По одному адресу на строку."));
    seeds->addWidget(m_seedHint);
    l->addWidget(group(QStringLiteral("Веб-сиды"), seeds), 1);
    connect(m_seeds, &QPlainTextEdit::textChanged, this, &PropertiesDialog::checkText);

    auto *run = new QVBoxLayout;
    run->addWidget(new QLabel(QStringLiteral("Выполнить по окончании загрузки:")));
    auto *row = new QHBoxLayout;
    m_run = new QComboBox;
    m_run->setObjectName(QStringLiteral("propertiesRun"));
    m_run->setEditable(true);
    m_run->setInsertPolicy(QComboBox::NoInsert);
    m_run->setEditText(o.runOnDone);
    m_run->lineEdit()->setPlaceholderText(QStringLiteral("\"C:\\Программа\\имя.exe\" \"%D\""));
    auto *browse = new QToolButton;
    browse->setText(QStringLiteral("…"));
    browse->setToolTip(QStringLiteral("Выбрать программу"));
    browse->setFixedSize(px(30), m_run->sizeHint().height());
    row->addWidget(m_run, 1);
    row->addWidget(browse);
    run->addLayout(row);
    connect(browse, &QToolButton::clicked, this, [this] {
        const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Какую программу запускать"), {}, QStringLiteral("Программы (*.exe *.bat *.cmd);;Все файлы (*)"));
        if (!f.isEmpty())
            m_run->setEditText(QLatin1Char('"') + QDir::toNativeSeparators(f) + QStringLiteral("\" \"%D\""));
    });
    auto *help = new QLabel(QStringLiteral("Допустимы команды:\n") + programHelp(false));
    help->setWordWrap(true);
    run->addWidget(help);
    l->addWidget(group(QStringLiteral("Настройка выполнения различных команд (программ)"), run));
    return page;
}

void PropertiesDialog::setSources(const QVector<TrackerEntry> &trackers, const QStringList &webSeeds)
{
    m_trackersBefore = trackersToText(trackers);
    m_seedsBefore = webSeeds.join(QLatin1Char('\n'));
    m_trackers->setPlainText(m_trackersBefore);
    m_seeds->setPlainText(m_seedsBefore);
    m_trackers->setEnabled(true);
    m_seeds->setEnabled(true);
    m_sourcesKnown = true;
    checkText();
}

void PropertiesDialog::checkText()
{
    const auto show = [](QLabel *hint, const QStringList &bad, const QString &normal) {
        hint->setText(bad.isEmpty() ? normal : QStringLiteral("Не похоже на адрес: %1").arg(bad.first().left(70)));
        colorize(hint, bad.isEmpty() ? colors::textMuted : colors::error);
    };
    QStringList badTrackers, badSeeds;
    parseTrackers(m_trackers->toPlainText(), &badTrackers);
    parseWebSeeds(m_seeds->toPlainText(), &badSeeds);
    show(m_trackerHint, badTrackers,
         m_private ? QStringLiteral("В адресах может быть ваш личный ключ — не публикуйте их.") : QStringLiteral("Опрашиваются все трекеры из списка."));
    show(m_seedHint, badSeeds, QStringLiteral("Обычные веб-серверы, где лежат те же файлы. По одному адресу на строку."));
}

bool PropertiesDialog::save()
{
    Values v;
    QStringList badTrackers, badSeeds;
    v.trackers = parseTrackers(m_trackers->toPlainText(), &badTrackers);
    v.webSeeds = parseWebSeeds(m_seeds->toPlainText(), &badSeeds);
    if (!badTrackers.isEmpty() || (m_sourcesKnown && m_private && v.trackers.isEmpty())) {
        openPage(General);
        m_trackers->setFocus();
        if (badTrackers.isEmpty())
            QMessageBox::warning(this, windowTitle(), QStringLiteral("Приватному торренту нужен хотя бы один трекер."));
        return false;
    }
    if (!badSeeds.isEmpty()) {
        openPage(Advanced);
        m_seeds->setFocus();
        return false;
    }
    v.trackersChanged = m_sourcesKnown && m_trackers->toPlainText().trimmed() != m_trackersBefore.trimmed();
    v.webSeedsChanged = m_sourcesKnown && m_seeds->toPlainText().trimmed() != m_seedsBefore.trimmed();

    TorrentOptions &o = v.options;
    o = m_before;
    o.upLimit = m_up->value() * 1024;
    o.downLimit = m_down->value() * 1024;
    o.uploadSlots = m_uploads->value();
    o.ownGoal = m_override->isChecked();
    o.ratioGoal = m_ratio->value() / 100.0;
    o.seedTimeGoalMin = m_time->value();
    o.seedsGoal = m_goalSeeds->value();
    o.superSeed = m_superSeed->isChecked();
    if (!m_private) {
        o.dht = m_dht->isChecked();
        o.pex = m_pex->isChecked();
        o.lsd = m_lsd->isChecked();
    }
    o.runOnDone = m_run->currentText().trimmed();
    emit saved(v);
    return true;
}

// ---------------------------------------------------------------- Удаление с данными

DeleteDataDialog::DeleteDataDialog(const DeletePlan &plan, bool hasTorrentCopies, QWidget *parent)
    : BaseDialog(QStringLiteral("Удалить торрент вместе с файлами"), parent), m_plan(plan)
{
    setObjectName(QStringLiteral("deleteDialog"));
    setAttribute(Qt::WA_DeleteOnClose);
    auto *l = new QVBoxLayout(this);
    l->setSpacing(px(7));

    const qsizetype n = plan.items.size();
    l->addWidget(headline(n == 1 ? QStringLiteral("Удалить «%1» и загруженные файлы?").arg(plan.items.first().name)
                                 : QStringLiteral("Удалить %1 и загруженные файлы?").arg(fmt::plural(n, "торрент", "торрента", "торрентов"))));
    auto *summary = new QLabel(plan.fileCount > 0
        ? QStringLiteral("Будет удалено: %1, %2").arg(fmt::plural(plan.fileCount, "файл", "файла", "файлов"), fmt::bytes(plan.totalSize))
        : QStringLiteral("Файлов этого торрента на диске нет — он просто исчезнет из списка."));
    summary->setObjectName(QStringLiteral("deleteSummary"));
    QFont f = summary->font();
    f.setWeight(QFont::DemiBold);
    summary->setFont(f);
    l->addWidget(summary);

    auto *list = new QListWidget;
    list->setObjectName(QStringLiteral("deleteList"));
    list->setSelectionMode(QAbstractItemView::NoSelection);
    constexpr int kShown = 500;
    int shown = 0;
    for (const DeletePlan::Item &item : plan.items)
        for (const QString &rel : item.files) {
            if (++shown > kShown)
                break;
            list->addItem(QDir::toNativeSeparators(QDir(item.savePath).filePath(rel)));
        }
    if (plan.fileCount > kShown)
        list->addItem(QStringLiteral("… и ещё %1").arg(plan.fileCount - kShown));
    list->setMinimumHeight(px(110));
    list->setVisible(plan.fileCount > 0);
    l->addWidget(list, 1);

    const auto warn = [&](const char *name, const QString &text, const QColor &c) {
        auto *w = new QLabel(text);
        w->setObjectName(QLatin1String(name));
        w->setTextFormat(Qt::PlainText);
        w->setWordWrap(true);
        colorize(w, c);
        l->addWidget(w);
    };
    const auto stay = [](qsizetype count) {
        return fmt::pluralWord(count, "Останется", "Останутся", "Останутся") + QStringLiteral(" на месте ") + fmt::plural(count, "файл", "файла", "файлов");
    };
    bool own = false;
    for (const DeletePlan::Item &item : plan.items)
        own |= item.ownContent && !item.files.isEmpty();
    if (own)
        warn("deleteOwn", QStringLiteral("Внимание: это ваши исходные файлы, из которых создана раздача."), colors::error);
    if (!plan.sharedFiles.isEmpty())
        warn("deleteShared", QStringLiteral("%1: %2 использует ещё и «%3»%4.")
                                 .arg(stay(plan.sharedFiles.size()), fmt::pluralWord(plan.sharedFiles.size(), "его", "их", "их"), plan.sharedWith.value(0), plan.sharedWith.size() > 1 ? QStringLiteral(" и другие") : QString()),
             colors::warning);
    if (!plan.foreignFiles.isEmpty())
        warn("deleteForeign", (plan.foreignFiles.size() == 1 ? QStringLiteral("%1 с совпадающим именем: он лежал здесь раньше и к торренту не относится.")
                                                               : QStringLiteral("%1 с совпадающими именами: они лежали здесь раньше и к торренту не относятся."))
                                  .arg(stay(plan.foreignFiles.size())), colors::warning);
    if (!plan.unsafeFiles.isEmpty())
        warn("deleteUnsafe", QStringLiteral("%1: путь ведёт через ссылку за пределы папки.").arg(stay(plan.unsafeFiles.size())), colors::warning);

    m_copies = new QCheckBox(QStringLiteral("Удалить и сохранённый файл .torrent"));
    m_copies->setObjectName(QStringLiteral("deleteCopies"));
    m_copies->setVisible(hasTorrentCopies);
    l->addWidget(m_copies);
    m_forever = new QCheckBox(QStringLiteral("Удалить безвозвратно, минуя корзину"));
    m_forever->setObjectName(QStringLiteral("deleteForever"));
    m_forever->setVisible(plan.fileCount > 0);
    l->addWidget(m_forever);

    auto *box = new QDialogButtonBox;
    m_ok = box->addButton(QString(), QDialogButtonBox::AcceptRole);
    m_ok->setObjectName(QStringLiteral("deleteOk"));
    m_ok->setAutoDefault(false);
    auto *cancel = box->addButton(QDialogButtonBox::Cancel);
    cancel->setObjectName(QStringLiteral("deleteCancel"));
    cancel->setDefault(true);
    l->addWidget(box);
    const auto caption = [this] {
        m_ok->setText(m_plan.fileCount == 0 ? QStringLiteral("Убрать из списка")
                      : m_forever->isChecked() ? QStringLiteral("Удалить навсегда")
                                               : QStringLiteral("Удалить в корзину"));
    };
    caption();
    connect(m_forever, &QCheckBox::toggled, this, caption);
    connect(box, &QDialogButtonBox::accepted, this, [this] {
        emit confirmed(m_plan, !m_forever->isChecked(), m_copies->isChecked());
        accept();
    });
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    resizeToFit(px(540), plan.fileCount > 0 ? px(370) : px(150));
    cancel->setFocus();
}

} // namespace nord::ui
