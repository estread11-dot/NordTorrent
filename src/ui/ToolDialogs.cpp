#include "ui/ToolDialogs.h"

#include <QCheckBox>
#include <QDateTime>
#include <QApplication>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

#include "core/Engine.h"
#include "core/Format.h"
#include "ui/Theme.h"

namespace nord::ui {

// ---------------------------------------------------------------- Помощник настройки

namespace {
struct Channel {
    double mbit;
    int connections, perTorrent, uploads, active, downloads;
};
// Чем шире канал, тем больше подключений и торрентов он выдержит.
const Channel kChannels[] = {{1, 100, 40, 3, 4, 3}, {2, 150, 50, 4, 5, 3}, {5, 200, 60, 4, 8, 5}, {10, 250, 70, 5, 8, 5}, {20, 300, 80, 6, 10, 6},
                             {50, 400, 100, 8, 12, 8}, {100, 500, 120, 10, 16, 10}, {300, 700, 150, 14, 20, 12}, {1000, 1000, 200, 20, 30, 15}};
} // namespace

// Заголовок раздела: галочка с крупным жирным текстом.
static QCheckBox *sectionBox(const char *name, const QString &text)
{
    auto *c = new QCheckBox(text);
    c->setObjectName(QLatin1String(name));
    QFont f = c->font();
    f.setBold(true);
    f.setPointSizeF(f.pointSizeF() * 1.1);
    c->setFont(f);
    c->setChecked(true);
    return c;
}

SetupDialog::SetupDialog(Engine *engine, const Settings &settings, const SessionStats &stats, QWidget *parent)
    : BaseDialog(QStringLiteral("Помощник настройки"), parent), m_engine(engine), m_before(settings),
      m_speedOn(sectionBox("setupSpeedOn", QStringLiteral("Скорость"))), m_channel(new QComboBox), m_bar(new QProgressBar),
      m_netOn(sectionBox("setupNetOn", QStringLiteral("Сеть"))), m_portEdit(new QSpinBox),
      m_map(new QCheckBox(QStringLiteral("Автоназначение порта (рекомендуется)"))), m_result(new QLabel),
      m_testButton(new QPushButton(QStringLiteral("Тестировать")))
{
    setObjectName(QStringLiteral("setupDialog"));
    setAttribute(Qt::WA_DeleteOnClose);
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(0);
    const auto rule = [l] {
        auto *line = new QFrame;
        line->setFrameShape(QFrame::HLine);
        line->setFrameShadow(QFrame::Sunken);
        l->addWidget(line);
    };

    auto *band = new QLabel(QStringLiteral("NordTorrent подберёт настройки под ваш канал и проверит, открыт ли порт."));
    band->setObjectName(QStringLiteral("setupBand"));
    band->setStyleSheet(QStringLiteral("#setupBand { background: white; font-weight: 600; padding: %1px %2px %3px %2px; }").arg(px(5)).arg(px(7)).arg(px(16)));
    band->setWordWrap(true);
    l->addWidget(band);
    rule();

    auto *body = new QVBoxLayout;
    body->setContentsMargins(px(14), px(8), px(14), px(8));
    body->setSpacing(px(7));
    body->addWidget(m_speedOn);
    auto *speed = new QVBoxLayout;
    speed->setContentsMargins(px(24), 0, 0, 0);
    auto *about = new QLabel(QStringLiteral("Выберите скорость отдачи — она указана в тарифе провайдера. Пятую часть канала программа оставит остальному интернету."));
    about->setWordWrap(true);
    speed->addWidget(about);
    auto *row = new QHBoxLayout;
    auto *channelLabel = new QLabel(QStringLiteral("Скорость отдачи:"));
    channelLabel->setBuddy(m_channel);
    row->addWidget(channelLabel);
    m_channel->setObjectName(QStringLiteral("setupChannel"));
    m_channel->addItem(QStringLiteral("Текущие настройки (%1)").arg(settings.upLimit > 0 ? fmt::limitValue(settings.upLimit) : QStringLiteral("неограниченно")), -1);
    m_channel->addItem(QStringLiteral("Неограниченно"), 0);
    for (int i = 0; i < int(std::size(kChannels)); ++i)
        m_channel->addItem(QStringLiteral("%1 Мбит/с").arg(kChannels[i].mbit), i + 1);
    row->addWidget(m_channel);
    row->addStretch(1);
    speed->addLayout(row);
    body->addLayout(speed);

    auto *values = new QGroupBox(QStringLiteral("Настройка пропускания NordTorrent"));
    auto *grid = new QGridLayout(values);
    grid->setHorizontalSpacing(px(8));
    grid->setColumnStretch(0, 3);
    grid->setColumnStretch(1, 1);
    grid->setColumnStretch(3, 3);
    grid->setColumnStretch(4, 1);
    grid->setColumnMinimumWidth(2, px(20));
    const char *const names[] = {"Скорость отдачи:", "Слотов отдачи:", "Соединений (на торрент):", "Соединений (всего):", "Макс. активных торрентов:", "Макс. активных загрузок:"};
    for (int i = 0; i < 6; ++i) {
        auto *v = new QLabel;
        v->setObjectName(QStringLiteral("setupValue%1").arg(i));
        grid->addWidget(new QLabel(QString::fromUtf8(names[i])), i / 2, i % 2 * 3);
        grid->addWidget(v, i / 2, i % 2 * 3 + 1, Qt::AlignRight);
        m_values << v;
    }
    body->addWidget(values);

    m_bar->setObjectName(QStringLiteral("setupBar"));
    m_bar->setTextVisible(false);
    m_bar->setFixedHeight(px(12));
    m_bar->setRange(0, 12);
    body->addWidget(m_bar);

    body->addWidget(m_netOn);
    auto *net = new QVBoxLayout;
    net->setContentsMargins(px(24), 0, 0, 0);
    net->addWidget(new QLabel(QStringLiteral("Проверка настроек маршрутизатора и выявление проблем конфигурации.")));
    m_result->setObjectName(QStringLiteral("setupResult"));
    m_result->setWordWrap(true);
    m_result->setMinimumHeight(fontMetrics().height() * 2);
    m_result->setAlignment(Qt::AlignTop);
    net->addWidget(m_result);
    auto *portRow = new QHBoxLayout;
    auto *portLabel = new QLabel(QStringLiteral("Порт (0 = случайно):"));
    portLabel->setBuddy(m_portEdit);
    portRow->addWidget(portLabel);
    m_portEdit->setObjectName(QStringLiteral("setupPort"));
    m_portEdit->setButtonSymbols(QAbstractSpinBox::NoButtons);
    m_portEdit->setRange(0, 65535);
    m_portEdit->setValue(settings.port);
    m_portEdit->setFixedWidth(px(58));
    portRow->addSpacing(px(20));
    portRow->addWidget(m_portEdit);
    portRow->addSpacing(px(14));
    m_map->setObjectName(QStringLiteral("setupMap"));
    m_map->setToolTip(QStringLiteral("Программа сама просит роутер открыть порт (UPnP и NAT-PMP)"));
    m_map->setChecked(settings.upnp || settings.natpmp);
    portRow->addWidget(m_map);
    portRow->addStretch(1);
    net->addLayout(portRow);
    body->addLayout(net);
    body->addStretch(1);
    l->addLayout(body, 1);
    rule();

    auto *buttons = new QHBoxLayout;
    buttons->setContentsMargins(px(14), px(8), px(14), px(8));
    auto *cancel = new QPushButton(QStringLiteral("Отмена"));
    cancel->setObjectName(QStringLiteral("setupCancel"));
    m_testButton->setObjectName(QStringLiteral("setupTest"));
    auto *ok = new QPushButton(QStringLiteral("Сохранить/закрыть"));
    ok->setObjectName(QStringLiteral("setupOk"));
    for (QPushButton *b : {cancel, m_testButton, ok})
        b->setAutoDefault(false);
    ok->setDefault(true);
    buttons->addWidget(cancel);
    buttons->addStretch(1);
    buttons->addWidget(m_testButton);
    buttons->addStretch(1);
    buttons->addWidget(ok);
    l->addLayout(buttons);

    connect(ok, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(m_testButton, &QPushButton::clicked, this, &SetupDialog::test);
    connect(m_portEdit, &QSpinBox::valueChanged, this, [this] { // ввели другой порт: прежняя проверка к нему не относится
        if (m_port == 0)
            return;
        m_port = 0;
        m_waited = -1;
        m_bar->setValue(0);
        m_result->clear();
        m_testButton->setEnabled(m_netOn->isChecked());
    });
    connect(m_channel, &QComboBox::currentIndexChanged, this, &SetupDialog::showValues);
    connect(m_engine, &Engine::statsUpdated, this, &SetupDialog::onStats);
    const auto sync = [this, values, channelLabel, about] {
        for (QWidget *w : std::initializer_list<QWidget *>{m_channel, values, channelLabel, about})
            w->setEnabled(m_speedOn->isChecked());
        for (QWidget *w : std::initializer_list<QWidget *>{m_portEdit, m_map, m_testButton})
            w->setEnabled(m_netOn->isChecked());
        showValues();
    };
    connect(m_speedOn, &QCheckBox::toggled, this, sync);
    connect(m_netOn, &QCheckBox::toggled, this, sync);
    if (stats.listening)
        report(QStringLiteral("Сейчас открыт порт %1. %2").arg(stats.listenPort).arg(stats.portMapping).trimmed(), true);
    else if (!stats.listenError.isEmpty())
        report(stats.listenError, false);
    showValues();
    resizeToFit(px(560), px(440));
}

Settings SetupDialog::collect() const
{
    Settings s = m_before;
    const int choice = m_speedOn->isChecked() ? m_channel->currentData().toInt() : -1;
    if (choice == 0)
        s.upLimit = 0;
    if (choice > 0) {
        const Channel &c = kChannels[choice - 1];
        s.upLimit = int(c.mbit * 1'000'000 / 8 * 0.8 / 1024) * 1024; // пятую часть канала оставляем остальным программам
        s.maxConnections = c.connections;
        s.maxConnectionsPerTask = c.perTorrent;
        s.uploadSlots = c.uploads;
        s.maxActive = c.active;
        s.maxActiveDownloads = c.downloads;
    }
    if (m_netOn->isChecked()) {
        s.randomPort = m_portEdit->value() == 0;
        s.port = m_port > 0 ? m_port : (s.randomPort ? randomListenPort() : m_portEdit->value());
        if (m_map->isChecked() != (m_before.upnp || m_before.natpmp))
            s.upnp = s.natpmp = m_map->isChecked();
    }
    return s;
}

void SetupDialog::showValues()
{
    const Settings s = collect();
    const auto number = [](int v) { return v > 0 ? QString::number(v) : QStringLiteral("∞"); };
    const QStringList text = {s.upLimit > 0 ? fmt::limitValue(s.upLimit) : QStringLiteral("неограниченно"), number(s.uploadSlots), number(s.maxConnectionsPerTask),
                              number(s.maxConnections), number(s.maxActive), number(s.maxActiveDownloads)};
    for (int i = 0; i < text.size(); ++i)
        m_values[i]->setText(text[i]);
}

void SetupDialog::report(const QString &text, bool good)
{
    m_result->setText(text);
    QPalette p = m_result->palette();
    p.setColor(QPalette::WindowText, good ? colors::text : colors::warning);
    m_result->setPalette(p);
}

// Временно включает выбранный порт и ждёт, что ответят Windows и роутер.
void SetupDialog::test()
{
    m_port = 0;
    const Settings s = collect();
    m_port = s.port;
    m_tested = true;
    m_waited = 0;
    m_bar->setValue(0);
    m_testButton->setEnabled(false);
    report(QStringLiteral("Проверяем порт %1…").arg(m_port), true);
    m_engine->post([s](Engine &e) { e.applySettings(s); });
}

void SetupDialog::onStats(const SessionStats &s)
{
    if (m_waited < 0)
        return;
    m_bar->setValue(++m_waited);
    const bool open = s.listening && s.listenPort == m_port;
    const bool answered = !m_map->isChecked() || s.portMapping.startsWith(QStringLiteral("Роутер открыл"));
    if (m_waited < 2 || (!(open && answered) && m_waited < m_bar->maximum()))
        return;
    m_waited = -1;
    m_bar->setValue(m_bar->maximum());
    m_testButton->setEnabled(true);
    if (!open)
        report((s.listenError.isEmpty() ? QStringLiteral("Порт %1 открыть не удалось.").arg(m_port) : s.listenError)
                   + QStringLiteral(" Выберите другой порт."), false);
    else if (!m_map->isChecked())
        report(QStringLiteral("Порт %1 открыт на этом компьютере. Если вы подключены через роутер, откройте этот порт и в его настройках.").arg(m_port), true);
    else if (answered)
        report(QStringLiteral("Порт %1 открыт на этом компьютере. %2").arg(m_port).arg(s.portMapping), true);
    else
        report(QStringLiteral("Порт %1 открыт на этом компьютере. %2 Включите UPnP в настройках роутера или откройте порт вручную. Загрузка работает и так, но участников будет меньше.")
                   .arg(m_port).arg(s.portMapping.isEmpty() ? QStringLiteral("Роутер не ответил.") : s.portMapping), false);
}

void SetupDialog::done(int result)
{
    if (result == Accepted)
        emit applied(collect());
    else if (m_tested) // проверка меняла порт — возвращаем как было
        m_engine->post([s = m_before](Engine &e) { e.applySettings(s); });
    BaseDialog::done(result);
}

// ---------------------------------------------------------------- Статистика

StatsDialog::StatsDialog(Engine *engine, const SessionStats &now, QWidget *parent) : BaseDialog(QStringLiteral("Статистика"), parent)
{
    setObjectName(QStringLiteral("statsDialog"));
    setAttribute(Qt::WA_DeleteOnClose);
    auto *l = new QVBoxLayout(this);
    const auto group = [&](const QString &title, std::initializer_list<const char *> rows) {
        auto *g = new QGroupBox(title);
        auto *grid = new QGridLayout(g);
        grid->setColumnStretch(0, 1);
        int r = 0;
        for (const char *name : rows) {
            auto *v = new QLabel;
            v->setObjectName(QStringLiteral("stat%1").arg(m_values.size()));
            v->setAlignment(Qt::AlignRight);
            v->setTextInteractionFlags(Qt::TextSelectableByMouse);
            grid->addWidget(new QLabel(QString::fromUtf8(name)), r, 0);
            grid->addWidget(v, r++, 1);
            m_values << v;
        }
        l->addWidget(g);
    };
    group(QStringLiteral("За всё время"), {"Загружено:", "Отдано:", "Соотношение:", "Время работы программы:", "Запусков программы:", "Добавлено торрентов:"});
    group(QStringLiteral("За этот запуск"), {"Загружено:", "Отдано:", "Соотношение:", "Время работы программы:"});
    auto *since = mutedLabel(QStringLiteral("Подсчёт ведётся с %1. Эти данные хранятся только на вашем компьютере.").arg(fmt::dateTime(now.since)));
    l->addWidget(since);
    auto *box = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    l->addWidget(box);
    connect(engine, &Engine::statsUpdated, this, &StatsDialog::fill);
    fill(now);
    resizeToFit(px(380), px(330));
}

void StatsDialog::fill(const SessionStats &s)
{
    const auto ratio = [](qint64 up, qint64 down) { return down > 0 ? fmt::ratio(double(up) / double(down)) : QStringLiteral("—"); };
    const QStringList text = {fmt::bytes(s.allDown), fmt::bytes(s.allUp), ratio(s.allUp, s.allDown), fmt::duration(s.allUptimeSec), QString::number(s.runs),
                              QString::number(s.tasksAdded), fmt::bytes(s.downTotal), fmt::bytes(s.upTotal), ratio(s.upTotal, s.downTotal), fmt::duration(s.uptimeSec)};
    for (int i = 0; i < text.size(); ++i)
        if (m_values[i]->text() != text[i])
            m_values[i]->setText(text[i]);
}

// ---------------------------------------------------------------- Отсчёт

CountdownDialog::CountdownDialog(const QString &what, int seconds, QWidget *parent)
    : BaseDialog(QStringLiteral("Загрузки завершены"), parent), m_what(what), m_left(seconds), m_text(new QLabel), m_bar(new QProgressBar)
{
    setObjectName(QStringLiteral("countdownDialog"));
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowFlag(Qt::WindowStaysOnTopHint);
    auto *l = new QVBoxLayout(this);
    m_text->setObjectName(QStringLiteral("countdownText"));
    m_text->setWordWrap(true);
    l->addWidget(m_text);
    m_bar->setRange(0, seconds);
    m_bar->setTextVisible(false);
    l->addWidget(m_bar);
    auto *box = new QDialogButtonBox;
    auto *now = box->addButton(QStringLiteral("Сейчас"), QDialogButtonBox::AcceptRole);
    now->setObjectName(QStringLiteral("countdownNow"));
    now->setAutoDefault(false);
    auto *cancel = box->addButton(QDialogButtonBox::Cancel);
    cancel->setObjectName(QStringLiteral("countdownCancel"));
    cancel->setDefault(true);
    l->addWidget(box);
    connect(box, &QDialogButtonBox::accepted, this, [this] {
        emit elapsed();
        accept();
    });
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto *timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, [this] { // пока поверх открыто другое окно, отсчёт стоит: отменить его нельзя
        if (QApplication::activeModalWidget() == this)
            tick();
    });
    timer->start(1000);
    ++m_left;
    tick();
    setMinimumWidth(px(380));
    cancel->setFocus();
}

void CountdownDialog::tick()
{
    --m_left;
    m_bar->setValue(m_bar->maximum() - m_left);
    m_text->setText(QStringLiteral("%1 через %2.").arg(m_what, fmt::plural(m_left, "секунду", "секунды", "секунд")));
    if (m_left <= 0) {
        emit elapsed();
        accept();
    }
}

} // namespace nord::ui
