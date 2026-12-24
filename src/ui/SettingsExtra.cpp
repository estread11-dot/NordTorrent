// Окно настроек: лимит трафика, планировщик, воспроизведение, метки и «Дополнительно».
#include "ui/SettingsDialog.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QStackedLayout>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "core/Advanced.h"
#include "core/Engine.h"
#include "core/Format.h"
#include "ui/ScheduleGrid.h"
#include "ui/SettingsRows.h"
#include "ui/TaskDialogs.h"
#include "ui/Theme.h"

namespace nord::ui {

// Список из двух столбцов, как в разделе «Метка».
static QTreeWidget *pairs(const char *name, const QStringList &titles, int rows)
{
    auto *t = new QTreeWidget;
    t->setObjectName(QLatin1String(name));
    t->setHeaderLabels(titles);
    t->setRootIsDecorated(false);
    t->setUniformRowHeights(true);
    t->setAllColumnsShowFocus(true);
    t->header()->setSectionResizeMode(0, QHeaderView::Interactive);
    t->header()->resizeSection(0, px(110));
    t->setMinimumHeight((t->fontMetrics().height() + px(4)) * rows + px(26));
    return t;
}

static QToolButton *small(const char *name, const QString &text, const QString &tip)
{
    auto *b = new QToolButton;
    b->setObjectName(QLatin1String(name));
    b->setText(text);
    b->setToolTip(tip);
    b->setFixedSize(px(24), px(22));
    return b;
}

// ---------------------------------------------------------------- Лимит трафика

void SettingsDialog::pageTraffic()
{
    QCheckBox *on = check("setCapOn", QStringLiteral("Ограничивать трафик"), &Settings::trafficCapOn,
                          QStringLiteral("Когда лимит исчерпан, обмен останавливается до тех пор, пока старые дни не выйдут из учёта."));

    auto *grid = new QGridLayout;
    grid->setColumnStretch(0, 1);
    grid->addWidget(new QLabel(QStringLiteral("Ограничение передачи:")), 0, 0);
    grid->addWidget(number("setCapValue", &Settings::trafficCapValue, 1, 1'000'000), 0, 1);
    grid->addWidget(choice("setCapUnit", &Settings::trafficCapUnit, {QStringLiteral("МБ"), QStringLiteral("ГБ"), QStringLiteral("ТБ")}), 0, 2);
    grid->addWidget(new QLabel(QStringLiteral("Период (дни):")), 1, 0);
    m_capDays = new QComboBox;
    m_capDays->setObjectName(QStringLiteral("setCapDays"));
    for (int d : {1, 2, 3, 5, 7, 10, 14, 15, 20, 21, 28, 30, 31, 60, 90})
        m_capDays->addItem(QString::number(d), d);
    connect(m_capDays, &QComboBox::currentIndexChanged, this, [this] {
        changed();
        showTraffic(m_stats);
    });
    bind([this](const Settings &s) {
             if (m_capDays->findData(s.trafficCapDays) < 0)
                 m_capDays->addItem(QString::number(s.trafficCapDays), s.trafficCapDays);
             m_capDays->setCurrentIndex(m_capDays->findData(s.trafficCapDays));
         },
         [this](Settings &s) { s.trafficCapDays = m_capDays->currentData().toInt(); });
    grid->addWidget(m_capDays, 1, 2);
    grid->addWidget(new QLabel(QStringLiteral("Тип ограничения:")), 2, 0);
    auto *kinds = new QButtonGroup(this);
    const QString names[] = {QStringLiteral("Отдача"), QStringLiteral("Загрузка"), QStringLiteral("Отдача + загрузка")};
    for (int i = 0; i < 3; ++i) {
        auto *r = new QRadioButton(names[i]);
        r->setObjectName(QStringLiteral("setCapKind%1").arg(i));
        kinds->addButton(r, i);
        auto *line = new QHBoxLayout;
        line->setContentsMargins(px(6), 0, 0, 0);
        line->addWidget(r);
        grid->addLayout(line, 3 + i, 0, 1, 3);
    }
    connect(kinds, &QButtonGroup::idClicked, this, &SettingsDialog::changed);
    bind([=](const Settings &s) { kinds->button(s.trafficCapKind)->setChecked(true); }, [=](Settings &s) { s.trafficCapKind = kinds->checkedId(); });
    QGroupBox *limits = settingsGroup(QStringLiteral("Установки ограничения"), grid);
    connect(on, &QCheckBox::toggled, limits, &QWidget::setEnabled);
    limits->setEnabled(false);

    auto *history = new QGridLayout;
    history->setColumnStretch(1, 1);
    history->setHorizontalSpacing(px(60));
    int row = 0;
    for (const char *name : {"Отдано:", "Загружено:", "Отдано + принято:", "Период:"}) {
        auto *v = new QLabel;
        v->setObjectName(QStringLiteral("setTraffic%1").arg(row));
        history->addWidget(new QLabel(QString::fromUtf8(name)), row, 0);
        history->addWidget(v, row++, 1);
        m_traffic << v;
    }
    auto *reset = new QPushButton(QStringLiteral("Обнулить"));
    reset->setObjectName(QStringLiteral("setTrafficReset"));
    history->addWidget(reset, row, 0, Qt::AlignLeft);
    connect(reset, &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, windowTitle(), QStringLiteral("Обнулить историю трафика? Учёт начнётся заново с этой минуты.")) == QMessageBox::Yes)
            m_engine->post([](Engine &e) { e.resetTraffic(); });
    });
    connect(m_engine, &Engine::statsUpdated, this, &SettingsDialog::showTraffic);

    addPage(QStringLiteral("Лимит трафика"), QStringLiteral("Для тарифов, где объём интернета ограничен. Считается весь трафик программы вместе со служебным."),
            {on, limits, settingsGroup(QStringLiteral("История использования за указанный период"), history)});
}

