#include "ui/PlayerControls.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QSlider>
#include <QStyle>
#include <QToolButton>
#include <QToolTip>

#include <algorithm>

#include "ui/Icons.h"
#include "ui/Theme.h"

namespace nord::ui {

QString clockText(qint64 ms)
{
    const qint64 s = std::max<qint64>(0, ms) / 1000;
    const QChar zero(QLatin1Char('0'));
    if (s >= 3600)
        return QStringLiteral("%1:%2:%3").arg(s / 3600).arg(s / 60 % 60, 2, 10, zero).arg(s % 60, 2, 10, zero);
    return QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, zero);
}

// ---------------------------------------------------------------- Полоса времени

SeekBar::SeekBar(QWidget *parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("playerSeek"));
    setAccessibleName(QStringLiteral("Время"));
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

QSize SeekBar::sizeHint() const { return {px(300), px(18)}; }

void SeekBar::setDuration(qint64 ms)
{
    m_duration = std::max<qint64>(0, ms);
    update();
}

void SeekBar::setPosition(qint64 ms)
{
    if (m_position == ms)
        return;
    m_position = ms;
    update();
}

void SeekBar::setReady(const QVector<QPair<double, double>> &parts)
{
    if (m_ready == parts)
        return;
    m_ready = parts;
    update();
}

QRectF SeekBar::track() const
{
    const double h = px(5), side = px(7);
    return {side, (height() - h) / 2, std::max(1.0, width() - 2 * side), h};
}

qint64 SeekBar::timeAt(double x) const
{
    const QRectF t = track();
    return qint64(std::clamp((x - t.left()) / t.width(), 0.0, 1.0) * double(m_duration));
}

void SeekBar::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF t = track();
    p.fillRect(t, QColor(0x4A, 0x52, 0x58));
    for (const auto &[a, b] : m_ready)
        p.fillRect(QRectF(t.left() + t.width() * a, t.top(), std::max(1.0, t.width() * (b - a)), t.height()), QColor(0x8F, 0x9A, 0xA1));
    if (m_duration <= 0)
        return;
    const double x = t.left() + t.width() * std::clamp(double(position()) / double(m_duration), 0.0, 1.0);
    p.fillRect(QRectF(t.left(), t.top(), x - t.left(), t.height()), colors::brand);
    p.setPen(Qt::NoPen);
    p.setBrush(Qt::white);
    const double r = px(m_drag >= 0 || m_hover >= 0 ? 6 : 5);
    p.drawEllipse(QPointF(x, t.center().y()), r, r);
}

void SeekBar::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton || m_duration <= 0)
        return;
    m_drag = timeAt(e->position().x());
    update();
}

void SeekBar::mouseMoveEvent(QMouseEvent *e)
{
    if (m_duration <= 0)
        return;
    m_hover = timeAt(e->position().x());
    if (m_drag >= 0)
        m_drag = m_hover;
    const double at = double(m_hover) / double(m_duration);
    const bool here = std::any_of(m_ready.begin(), m_ready.end(), [at](const auto &r) { return r.first <= at && at < r.second; });
    QToolTip::showText(e->globalPosition().toPoint() - QPoint(0, px(34)), here ? clockText(m_hover) : clockText(m_hover) + QStringLiteral(" — ещё не загружено"), this);
    update();
}

void SeekBar::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton || m_drag < 0)
        return;
    const qint64 to = timeAt(e->position().x());
    m_drag = -1;
    m_position = to;
    update();
    emit sought(to);
}

void SeekBar::leaveEvent(QEvent *)
{
    m_hover = -1;
    update();
}

// ---------------------------------------------------------------- Панель

QToolButton *PlayerBar::button(const char *name, const QString &tip)
{
    auto *b = new QToolButton;
    b->setObjectName(QLatin1String(name));
    b->setToolTip(tip);
    b->setAccessibleName(tip);
    b->setAutoRaise(true);
    b->setFocusPolicy(Qt::NoFocus); // клавиши всегда управляют фильмом
    b->setIconSize(QSize(px(18), px(18)));
    return b;
}

QToolButton *PlayerBar::menuButton(const char *name, const QString &text, const QString &tip)
{
    QToolButton *b = button(name, tip);
    b->setText(text);
    b->setToolButtonStyle(Qt::ToolButtonTextOnly);
    b->setPopupMode(QToolButton::InstantPopup);
    auto *m = new QMenu(b);
    m->setObjectName(QLatin1String(name) + QStringLiteral("Menu"));
    b->setMenu(m);
    return b;
}

