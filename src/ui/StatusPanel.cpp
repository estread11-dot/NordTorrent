#include "ui/StatusPanel.h"

#include <QContextMenuEvent>
#include <QDir>
#include <QHBoxLayout>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QTimer>
#include <QToolButton>

#include "core/Format.h"
#include "ui/Icons.h"
#include "ui/Theme.h"
#include "ui/Widgets.h"

namespace nord::ui {

static void setLabel(QLabel *l, const QString &text, const QString &hint, const QColor &color)
{
    if (l->text() != text)
        l->setText(text);
    if (l->toolTip() != hint)
        l->setToolTip(hint);
    QPalette p = l->palette();
    if (p.color(QPalette::WindowText) != color) {
        p.setColor(QPalette::WindowText, color);
        l->setPalette(p);
    }
}

SpeedBadge::SpeedBadge(bool down, QWidget *parent) : QWidget(parent), m_down(down), m_text(new QLabel)
{
    setObjectName(down ? QStringLiteral("downBadge") : QStringLiteral("upBadge"));
    setCursor(Qt::PointingHandCursor);
    auto *l = new QHBoxLayout(this);
    l->setContentsMargins(6, 0, 6, 0);
    m_text->setObjectName(down ? QStringLiteral("downText") : QStringLiteral("upText"));
    l->addWidget(m_text);
    set(0, 0, 0);
}

void SpeedBadge::set(qint64 rate, int limit, qint64 total)
{
    m_limit = limit;
    // Как в µTorrent: «П: [лимит] скорость В: всего».
    QString text = m_down ? QStringLiteral("П: ") : QStringLiteral("О: ");
    if (limit > 0)
        text += QStringLiteral("[%1] ").arg(fmt::limitValue(limit));
    text += QStringLiteral("%1 В: %2").arg(fmt::rateOrZero(rate), fmt::bytes(total));
    setLabel(m_text, text, QString(), colors::text);
    setToolTip(QStringLiteral("%1: %2\nВсего с запуска программы: %3\nЛимит: %4\nЩёлкните правой кнопкой, чтобы изменить лимит")
                   .arg(m_down ? QStringLiteral("Приём") : QStringLiteral("Отдача"), fmt::rateOrZero(rate), fmt::bytes(total), fmt::limit(limit)));
}

QMenu *SpeedBadge::limitMenu()
{
    auto *menu = new QMenu(this);
    menu->setObjectName(m_down ? QStringLiteral("downLimitMenu") : QStringLiteral("upLimitMenu"));
    menu->setAttribute(Qt::WA_DeleteOnClose);
    QAction *title = menu->addAction(m_down ? QStringLiteral("Лимит приёма") : QStringLiteral("Лимит отдачи"));
    title->setEnabled(false);
    bool listed = false;
    for (const int bytes : std::as_const(m_choices)) {
        QAction *a = menu->addAction(bytes == 0 ? QStringLiteral("Неограничено") : fmt::limitValue(bytes), this, [this, bytes] { emit limitChosen(bytes); });
        a->setCheckable(true);
        a->setChecked(bytes == m_limit);
        a->setData(bytes);
        listed |= bytes == m_limit;
    }
    if (!listed) {
        QAction *a = menu->addAction(QStringLiteral("Сейчас: %1").arg(fmt::limitValue(m_limit)));
        a->setCheckable(true);
        a->setChecked(true);
    }
    menu->addSeparator();
    menu->addAction(QStringLiteral("Другое значение…"), this, &SpeedBadge::customRequested);
    return menu;
}

void SpeedBadge::contextMenuEvent(QContextMenuEvent *e) { limitMenu()->popup(e->globalPos()); }

void SpeedBadge::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton && rect().contains(e->pos()))
        limitMenu()->popup(e->globalPosition().toPoint());
}