void SettingsDialog::showTraffic(const SessionStats &s)
{
    m_stats = s;
    const int days = m_capDays->currentData().toInt();
    qint64 down = 0, up = 0;
    for (auto it = s.days.lowerBound(QDate::currentDate().toJulianDay() - days + 1); it != s.days.end(); ++it) {
        down += it->first;
        up += it->second;
    }
    const QStringList text = {fmt::bytes(up), fmt::bytes(down), fmt::bytes(up + down),
                              days == 1 ? QStringLiteral("сегодня") : QStringLiteral("последние %1 дн.").arg(days)};
    for (int i = 0; i < text.size() && i < m_traffic.size(); ++i)
        m_traffic[i]->setText(text[i]);
}

// ---------------------------------------------------------------- Планировщик

void SettingsDialog::pageScheduler()
{
    QCheckBox *on = check("setPlanOn", QStringLiteral("Включить планировщик"), &Settings::planOn);

    auto *plan = new QVBoxLayout;
    auto *grid = new ScheduleGrid;
    connect(grid, &ScheduleGrid::changed, this, &SettingsDialog::changed);
    bind([=](const Settings &s) { grid->setValue(s.planGrid); }, [=](Settings &s) { s.planGrid = grid->value(); });
    auto *under = mutedLabel({});
    under->setObjectName(QStringLiteral("setPlanHint"));
    const QString usual = QStringLiteral("Щелчок меняет режим часа, щелчок по дню — всего дня. Можно закрашивать, не отпуская кнопку.");
    under->setText(usual);
    under->setMinimumHeight(fontMetrics().height() * 2);
    under->setAlignment(Qt::AlignTop);
    connect(grid, &ScheduleGrid::hovered, under, [=](const QString &t) { under->setText(t.isEmpty() ? usual : t); });
    auto *legend = new QHBoxLayout;
    legend->addStretch(1);
    legend->addWidget(new ScheduleLegend);
    plan->addWidget(grid);
    plan->addWidget(under);
    plan->addLayout(legend);
    QGroupBox *planBox = settingsGroup(QStringLiteral("График планировщика"), plan);

    auto *limits = new QGridLayout;
    limits->setHorizontalSpacing(px(10));
    limits->addWidget(new QLabel(QStringLiteral("Ограничение отдачи, КБ/с:")), 0, 0);
    limits->addWidget(kilobytes("setPlanUp", &Settings::planUpLimit), 0, 1);
    limits->addWidget(new QLabel(QStringLiteral("Ограничение приёма, КБ/с:")), 1, 0);
    limits->addWidget(kilobytes("setPlanDown", &Settings::planDownLimit), 1, 1);
    limits->addWidget(check("setPlanNoDht", QStringLiteral("Выключать DHT при остановке"), &Settings::planNoDht), 0, 2);
    limits->setColumnStretch(2, 1);
    QGroupBox *limitBox = settingsGroup(QStringLiteral("Настройки планировщика"), limits);
    for (QWidget *w : {planBox, limitBox}) {
        connect(on, &QCheckBox::toggled, w, &QWidget::setEnabled);
        w->setEnabled(false);
    }

    addPage(QStringLiteral("Планировщик"),
            QStringLiteral("Что разрешено в каждый час недели. «Ограничение» включает пределы скорости, указанные ниже. Торренты, запущенные принудительно, расписанию не подчиняются."),
            {on, planBox, limitBox});
}