PlayerBar::PlayerBar(QWidget *parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("playerBar"));
    setStyleSheet(QStringLiteral("#playerBar QLabel { color: #D9DEE2; }"
                                 "#playerBar QToolButton { color: #D9DEE2; background: transparent; border: none; padding: %1px %2px; border-radius: 3px; }"
                                 "#playerBar QToolButton:hover { background: #3B444A; }"
                                 "#playerBar QToolButton:pressed { background: #4A545B; }"
                                 "#playerBar QToolButton:disabled { color: #6C757B; }"
                                 "#playerBar QToolButton::menu-indicator { image: none; }"
                                 "#playerBar QSlider::groove:horizontal { height: %3px; background: #4A5258; }"
                                 "#playerBar QSlider::sub-page:horizontal { background: #C9D0D5; }"
                                 "#playerBar QSlider::handle:horizontal { background: white; width: %4px; margin: -%5px 0; border-radius: %6px; }")
                      .arg(px(4)).arg(px(5)).arg(px(3)).arg(px(10)).arg(px(4)).arg(px(5) - 1));

    seek = new SeekBar;
    previous = button("playerPrevious", QStringLiteral("Предыдущий файл (P)"));
    previous->setIcon(icon(Glyph::Previous, QColor(0xE6, 0xEA, 0xED)));
    play = button("playerPlay", QStringLiteral("Смотреть или приостановить (пробел)"));
    play->setIconSize(QSize(px(22), px(22)));
    next = button("playerNext", QStringLiteral("Следующий файл (N)"));
    next->setIcon(icon(Glyph::Next, QColor(0xE6, 0xEA, 0xED)));
    time = new QLabel;
    time->setObjectName(QStringLiteral("playerTime"));
    status = new QLabel;
    status->setObjectName(QStringLiteral("playerStatus"));
    status->setTextFormat(Qt::PlainText);
    status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    files = menuButton("playerFiles", QStringLiteral("Файлы"), QStringLiteral("Что ещё есть в торренте"));
    audio = menuButton("playerAudio", QStringLiteral("Звук"), QStringLiteral("Звуковая дорожка"));
    subtitles = menuButton("playerSubtitles", QStringLiteral("Субтитры"), QStringLiteral("Субтитры"));
    rate = menuButton("playerRate", QStringLiteral("1×"), QStringLiteral("Скорость воспроизведения"));
    mute = button("playerMute", QStringLiteral("Выключить или включить звук (M)"));
    volume = new QSlider(Qt::Horizontal);
    volume->setObjectName(QStringLiteral("playerVolume"));
    volume->setAccessibleName(QStringLiteral("Громкость"));
    volume->setToolTip(QStringLiteral("Громкость (стрелки вверх и вниз)"));
    volume->setRange(0, 100);
    volume->setFixedWidth(px(84));
    volume->setFocusPolicy(Qt::NoFocus);
    full = button("playerFull", QStringLiteral("Во весь экран (F или двойной щелчок)"));

    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(px(6), px(4), px(6), px(5));
    l->setSpacing(px(1));
    l->addWidget(seek);
    auto *row = new QHBoxLayout;
    row->setSpacing(px(2));
    row->addWidget(previous);
    row->addWidget(play);
    row->addWidget(next);
    row->addSpacing(px(6));
    row->addWidget(time);
    row->addSpacing(px(12));
    row->addWidget(status, 1);
    row->addSpacing(px(8));
    for (QToolButton *b : {files, audio, subtitles, rate})
        row->addWidget(b);
    row->addSpacing(px(6));
    row->addWidget(mute);
    row->addWidget(volume);
    row->addWidget(full);
    l->addLayout(row);
    setPlaying(false);
    setMuted(false);
    setFullScreen(false);
}

void PlayerBar::setPlaying(bool on) { play->setIcon(icon(on ? Glyph::Pause : Glyph::Play, Qt::white)); }
void PlayerBar::setMuted(bool on) { mute->setIcon(icon(on ? Glyph::Muted : Glyph::Volume, QColor(0xE6, 0xEA, 0xED))); }
void PlayerBar::setFullScreen(bool on) { full->setIcon(icon(on ? Glyph::Windowed : Glyph::FullScreen, QColor(0xE6, 0xEA, 0xED))); }

void PlayerBar::setStatus(const QString &text, bool warning)
{
    const QString color = warning ? QStringLiteral("#FFC861") : QStringLiteral("#A9B3B9");
    if (status->property("tone").toString() != color) {
        status->setProperty("tone", color);
        status->setStyleSheet(QStringLiteral("color: %1;").arg(color));
    }
    if (text == m_status)
        return;
    m_status = text;
    elide();
}

void PlayerBar::elide()
{
    const QString shown = status->fontMetrics().elidedText(m_status, Qt::ElideRight, std::max(0, status->width()));
    status->setText(shown);
    status->setToolTip(shown == m_status ? QString() : m_status);
    status->setAccessibleName(m_status);
}

void PlayerBar::resizeEvent(QResizeEvent *e)
{
    QWidget::resizeEvent(e);
    QMetaObject::invokeMethod(this, &PlayerBar::elide, Qt::QueuedConnection); // когда разложатся соседи
}

void PlayerBar::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), QColor(0x24, 0x2B, 0x30));
}

} // namespace nord::ui