StatusPanel::StatusPanel(QWidget *parent)
    : QWidget(parent), m_message(new QLabel), m_dht(new QLabel), m_port(new QLabel), m_vpnBox(new QWidget), m_vpn(new QLabel), m_disk(new QLabel), m_down(new SpeedBadge(true)),
      m_up(new SpeedBadge(false)), m_clear(new QTimer(this))
{
    setObjectName(QStringLiteral("statusPanel"));
    auto *l = new QHBoxLayout(this);
    l->setContentsMargins(8, 2, 6, 3);
    l->setSpacing(0);
    const auto rule = [this] {
        auto *f = new QFrame;
        f->setFixedSize(1, fontMetrics().height());
        f->setAutoFillBackground(true);
        QPalette p = f->palette();
        p.setColor(QPalette::Window, colors::border);
        f->setPalette(p);
        return f;
    };
    const auto line = [&] {
        l->addSpacing(8);
        l->addWidget(rule());
        l->addSpacing(8);
    };
    auto *v = new QHBoxLayout(m_vpnBox);
    v->setContentsMargins(8, 0, 0, 0);
    v->setSpacing(8);
    v->addWidget(rule());
    v->addWidget(m_vpn);
    m_vpn->setObjectName(QStringLiteral("vpnText"));
    m_vpnBox->hide();
    m_dht->setObjectName(QStringLiteral("dhtText"));
    m_port->setObjectName(QStringLiteral("portText"));
    m_disk->setObjectName(QStringLiteral("diskText"));
    m_message->setObjectName(QStringLiteral("messageText"));
    m_message->setTextFormat(Qt::PlainText);
    m_message->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    l->addWidget(m_dht);
    line();
    l->addWidget(m_port);
    l->addWidget(m_vpnBox);
    line();
    l->addWidget(m_disk);
    line();
    l->addWidget(m_message, 1);
    line();
    l->addWidget(m_down);
    line();
    l->addWidget(m_up);
    connect(m_down, &SpeedBadge::limitChosen, this, &StatusPanel::downLimitChosen);
    connect(m_up, &SpeedBadge::limitChosen, this, &StatusPanel::upLimitChosen);
    connect(m_down, &SpeedBadge::customRequested, this, &StatusPanel::speedSettingsRequested);
    connect(m_up, &SpeedBadge::customRequested, this, &StatusPanel::speedSettingsRequested);
    m_clear->setSingleShot(true);
    m_clear->setInterval(8000);
    connect(m_clear, &QTimer::timeout, this, &StatusPanel::showHold);
}

void StatusPanel::setStats(const SessionStats &s, const Settings &settings)
{
    const bool noAdapter = !s.adapter.isEmpty() && s.adapterAddresses.isEmpty();
    m_vpnBox->setVisible(!s.adapter.isEmpty());
    if (noAdapter)
        setLabel(m_vpn, settings.bindIsVpn ? QStringLiteral("VPN %1 отключён").arg(s.adapter) : QStringLiteral("Нет подключения %1").arg(s.adapter),
                 QStringLiteral("Разрешено работать только через это подключение, поэтому обмен стоит"), colors::error);
    else if (!s.adapter.isEmpty())
        setLabel(m_vpn, settings.bindIsVpn ? QStringLiteral("Через VPN %1").arg(s.adapter) : QStringLiteral("Через %1").arg(s.adapter), QStringLiteral("Обмен идёт только через это подключение: %1").arg(s.adapterAddresses.join(QStringLiteral(", "))), colors::up);
    if (s.offlimits)
        setLabel(m_dht, QStringLiteral("DHT: ждёт"), s.hold, colors::textMuted);
    else if (!s.dhtEnabled)
        setLabel(m_dht, QStringLiteral("DHT: выключен"), QStringLiteral("Поиск участников без трекера выключен в настройках"), colors::textMuted);
    else if (s.dhtNodes == 0)
        setLabel(m_dht, QStringLiteral("DHT: подключается"), QStringLiteral("Программа ищет другие узлы сети DHT"), colors::textMuted);
    else
        setLabel(m_dht, QStringLiteral("DHT: %1").arg(fmt::plural(s.dhtNodes, "узел", "узла", "узлов")),
                 QStringLiteral("Распределённый поиск участников работает"), colors::text);
    if (s.offlimits)
        setLabel(m_port, QStringLiteral("Порт закрыт"), s.hold, colors::textMuted);
    else if (settings.proxied() && (settings.proxyPeers || settings.proxyStrict))
        setLabel(m_port, QStringLiteral("Через прокси"), QStringLiteral("Обмен идёт через %1:%2. Входящие подключения при этом невозможны").arg(settings.proxyHost).arg(settings.proxyPort), colors::text);
    else if (s.listening)
        setLabel(m_port, QStringLiteral("Порт %1").arg(s.listenPort), QStringLiteral("Программа принимает входящие подключения на этом порту"), colors::text);
    else if (!s.listenError.isEmpty())
        setLabel(m_port, QStringLiteral("Порт закрыт"), s.listenError, colors::error);
    else
        setLabel(m_port, QStringLiteral("Порт открывается"), {}, colors::textMuted);
    m_down->set(s.downRate, s.downLimit, s.downTotal);
    m_up->set(s.upRate, s.upLimit, s.upTotal);
    m_down->setChoices(settings.speedChoices(true));
    m_up->setChoices(settings.speedChoices(false));
    if (m_hold != s.hold) { // обмен остановлен расписанием или лимитом: напоминаем всё время
        m_hold = s.hold;
        if (!m_clear->isActive())
            showHold();
    }
}