// ---------------------------------------------------------------- Воспроизведение

void SettingsDialog::pagePlayback()
{
    m_player = new QComboBox;
    m_player->setObjectName(QStringLiteral("setPlayer"));
    m_player->addItem(QStringLiteral("Встроенный плеер NordTorrent"), QString());
    m_player->addItem(QStringLiteral("Программа, выбранная в Windows"), Settings::kSystemPlayer);
    const auto offer = [this](const QString &title, const QString &path) {
        if (QFileInfo(path).isFile())
            m_player->addItem(title, QDir::toNativeSeparators(path));
    };
    const QString files = qEnvironmentVariable("ProgramFiles"), files86 = qEnvironmentVariable("ProgramFiles(x86)");
    offer(QStringLiteral("VLC"), files + QStringLiteral("/VideoLAN/VLC/vlc.exe"));
    offer(QStringLiteral("VLC"), files86 + QStringLiteral("/VideoLAN/VLC/vlc.exe"));
    offer(QStringLiteral("Windows Media Player"), files + QStringLiteral("/Windows Media Player/wmplayer.exe"));
    m_player->addItem(QStringLiteral("Обзор…"), QStringLiteral("*"));
    const auto select = [this](const QString &path) {
        int at = m_player->findData(path);
        if (at < 0) {
            at = m_player->count() - 1;
            m_player->insertItem(at, path, path);
        }
        m_player->setCurrentIndex(at);
    };
    connect(m_player, &QComboBox::currentIndexChanged, this, &SettingsDialog::changed);
    const auto last = std::make_shared<QString>(); // куда вернуться, если в «Обзоре» передумали
    connect(m_player, &QComboBox::currentIndexChanged, this, [this, last](int at) {
        if (const QString path = m_player->itemData(at).toString(); path != QLatin1String("*"))
            *last = path;
    });
    connect(m_player, &QComboBox::activated, this, [this, select, last](int at) {
        if (m_player->itemData(at).toString() != QLatin1String("*"))
            return;
        const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Выберите программу"), qEnvironmentVariable("ProgramFiles"), QStringLiteral("Программы (*.exe)"));
        select(path.isEmpty() ? QString(*last) : QDir::toNativeSeparators(path));
    });
    bind([select](const Settings &s) { select(s.player); },
         [this](Settings &s) {
             const QString path = m_player->currentData().toString();
             s.player = path == QLatin1String("*") ? QString() : path;
         });
    auto *l = new QVBoxLayout;
    l->addWidget(m_player);
    l->addWidget(mutedLabel(QStringLiteral("Встроенный плеер, VLC и другие программы из «Обзора» показывают фильм, пока он загружается. "
                                           "Программа, выбранная в Windows, откроет его, когда файл загружен целиком.")));
    auto *own = new QVBoxLayout;
    own->addWidget(check("setResume", QStringLiteral("Продолжать с того места, где остановились"), &Settings::resumePlayback));
    own->addWidget(check("setPlayNext", QStringLiteral("После серии включать следующую"), &Settings::playNext));
    addPage(QStringLiteral("Воспроизведение"), QStringLiteral("Чем открывать видео и музыку командой «Смотреть». Сам NordTorrent ничего не включает."),
            {settingsGroup(QStringLiteral("Чем смотреть"), l), settingsGroup(QStringLiteral("Встроенный плеер"), own)});
}

// ---------------------------------------------------------------- Метка

void SettingsDialog::pageLabels()
{
    QCheckBox *on = check("setLabelRules", QStringLiteral("Правила папок и метки"), &Settings::labelRulesOn,
                          QStringLiteral("При добавлении торрента программа сама предложит метку по типу файлов и папку этой метки."));

    const auto load = [](QTreeWidget *tree, const QStringList &rows) {
        tree->clear();
        for (const QString &r : rows)
            new QTreeWidgetItem(tree, {r.section(QLatin1Char('|'), 0, 0), r.section(QLatin1Char('|'), 1)});
    };
    const auto store = [](const QTreeWidget *tree) {
        QStringList rows;
        for (int i = 0; i < tree->topLevelItemCount(); ++i)
            rows << tree->topLevelItem(i)->text(0) + QLatin1Char('|') + tree->topLevelItem(i)->text(1);
        return rows;
    };
    const auto put = [this](QTreeWidget *tree, const QString &label, const QString &value) {
        const QString name = QString(label).remove(QLatin1Char('|')).simplified();
        if (name.isEmpty() || value.trimmed().isEmpty())
            return false;
        QTreeWidgetItem *item = nullptr;
        for (int i = 0; i < tree->topLevelItemCount(); ++i)
            if (tree->topLevelItem(i)->text(0).compare(name, Qt::CaseInsensitive) == 0)
                item = tree->topLevelItem(i);
        if (!item)
            item = new QTreeWidgetItem(tree, {name});
        item->setText(1, value.trimmed());
        tree->setCurrentItem(item);
        changed();
        return true;
    };
    const auto drop = [this](QTreeWidget *tree) {
        delete tree->currentItem();
        changed();
    };

    // Автометка
    auto *autoBox = new QVBoxLayout;
    m_rules = pairs("setRules", {QStringLiteral("Метка"), QStringLiteral("Определение")}, 4);
    auto *ruleLabel = new QLineEdit, *ruleKinds = new QLineEdit;
    ruleLabel->setObjectName(QStringLiteral("setRuleLabel"));
    ruleKinds->setObjectName(QStringLiteral("setRuleKinds"));
    ruleKinds->setPlaceholderText(QStringLiteral("расширения через пробел: avi mkv mp4"));
    auto *ruleAdd = small("setRuleAdd", QStringLiteral("+"), QStringLiteral("Добавить или изменить правило"));
    auto *ruleDrop = small("setRuleDrop", QStringLiteral("−"), QStringLiteral("Удалить выбранное правило"));
    auto *r1 = new QHBoxLayout;
    r1->addWidget(new QLabel(QStringLiteral("Метка")));
    r1->addWidget(ruleLabel, 2);
    r1->addWidget(new QLabel(QStringLiteral("Содержит")));
    r1->addWidget(ruleKinds, 4);
    r1->addWidget(ruleAdd);
    r1->addWidget(ruleDrop);
    autoBox->addWidget(m_rules);
    autoBox->addLayout(r1);
    connect(ruleAdd, &QToolButton::clicked, this, [=, this] {
        QString kinds = ruleKinds->text();
        kinds.replace(QLatin1Char(','), QLatin1Char(' ')).remove(QLatin1Char('*')).remove(QLatin1Char('.')).remove(QLatin1Char('|'));
        if (put(m_rules, ruleLabel->text(), kinds.simplified().toLower())) {
            ruleLabel->clear();
            ruleKinds->clear();
        }
    });
    connect(ruleDrop, &QToolButton::clicked, this, [=, this] { drop(m_rules); });
    connect(m_rules, &QTreeWidget::itemClicked, this, [=](QTreeWidgetItem *i) {
        ruleLabel->setText(i->text(0));
        ruleKinds->setText(i->text(1));
    });
    bind([=, this](const Settings &s) { load(m_rules, s.labelRules); }, [=, this](Settings &s) { s.labelRules = store(m_rules); });

    // Папки меток
    auto *folderBox = new QVBoxLayout;
    m_ruleFolders = pairs("setRuleFolders", {QStringLiteral("Метка"), QStringLiteral("Папка")}, 4);
    auto *folderLabel = new QComboBox;
    folderLabel->setObjectName(QStringLiteral("setFolderLabel"));
    folderLabel->setEditable(true);
    folderLabel->setInsertPolicy(QComboBox::NoInsert);
    auto *folderPath = new QLineEdit;
    folderPath->setObjectName(QStringLiteral("setFolderPath"));
    auto *browse = small("setFolderBrowse", QStringLiteral("…"), QStringLiteral("Выбрать папку"));
    auto *folderAdd = small("setFolderAdd", QStringLiteral("+"), QStringLiteral("Добавить или изменить папку метки"));
    auto *folderDrop = small("setFolderDrop", QStringLiteral("−"), QStringLiteral("Удалить выбранную строку"));
    auto *r2 = new QHBoxLayout;
    r2->addWidget(folderLabel, 2);
    r2->addWidget(folderPath, 5);
    r2->addWidget(browse);
    r2->addWidget(folderAdd);
    r2->addWidget(folderDrop);
    folderBox->addWidget(m_ruleFolders);
    folderBox->addLayout(r2);
    connect(browse, &QToolButton::clicked, this, [=, this] {
        const QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("Папка для метки"), folderPath->text());
        if (!dir.isEmpty())
            folderPath->setText(QDir::toNativeSeparators(dir));
    });
    connect(folderAdd, &QToolButton::clicked, this, [=, this] {
        const QString dir = QDir::toNativeSeparators(folderPath->text().trimmed());
        if (!QDir::isAbsolutePath(dir)) {
            refuse(Labels, folderPath, QStringLiteral("Укажите полный путь к папке, например D:\\Музыка."));
            return;
        }
        if (put(m_ruleFolders, folderLabel->currentText(), dir)) {
            folderLabel->clearEditText();
            folderPath->clear();
        }
    });
    connect(folderDrop, &QToolButton::clicked, this, [=, this] { drop(m_ruleFolders); });
    connect(m_ruleFolders, &QTreeWidget::itemClicked, this, [=](QTreeWidgetItem *i) {
        folderLabel->setEditText(i->text(0));
        folderPath->setText(i->text(1));
    });
    bind([=, this](const Settings &s) {
             load(m_ruleFolders, s.labelFolders);
             folderLabel->clear();
             for (const QString &r : s.labelRules)
                 folderLabel->addItem(r.section(QLatin1Char('|'), 0, 0));
             folderLabel->clearEditText();
         },
         [=, this](Settings &s) { s.labelFolders = store(m_ruleFolders); });

    addPage(QStringLiteral("Метка"),
            QStringLiteral("Метка назначается, если файлы этих типов занимают больше половины торрента. Затем торрент сохраняется в папку метки. В окне добавления всё можно изменить."),
            {on, settingsGroup(QStringLiteral("Автометка"), autoBox), settingsGroup(QStringLiteral("Назначение меток-папок"), folderBox)});
}