void StatusPanel::setDisk(const QString &folder, const DiskInfo &info)
{
    const QString native = QDir::toNativeSeparators(folder);
    const QString name = native.size() > 1 && native.at(1) == QLatin1Char(':') ? native.left(2) : native.left(20);
    if (!info.rootExists)
        setLabel(m_disk, QStringLiteral("Диск %1 недоступен").arg(name), native, colors::error);
    else
        setLabel(m_disk, QStringLiteral("Свободно на %1 %2").arg(name, fmt::bytes(info.freeBytes)),
                 QStringLiteral("Папка: %1\nВсего на диске: %2").arg(native, fmt::bytes(info.totalBytes)),
                 info.freeBytes >= 0 && info.freeBytes < 1024LL * 1024 * 1024 ? colors::error : colors::text);
}

void StatusPanel::showHold()
{
    m_message->setText(m_hold);
    m_message->setToolTip(m_hold);
}

void StatusPanel::flash(const QString &text)
{
    m_message->setText(text);
    m_message->setToolTip(plainTip(text));
    m_clear->start();
}

// ---------------------------------------------------------------- Полоса сообщений

InfoBar::InfoBar(QWidget *parent) : QFrame(parent), m_icon(new QLabel), m_text(new QLabel), m_buttons(new QWidget)
{
    setObjectName(QStringLiteral("infoBar"));
    setAutoFillBackground(true);
    auto *l = new QHBoxLayout(this);
    l->setContentsMargins(10, 4, 6, 4);
    l->setSpacing(8);
    m_text->setObjectName(QStringLiteral("infoText"));
    m_text->setTextFormat(Qt::PlainText); // внутри бывают имена торрентов
    m_text->setWordWrap(true);
    m_text->setTextInteractionFlags(Qt::TextSelectableByMouse);
    l->addWidget(m_icon);
    l->addWidget(m_text, 1);
    auto *b = new QHBoxLayout(m_buttons);
    b->setContentsMargins(0, 0, 0, 0);
    l->addWidget(m_buttons);
    auto *close = new QToolButton;
    close->setObjectName(QStringLiteral("infoClose"));
    close->setAutoRaise(true);
    close->setIcon(icon(Glyph::Close, colors::textMuted));
    close->setIconSize(QSize(px(12), px(12)));
    close->setToolTip(QStringLiteral("Закрыть сообщение"));
    connect(close, &QToolButton::clicked, this, &InfoBar::next);
    l->addWidget(close);
    hide();
}

void InfoBar::post(const QString &text, bool warning, const QVector<Action> &actions)
{
    m_queue.enqueue({text, warning, actions});
    if (!m_busy)
        next();
}

void InfoBar::next()
{
    qDeleteAll(m_buttons->findChildren<QPushButton *>());
    if (m_queue.isEmpty()) {
        m_busy = false;
        m_text->clear();
        hide();
        return;
    }
    m_busy = true;
    const Message m = m_queue.dequeue();
    QPalette p = palette();
    p.setColor(QPalette::Window, m.warning ? QColor(0xFF, 0xF4, 0xCE) : QColor(0xE5, 0xF1, 0xFB));
    setPalette(p);
    m_icon->setPixmap(pixmap(m.warning ? Glyph::Error : Glyph::Info, m.warning ? colors::warning : colors::down, px(16), devicePixelRatioF()));
    m_text->setText(m.text);
    int n = 0;
    for (const Action &a : m.actions) {
        auto *b = new QPushButton(a.text);
        b->setObjectName(QStringLiteral("infoAction%1").arg(n++));
        connect(b, &QPushButton::clicked, this, [this, run = a.run] {
            run();
            // Кнопка удалится вместе с сообщением, поэтому — после выхода из обработчика.
            QTimer::singleShot(0, this, &InfoBar::next);
        });
        m_buttons->layout()->addWidget(b);
    }
    show();
}

} // namespace nord::ui