// ---------------------------------------------------------------- Дополнительно

void SettingsDialog::pageAdvanced()
{
    const auto shown = [](const AdvancedOption &o, int v) { return o.kind == AdvancedOption::Bool ? (v ? QStringLiteral("true") : QStringLiteral("false")) : QString::number(v); };

    auto *l = new QVBoxLayout;
    auto *filter = new QLineEdit;
    filter->setObjectName(QStringLiteral("setAdvFilter"));
    filter->setClearButtonEnabled(true);
    filter->setFixedWidth(px(150));
    auto *top = new QHBoxLayout;
    auto *filterLabel = new QLabel(QStringLiteral("Фильтр:"));
    filterLabel->setBuddy(filter);
    top->addStretch(1);
    top->addWidget(filterLabel);
    top->addWidget(filter);
    l->addLayout(top);

    auto *list = pairs("setAdvList", {QStringLiteral("Имя"), QStringLiteral("Значение")}, 11);
    list->header()->resizeSection(0, px(190));
    for (int i = 0; i < advancedOptions().size(); ++i) {
        const AdvancedOption &o = advancedOptions().at(i);
        auto *item = new QTreeWidgetItem(list, {QLatin1String(o.name)});
        item->setData(0, Qt::UserRole, i);
        item->setToolTip(0, QString::fromUtf8(o.hint));
    }
    l->addWidget(list, 1);

    auto *hint = mutedLabel({});
    hint->setObjectName(QStringLiteral("setAdvHint"));
    hint->setMinimumHeight(fontMetrics().height() * 2);
    hint->setAlignment(Qt::AlignTop);
    auto *row = new QHBoxLayout;
    auto *value = new QSpinBox;
    value->setObjectName(QStringLiteral("setAdvValue"));
    value->setButtonSymbols(QAbstractSpinBox::NoButtons);
    value->setFixedWidth(px(90));
    auto *yes = new QRadioButton(QStringLiteral("Да (true)")), *no = new QRadioButton(QStringLiteral("Нет (false)"));
    yes->setObjectName(QStringLiteral("setAdvTrue"));
    no->setObjectName(QStringLiteral("setAdvFalse"));
    auto *set = new QPushButton(QStringLiteral("Установить"));
    set->setObjectName(QStringLiteral("setAdvSet"));
    auto *reset = new QPushButton(QStringLiteral("По умолчанию"));
    reset->setObjectName(QStringLiteral("setAdvReset"));
    row->addWidget(new QLabel(QStringLiteral("Значение:")));
    for (QWidget *w : std::initializer_list<QWidget *>{value, yes, no})
        row->addWidget(w);
    row->addStretch(1);
    row->addWidget(set);
    row->addWidget(reset);
    l->addWidget(hint);
    l->addLayout(row);

    const auto repaint = [=, this] {
        for (int i = 0; i < list->topLevelItemCount(); ++i) {
            QTreeWidgetItem *item = list->topLevelItem(i);
            const AdvancedOption &o = advancedOptions().at(item->data(0, Qt::UserRole).toInt());
            const int v = advancedValue(m_advanced, o);
            item->setText(1, shown(o, v));
            QFont f = list->font();
            f.setBold(v != o.def); // изменённое видно сразу
            item->setFont(0, f);
            item->setFont(1, f);
        }
    };
    const auto pick = [=, this] {
        const QTreeWidgetItem *item = list->currentItem();
        const AdvancedOption *o = item ? &advancedOptions().at(item->data(0, Qt::UserRole).toInt()) : nullptr;
        const bool isBool = o && o->kind == AdvancedOption::Bool;
        value->setVisible(!isBool);
        yes->setVisible(isBool);
        no->setVisible(isBool);
        for (QWidget *w : std::initializer_list<QWidget *>{value, set, reset})
            w->setEnabled(o);
        hint->setText(o ? QStringLiteral("%1 По умолчанию: %2.").arg(QString::fromUtf8(o->hint), shown(*o, o->def)) : QStringLiteral("Выберите параметр, чтобы увидеть пояснение."));
        if (!o)
            return;
        const int v = advancedValue(m_advanced, *o);
        value->setRange(o->min, o->max);
        value->setValue(v);
        (v ? yes : no)->setChecked(true);
    };
    const auto assign = [=, this](bool toDefault) {
        const QTreeWidgetItem *item = list->currentItem();
        if (!item)
            return;
        const AdvancedOption &o = advancedOptions().at(item->data(0, Qt::UserRole).toInt());
        setAdvancedValue(m_advanced, o, toDefault ? o.def : (o.kind == AdvancedOption::Bool ? int(yes->isChecked()) : value->value()));
        repaint();
        pick();
        changed();
    };
    connect(list, &QTreeWidget::currentItemChanged, this, pick);
    connect(list, &QTreeWidget::itemDoubleClicked, this, [=, this](QTreeWidgetItem *item) { // двойной щелчок переключает да/нет
        const AdvancedOption &o = advancedOptions().at(item->data(0, Qt::UserRole).toInt());
        if (o.kind != AdvancedOption::Bool) {
            value->setFocus();
            value->selectAll();
            return;
        }
        (advancedValue(m_advanced, o) ? no : yes)->setChecked(true);
        assign(false);
    });
    connect(set, &QPushButton::clicked, this, [=] { assign(false); });
    connect(reset, &QPushButton::clicked, this, [=] { assign(true); });
    connect(filter, &QLineEdit::textChanged, this, [list](const QString &t) {
        for (int i = 0; i < list->topLevelItemCount(); ++i) {
            QTreeWidgetItem *item = list->topLevelItem(i);
            item->setHidden(!item->text(0).contains(t.trimmed(), Qt::CaseInsensitive) && !item->toolTip(0).contains(t.trimmed(), Qt::CaseInsensitive));
        }
    });
    bind([=, this](const Settings &s) {
             m_advanced = s.advanced;
             repaint();
             pick();
         },
         [this](Settings &s) { s.advanced = m_advanced; });

    addPage(QStringLiteral("Дополнительно"), QStringLiteral("Тонкие параметры движка. Изменённые выделены жирным, кнопка «По умолчанию» возвращает исходное значение."),
            {settingsGroup(QStringLiteral("Дополнительно (не изменяйте, если не уверены!)"), l)});
}

void SettingsDialog::pageExtras()
{
    auto *speeds = new QGridLayout;
    speeds->setColumnStretch(1, 1);
    speeds->setHorizontalSpacing(px(12));
    QCheckBox *on = check("setSpeedLists", QStringLiteral("Заменить автоматический список скоростей этим:"), &Settings::speedListsOn);
    speeds->addWidget(on, 0, 0, 1, 2);
    int row = 1;
    for (const auto &[title, name, field] : {std::tuple{QStringLiteral("Скорости отдач:"), "setSpeedListUp", &Settings::speedListUp},
                                             std::tuple{QStringLiteral("Скорости загрузок:"), "setSpeedListDown", &Settings::speedListDown}}) {
        auto *label = new QLabel(title);
        QLineEdit *edit = line(name, field);
        label->setBuddy(edit);
        speeds->addWidget(label, row, 0);
        speeds->addWidget(edit, row++, 1);
        for (QWidget *w : std::initializer_list<QWidget *>{label, edit}) {
            connect(on, &QCheckBox::toggled, w, &QWidget::setEnabled);
            w->setEnabled(false);
        }
    }
    speeds->addWidget(mutedLabel(QStringLiteral("Значения в КБ/с, 0 — неограниченно.")), row, 1);

    auto *labels = new QVBoxLayout;
    auto *fixed = new QLineEdit;
    fixed->setObjectName(QStringLiteral("setFixedLabels"));
    connect(fixed, &QLineEdit::textChanged, this, &SettingsDialog::changed);
    bind([=](const Settings &s) { fixed->setText(s.labelsFixed.join(QLatin1Char('|'))); },
         [=](Settings &s) {
             s.labelsFixed.clear();
             for (const QString &l : fixed->text().split(QLatin1Char('|'), Qt::SkipEmptyParts))
                 if (!l.trimmed().isEmpty() && !s.labelsFixed.contains(l.trimmed()))
                     s.labelsFixed << l.trimmed();
         });
    labels->addWidget(fixed);

    addPage(QStringLiteral("Расширения интерфейса"),
            QStringLiteral("Какие скорости предлагает меню правой кнопки и какие метки всегда видны слева, даже без торрентов."),
            {settingsGroup(QStringLiteral("Всплывающий список скоростей (разделять запятой)"), speeds),
             settingsGroup(QStringLiteral("Постоянные метки (разделять символом |)"), labels)},
            m_items[Advanced]);
}

void SettingsDialog::pageCache()
{
    auto *cache = new SettingsRows;
    auto *about = new QLabel(QStringLiteral("Кэш хранит в памяти принятые, но ещё не записанные данные, чтобы реже обращаться к диску. "
                                            "NordTorrent управляет кэшем автоматически, но вы можете задать его размер."));
    about->setWordWrap(true);
    cache->full(about);
    QCheckBox *on = check("setCacheOn", QStringLiteral("Вместо автовыбора использовать указанный размер кэша (МБ):"), &Settings::cacheOn);
    QSpinBox *size = number("setCacheMb", &Settings::cacheMb, 8, 4096);
    connect(on, &QCheckBox::toggled, size, &QWidget::setEnabled);
    size->setEnabled(false);
    cache->field(on, size);

    auto *disk = new SettingsRows;
    QSpinBox *hashing = number("setHashThreads", &Settings::hashThreads, 0, 64);
    hashing->setToolTip(QStringLiteral("0 — по числу ядер процессора"));
    disk->field(QStringLiteral("Держать открытыми файлов:"), number("setOpenFiles", &Settings::openFiles, 8, 2000))
        ->field(QStringLiteral("Потоков чтения и записи:"), number("setDiskThreads", &Settings::diskThreads, 1, 64))
        ->field(QStringLiteral("Потоков проверки хешей (0 = автоматически):"), hashing);

    addPage(QStringLiteral("Кэширование"), QStringLiteral("Обращение программы к диску. Обычно менять ничего не нужно."),
            {settingsGroup(QStringLiteral("Настройка кэша"), cache), settingsGroup(QStringLiteral("Работа с диском"), disk)}, m_items[Advanced]);
}

// ---------------------------------------------------------------- Запуск программы

void SettingsDialog::pagePrograms()
{
    auto *l = new QVBoxLayout;
    const auto command = [&](const char *name, const QString &title, QString Settings::*field) {
        auto *label = new QLabel(title);
        QLineEdit *edit = line(name, field);
        label->setBuddy(edit);
        auto *browse = small("setRunBrowse", QStringLiteral("…"), QStringLiteral("Выбрать программу"));
        connect(browse, &QToolButton::clicked, this, [this, edit] {
            const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Выберите программу"), {}, QStringLiteral("Программы (*.exe *.bat *.cmd);;Все файлы (*)"));
            if (!path.isEmpty())
                edit->setText(QStringLiteral("\"%1\" \"%D\"").arg(QDir::toNativeSeparators(path)));
        });
        auto *row = new QHBoxLayout;
        row->addWidget(edit, 1);
        row->addWidget(browse);
        l->addWidget(label);
        l->addLayout(row);
        return edit;
    };
    m_runDone = command("setRunDone", QStringLiteral("Запустить эту программу по завершении торрента:"), &Settings::runOnDone);
    m_runState = command("setRunState", QStringLiteral("Запустить эту программу при изменении состояния торрента:"), &Settings::runOnState);
    auto *help = new QPlainTextEdit(QStringLiteral("Можно использовать следующие параметры:\n\n") + programHelp(true));
    help->setObjectName(QStringLiteral("setRunHelp"));
    help->setReadOnly(true);
    help->setMinimumHeight(fontMetrics().height() * 11);
    l->addWidget(help, 1);

    addPage(QStringLiteral("Запуск программы"), QStringLiteral("Своя программа, которую NordTorrent запустит сам. Загруженные файлы так запустить нельзя."),
            {settingsGroup(QStringLiteral("Запуск программы"), l)}, m_items[Advanced]);
}

} // namespace nord::ui
