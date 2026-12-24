#include "ui/PlayerWindow.h"

#include <QApplication>
#include <QAudioDevice>
#include <QAudioOutput>
#include <QCloseEvent>
#include <QDateTime>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QLocale>
#include <QMediaDevices>
#include <QMediaMetaData>
#include <QMediaPlayer>
#include <QMenu>
#include <QProgressBar>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QSlider>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QVideoFrame>
#include <QVideoSink>
#include <QVideoWidget>

#include <algorithm>

#include "core/Engine.h"
#include "core/Format.h"
#include "core/StreamPipe.h"
#include "platform/Shell.h"
#include "ui/AddTorrentDialog.h"
#include "ui/Icons.h"
#include "ui/PlayerControls.h"
#include "ui/TaskModel.h"
#include "ui/Theme.h"

namespace nord::ui {

static qint64 clockNow() { return QDateTime::currentMSecsSinceEpoch(); }
static QString nameOf(const FileEntry &f) { return f.path.section(QLatin1Char('/'), -1); }
static QString menuText(QString s) { return s.replace(QLatin1Char('&'), QLatin1String("&&")); }

// Файл из торрента может оказаться хитрым списком, который велит плееру обратиться к чужому адресу.
// Запрещаем FFmpeg открывать что-либо, кроме данных, которые даём сами. Qt читает эту переменную, пока
// открывает файл; потом убираем её, чтобы не досталась программам, которые мы запускаем.
static constexpr char kProtocols[] = "QT_FFMPEG_PROTOCOL_WHITELIST";

PlayerWindow::PlayerWindow(Engine *engine, const TaskModel *model, const Settings &settings, const QString &stateFile)
    : m_engine(engine), m_model(model), m_settings(settings), m_stateFile(stateFile), m_layout(new QVBoxLayout(this)), m_pages(new QStackedWidget),
      m_video(new QVideoWidget), m_icon(new QLabel), m_title(new QLabel), m_text(new QLabel), m_progress(new QProgressBar), m_again(new QPushButton),
      m_elsewhere(new QPushButton(QStringLiteral("Открыть в другой программе"))), m_bar(new PlayerBar), m_tick(new QTimer(this)), m_hide(new QTimer(this)),
      m_click(new QTimer(this))
{
    setObjectName(QStringLiteral("playerWindow"));
    setWindowTitle(QStringLiteral("NordTorrent"));
    setWindowIcon(appIcon());
    setAttribute(Qt::WA_DeleteOnClose);
    setMinimumSize(px(430), px(270));
    QPalette dark = palette();
    dark.setColor(QPalette::Window, QColor(0x12, 0x16, 0x19));
    setPalette(dark);
    setAutoFillBackground(true);

    // Страница вместо картинки: открываем файл, играет музыка, случилась ошибка.
    auto *note = new QWidget;
    auto *n = new QVBoxLayout(note);
    n->setContentsMargins(px(30), px(20), px(30), px(20));
    n->addStretch(1);
    n->addWidget(m_icon, 0, Qt::AlignHCenter);
    m_title->setObjectName(QStringLiteral("playerTitle"));
    m_text->setObjectName(QStringLiteral("playerMessage"));
    for (QLabel *l : {m_title, m_text}) {
        l->setTextFormat(Qt::PlainText);
        l->setAlignment(Qt::AlignCenter);
        l->setWordWrap(true);
        n->addWidget(l);
    }
    QFont big = m_title->font();
    big.setPointSizeF(big.pointSizeF() * 1.25);
    m_title->setFont(big);
    m_title->setStyleSheet(QStringLiteral("color: #F1F4F6;"));
    m_text->setStyleSheet(QStringLiteral("color: #A9B3B9;"));
    m_progress->setObjectName(QStringLiteral("playerProgress"));
    m_progress->setTextVisible(false);
    m_progress->setRange(0, 0);
    m_progress->setFixedSize(px(260), px(4));
    m_progress->setStyleSheet(QStringLiteral("QProgressBar { background: #39424A; border: none; } QProgressBar::chunk { background: %1; width: %2px; }").arg(colors::brand.name()).arg(px(40)));
    n->addSpacing(px(8));
    n->addWidget(m_progress, 0, Qt::AlignHCenter);
    auto *choice = new QHBoxLayout;
    choice->addStretch(1);
    m_again->setObjectName(QStringLiteral("playerAgain"));
    m_elsewhere->setObjectName(QStringLiteral("playerElsewhere"));
    choice->addWidget(m_again);
    choice->addWidget(m_elsewhere);
    choice->addStretch(1);
    n->addLayout(choice);
    n->addStretch(1);

    m_pages->addWidget(note);
    m_pages->addWidget(m_video);
    m_layout->setContentsMargins(0, 0, 0, 0);
    m_layout->setSpacing(0);
    m_layout->addWidget(m_pages, 1);
    m_layout->addWidget(m_bar);
    for (QWidget *w : {static_cast<QWidget *>(m_video), note}) {
        w->setMouseTracking(true);
        w->installEventFilter(this);
    }
    m_bar->installEventFilter(this);

    connect(m_again, &QPushButton::clicked, this, [this] {
        if (m_phase == Phase::Ended)
            seekTo(0);
        else if (m_index >= 0)
            open(m_index, m_lastPos);
    });
    connect(m_elsewhere, &QPushButton::clicked, this, [this] {
        if (m_index >= 0)
            emit elsewhereRequested(m_task, folder() + QLatin1Char('/') + m_list.at(m_index).path);
    });
    connect(m_bar->play, &QToolButton::clicked, this, &PlayerWindow::toggle);
    connect(m_bar->previous, &QToolButton::clicked, this, [this] { step(-1); });
    connect(m_bar->next, &QToolButton::clicked, this, [this] { step(1); });
    connect(m_bar->seek, &SeekBar::sought, this, &PlayerWindow::seekTo);
    connect(m_bar->volume, &QSlider::valueChanged, this, [this](int v) {
        setMuted(false);
        setVolume(v);
    });
    connect(m_bar->mute, &QToolButton::clicked, this, [this] { setMuted(!m_muted); });
    connect(m_bar->full, &QToolButton::clicked, this, [this] { setFull(!isFullScreen()); });
    for (const double r : {0.5, 0.75, 1.0, 1.25, 1.5, 2.0}) {
        const QString text = QLocale(QLocale::Russian).toString(r) + QStringLiteral("×");
        m_bar->rate->menu()->addAction(text, this, [this, r, text] {
            m_rate = r;
            m_bar->rate->setText(text);
            if (m_player)
                m_player->setPlaybackRate(r);
        });
    }

    connect(m_engine, &Engine::streamOpened, this, [this](quint64 token, const StreamInfo &info, const QString &error) {
        if (token != m_token || !token)
            return;
        m_token = 0;
        if (info.busy) { // торрент только что добавлен или проверяется
            m_text->setText(error);
            QTimer::singleShot(500, this, [this, at = m_index, file = currentFile(), task = m_task] {
                if (m_phase == Phase::Opening && !m_token && at == m_index && task == m_task)
                    ask(file);
            });
            return;
        }
        if (!error.isEmpty())
            return fail(error);
        m_info = info;
        startPlayer();
    });
    connect(m_engine, &Engine::streamUpdated, this, [this](const StreamState &s) {
        if (s.key != m_info.key || s.key.isEmpty())
            return;
        m_state = s;
        QVector<QPair<double, double>> parts;
        for (const auto &[a, b] : s.ready)
            parts.push_back({double(a) / double(s.size), double(b) / double(s.size)});
        m_bar->seek->setReady(parts);
        tick();
    });
    connect(m_engine, &Engine::streamClosed, this, [this](const QString &key, const QString &why) {
        if (key == m_info.key && !key.isEmpty())
            fail(why);
    });
    connect(m_engine, &Engine::fileRead, this, [this](quint64 token, const QByteArray &text) {
        if (token != m_cuesToken || !token)
            return;
        loadSubtitles(text, m_cuesName);
        if (text.isEmpty())
            flash(QStringLiteral("Не удалось загрузить субтитры"));
    });

    m_tick->setInterval(100);
    connect(m_tick, &QTimer::timeout, this, &PlayerWindow::tick);
    m_hide->setSingleShot(true);
    m_hide->setInterval(2500);
    connect(m_hide, &QTimer::timeout, this, [this] {
        if (!isFullScreen())
            return;
        if (!m_wantPlay || m_starved || m_phase != Phase::Ready || m_bar->underMouse() || QApplication::activePopupWidget()) {
            m_hide->start();
            return;
        }
        m_bar->hide();
        m_video->setCursor(Qt::BlankCursor);
    });
    m_click->setSingleShot(true);
    connect(m_click, &QTimer::timeout, this, &PlayerWindow::toggle);

    QSettings s(m_stateFile, QSettings::IniFormat);
    m_volume = std::clamp(s.value(QStringLiteral("player/volume"), 80).toInt(), 0, 100);
    m_muted = s.value(QStringLiteral("player/muted")).toBool();
    m_audioLanguage = s.value(QStringLiteral("player/audio")).toString();
    m_subtitleLanguage = s.value(QStringLiteral("player/subtitles")).toString();
    setVolume(m_volume);
    m_bar->setMuted(m_muted);
    if (!restoreGeometry(s.value(QStringLiteral("player/geometry")).toByteArray())) {
        const QRect area = screen()->availableGeometry();
        const int w = std::min(px(860), area.width() * 8 / 10);
        resize(w, std::min(w * 9 / 16 + m_bar->sizeHint().height(), area.height() * 8 / 10));
        move(area.center() - rect().center());
    }
}

PlayerWindow::~PlayerWindow() { shut(); }

// ---------------------------------------------------------------- Что смотрим

void PlayerWindow::play(const QString &task, int file)
{
    const TaskInfo *t = m_model->find(task);
    if (!t)
        return;
    if (task == m_task && file >= 0 && file == currentFile() && m_phase != Phase::Idle && m_phase != Phase::Failed) {
        m_phase == Phase::Ended ? seekTo(0) : (m_wantPlay ? void() : toggle()); // уже открыт
        return;
    }
    shut();
    m_task = task;
    m_meta = t->meta;
    m_folder = t->savePath;
    m_list = media::playlist(*t->meta);
    m_index = -1;
    m_lastPos = 0;
    const auto find = [this](int number) {
        for (int i = 0; i < m_list.size(); ++i)
            if (m_list[i].index == number)
                return i;
        return -1;
    };
    int at = find(file);
    if (at < 0 && file >= 0) // файл указан прямо, хотя сам список его пропускает
        for (const FileEntry &f : t->meta->files)
            if (f.index == file) {
                m_list.prepend(f);
                at = 0;
            }
    if (at < 0) // с последнего места; если тот файл досмотрен — со следующего
        for (const Place &p : places()) {
            if (p.task != task)
                continue;
            at = find(p.file);
            if (at >= 0 && p.total > 0 && p.at * 100 >= p.total * 95)
                at = std::max(at, following(at));
            break;
        }
    if (at < 0)
        at = following(-1); // первый из выбранных для загрузки
    m_wantPlay = true;
    if (m_list.isEmpty()) {
        fillFiles();
        setWindowTitle(QStringLiteral("%1 — NordTorrent").arg(t->name));
        fail(QStringLiteral("В этом торренте нет видео и музыки."));
        return;
    }
    open(std::max(0, at));
}

// Следующий файл, который загружается; −1 — такого нет. Снятое пользователем само не включается.
int PlayerWindow::following(int index) const
{
    const TaskInfo *t = m_model->find(m_task);
    for (int i = index + 1; t && i < m_list.size(); ++i)
        if (t->priorities.value(m_list.at(i).index, PrioNormal) > 0)
            return i;
    return -1;
}

QString PlayerWindow::folder() const
{
    const TaskInfo *t = m_model->find(m_task); // пока шёл просмотр, загрузка могла закончиться и переехать
    return t ? t->savePath : m_folder;
}

int PlayerWindow::currentFile() const { return m_index >= 0 && m_index < m_list.size() ? m_list.at(m_index).index : -1; }

void PlayerWindow::open(int index, qint64 from)
{
    shut();
    m_index = index;
    const FileEntry &f = m_list.at(index);
    setWindowTitle(QStringLiteral("%1 — NordTorrent").arg(nameOf(f)));
    m_from = std::max<qint64>(0, from);
    if (from < 0 && m_settings.resumePlayback)
        for (const Place &p : places())
            if (p.task == m_task && p.file == f.index && p.at > 10000 && p.at * 100 < p.total * 95)
                m_from = p.at;
    m_phase = Phase::Opening;
    m_recoveries = 0;
    m_lastPos = m_from;
    m_cues.clear();
    m_cuesName.clear();
    m_cuesToken = 0;
    fillFiles();
    fillTracks();
    m_bar->seek->setDuration(0);
    m_bar->seek->setReady({});
    m_bar->previous->setEnabled(index > 0);
    m_bar->next->setEnabled(following(index) >= 0);
    message(nameOf(f), QStringLiteral("Открываем файл…"));
    m_tick->start();
    ask(f.index);
    refresh();
}

void PlayerWindow::ask(int file)
{
    m_token = nextToken();
    m_engine->post([task = m_task, file, token = m_token](Engine &e) { e.openStream(task, file, token, false); });
}

void PlayerWindow::shut()
{
    savePlace();
    if (m_token)
        m_engine->post([token = m_token](Engine &e) { e.cancelStream(token); });
    m_token = 0;
    if (!m_info.key.isEmpty()) {
        m_info.pipe->close(); // плеер, который ждёт данных, сразу освободится
        m_engine->post([key = m_info.key](Engine &e) { e.closeStream(key); });
    }
    stopPlayer();
    m_info = {};
    m_state = {};
    m_phase = Phase::Idle;
    m_tick->stop();
    shell::keepDisplayOn(false);
}

void PlayerWindow::stopPlayer()
{
    m_loaded = m_starved = m_holding = false;
    m_waker.stop();
    if (!m_cueShown.isEmpty())
        m_video->videoSink()->setSubtitleText({});
    m_cueShown.clear();
    if (!m_player)
        return;
    m_player->disconnect(this);
    m_player->setVideoOutput(nullptr);
    delete m_player; // вместе со звуковым выходом
    qunsetenv(kProtocols);
    m_player = nullptr;
    m_audio = nullptr;
    m_device.reset(); // после плеера: он читает до последнего
}

void PlayerWindow::startPlayer()
{
    stopPlayer();
    qputenv(kProtocols, "none");
    m_player = new QMediaPlayer(this);
    if (const QAudioDevice device = QMediaDevices::defaultAudioOutput(); !device.isNull()) {
        m_audio = new QAudioOutput(device, m_player);
        m_player->setAudioOutput(m_audio);
        setVolume(m_volume);
        m_audio->setMuted(m_muted);
        m_waker.start(QString::fromUtf8(device.id()));
        m_soundAt = clockNow();
        auto *devices = new QMediaDevices(m_player); // подключили наушники — звук идёт в них
        connect(devices, &QMediaDevices::audioOutputsChanged, m_player, [this] {
            if (m_audio && !QMediaDevices::defaultAudioOutput().isNull())
                m_audio->setDevice(QMediaDevices::defaultAudioOutput());
        });
    }
    m_player->setVideoOutput(m_video);
    connect(m_video->videoSink(), &QVideoSink::videoFrameChanged, m_player, [this](const QVideoFrame &f) {
        if (f.isValid() && m_phase == Phase::Ready && m_pages->currentWidget() != m_video)
            m_pages->setCurrentWidget(m_video);
    });
    // Отложенно: эти сигналы приходят изнутри плеера, а мы можем захотеть его удалить.
    connect(m_player, &QMediaPlayer::mediaStatusChanged, this, [this, p = m_player](QMediaPlayer::MediaStatus s) {
        if (p != m_player)
            return;
        if (s == QMediaPlayer::LoadedMedia && !m_loaded)
            loaded();
        else if (s == QMediaPlayer::EndOfMedia && m_loaded)
            finished();
    }, Qt::QueuedConnection);
    connect(m_player, &QMediaPlayer::errorOccurred, this, [this, p = m_player] {
        if (p != m_player)
            return;
        if (!m_loaded)
            fail(QStringLiteral("Не удалось разобрать этот файл. Возможно, он повреждён или записан в незнакомом формате."));
        else if (clockNow() > m_quietUntil)
            recover();
    }, Qt::QueuedConnection);
    connect(m_player, &QMediaPlayer::durationChanged, this, [this](qint64 ms) { m_bar->seek->setDuration(ms); });
    connect(m_player, &QMediaPlayer::tracksChanged, this, &PlayerWindow::fillTracks);
    m_player->setPlaybackRate(m_rate);
    m_device = std::make_unique<StreamDevice>(m_info.pipe);
    m_player->setSourceDevice(m_device.get(), QUrl::fromLocalFile(m_info.name)); // имя подсказывает формат
}

static QString languageCode(const QMediaMetaData &d)
{
    const auto l = d.value(QMediaMetaData::Language).value<QLocale::Language>();
    return l == QLocale::AnyLanguage || l == QLocale::C ? QString() : QLocale::languageToCode(l);
}

void PlayerWindow::loaded()
{
    m_loaded = true;
    qunsetenv(kProtocols);
    m_phase = Phase::Ready;
    m_bar->seek->setDuration(m_player->duration());

    // Язык, выбранный для прошлой серии.
    const auto pick = [](const QList<QMediaMetaData> &tracks, const QString &language) {
        for (int i = 0; i < tracks.size() && !language.isEmpty(); ++i)
            if (languageCode(tracks[i]) == language)
                return i;
        return -1;
    };
    if (const int a = pick(m_player->audioTracks(), m_audioLanguage); a >= 0 && a != m_player->activeAudioTrack())
        m_player->setActiveAudioTrack(a);
    m_player->setActiveSubtitleTrack(pick(m_player->subtitleTracks(), m_subtitleLanguage));
    fillTracks();

    if (!m_player->hasVideo())
        showTrack();
    m_movedAt = m_steadySince = clockNow();
    if (m_from > 0 && m_from < m_player->duration()) {
        m_player->setPosition(m_from);
    } else {
        m_starveAt = m_state.readPos;
        m_starved = !enough();
    }
    m_from = 0;
    run();
    refresh();
}

void PlayerWindow::showTrack()
{
    const QMediaMetaData about = m_player->metaData();
    const QString title = about.stringValue(QMediaMetaData::Title);
    message(title.isEmpty() ? m_info.name : title, about.stringValue(QMediaMetaData::ContributingArtist));
    m_icon->setPixmap(pixmap(Glyph::Note, colors::brand, px(64), devicePixelRatioF()));
    m_progress->hide();
}

void PlayerWindow::run()
{
    const bool on = m_wantPlay && !m_starved;
    const qint64 now = clockNow();
    const bool playing = m_player->playbackState() == QMediaPlayer::PlayingState;
    if (on && !playing && m_audio && !m_waker.working() && now - m_soundAt > 5000) { // после долгой паузы колонка могла уснуть
        m_waker.start(QString::fromUtf8(m_audio->device().id()));
        m_soundAt = now;
    }
    m_holding = on && !playing && !m_waker.ready();
    if (!on || m_holding)
        return m_player->pause();
    if (!playing)
        m_playedSince = now;
    m_movedAt = now;
    m_player->play();
}

// ---------------------------------------------------------------- Хватает ли данных

qint64 PlayerWindow::readyUntil(qint64 at) const
{
    for (const auto &[a, b] : m_state.ready)
        if (a <= at && at < b)
            return b;
    return at;
}

// Запас зависит от того, успевает ли загрузка за фильмом: если да, хватит нескольких секунд.
bool PlayerWindow::enough()
{
    m_percent = 100;
    if (m_state.size <= 0)
        return false;
    const qint64 until = readyUntil(m_starveAt);
    if (m_state.complete() || until >= m_state.size)
        return true;
    const double perSecond = duration() > 0 ? double(m_state.size) * 1000 / double(duration()) : 512 * 1024;
    const double pace = m_state.speed / perSecond / std::max(0.5, m_rate);
    const double seconds = pace > 1.5 ? 4 : (pace > 1.05 ? 8 : 10 + (1 - std::min(1.0, pace)) * 25);
    const double need = std::min({perSecond * seconds, 96.0 * 1024 * 1024, double(m_state.size - m_starveAt)});
    const double have = double(until - m_starveAt);
    m_percent = int(std::clamp(have * 100 / std::max(1.0, need), 0.0, 100.0));
    return have >= need;
}

void PlayerWindow::tick()
{
    if (m_phase != Phase::Ready || !m_player) {
        refresh();
        return;
    }
    const qint64 now = clockNow(), pos = m_player->position();
    const bool playing = m_player->playbackState() == QMediaPlayer::PlayingState;
    if (m_holding && m_waker.ready())
        run();
    if (pos != m_lastPos && playing) {
        m_lastPos = pos;
        m_movedAt = m_soundAt = now;
        if (now - m_playedSince > 2000)
            m_waker.stop();
        if (now - m_steadySince > 15000)
            m_recoveries = 0;
    }
    if (m_starved) {
        // После перемотки плеер сначала заглядывает в оглавление, а потом читает уже другое место.
        if (m_state.readPos < m_starveAt || m_state.readPos > readyUntil(m_starveAt))
            m_starveAt = m_state.readPos;
        if (enough()) {
            m_starved = false;
            run();
        }
    } else if (playing && m_state.waiting && now - m_movedAt > 700) {
        m_starved = true;
        m_starveAt = m_state.readPos;
        enough();
        m_player->pause();
        wake();
    } else if (playing && !m_state.waiting && now - m_movedAt > 5000) {
        recover(); // данные есть, а картинка стоит: чтение оборвалось
    }
    if (!m_cues.isEmpty() || !m_cueShown.isEmpty()) {
        const QString text = media::cueAt(m_cues, pos);
        if (text != m_cueShown) {
            m_cueShown = text;
            m_video->videoSink()->setSubtitleText(text);
        }
    }
    refresh();
}

// Чтение сорвалось: повторяем с того же места.
void PlayerWindow::recover()
{
    if (!m_player || !m_loaded || m_phase != Phase::Ready)
        return;
    if (++m_recoveries > 6)
        return fail(QStringLiteral("Не удалось продолжить просмотр: файл не читается."));
    m_steadySince = m_movedAt = clockNow();
    m_quietUntil = m_steadySince + 300;
    QTimer::singleShot(300, m_player, [this] {
        if (m_phase != Phase::Ready)
            return;
        m_device->reposition([this] { m_player->setPosition(m_lastPos); });
        run();
    });
}

// ---------------------------------------------------------------- Управление

qint64 PlayerWindow::position() const { return m_player && m_loaded ? m_player->position() : m_lastPos; }
qint64 PlayerWindow::duration() const { return m_player && m_loaded ? m_player->duration() : 0; }
QImage PlayerWindow::frame() const { return m_video->videoSink()->videoFrame().toImage(); }
QString PlayerWindow::subtitleText() const { return m_video->videoSink()->subtitleText(); }

void PlayerWindow::toggle()
{
    if (m_phase == Phase::Ended)
        return seekTo(0);
    if (m_phase != Phase::Ready && m_phase != Phase::Opening)
        return;
    m_wantPlay = !m_wantPlay;
    m_movedAt = clockNow();
    if (m_player && m_loaded && !m_starved)
        run();
    if (!m_wantPlay)
        savePlace();
    wake();
    refresh();
}

void PlayerWindow::seekTo(qint64 ms)
{
    if (!m_player || !m_loaded)
        return;
    if (m_phase == Phase::Ended) {
        m_phase = Phase::Ready;
        m_wantPlay = true;
        m_tick->start();
        if (m_player->hasVideo())
            m_pages->setCurrentWidget(m_video);
        else
            showTrack();
    }
    const qint64 to = std::clamp<qint64>(ms, 0, std::max<qint64>(0, m_player->duration() - 300));
    m_lastPos = to;
    m_movedAt = clockNow();
    m_quietUntil = m_movedAt + 1500;
    m_starved = false;
    m_state.waiting = false; // прежние сведения к новому месту не относятся
    m_device->reposition([&] { m_player->setPosition(to); });
    run();
    m_bar->seek->setPosition(to);
    wake();
    refresh();
}

void PlayerWindow::finished()
{
    if (m_phase != Phase::Ready)
        return;
    if (m_lastPos + 3000 < m_player->duration() && !m_state.complete())
        return recover(); // оборванное чтение плеер принял за конец файла
    m_lastPos = m_player->duration();
    savePlace();
    if (const int then = following(m_index); m_settings.playNext && then >= 0)
        return open(then);
    m_phase = Phase::Ended;
    m_wantPlay = false;
    message(nameOf(m_list.at(m_index)), QStringLiteral("Просмотр закончен."), true);
    fillFiles();
    refresh();
}

void PlayerWindow::step(int by)
{
    const int to = by > 0 ? following(m_index) : m_index - 1;
    if (to < 0)
        return;
    m_wantPlay = true;
    open(to);
}

void PlayerWindow::setVolume(int percent)
{
    m_volume = std::clamp(percent, 0, 100);
    if (m_audio) // ползунок — по слуху, а не по мощности
        m_audio->setVolume(QAudio::convertVolume(float(m_volume) / 100, QAudio::LogarithmicVolumeScale, QAudio::LinearVolumeScale));
    const QSignalBlocker block(m_bar->volume);
    m_bar->volume->setValue(m_volume);
}

void PlayerWindow::setMuted(bool on)
{
    m_muted = on;
    if (m_audio)
        m_audio->setMuted(on);
    m_bar->setMuted(on);
}

void PlayerWindow::fail(const QString &why)
{
    const bool complete = m_state.complete();
    const qint64 at = m_lastPos;
    shut();
    m_lastPos = at;
    m_phase = Phase::Failed;
    message(m_index >= 0 ? nameOf(m_list.at(m_index)) : QString(), why, true);
    m_elsewhere->setVisible(complete);
    refresh();
}

void PlayerWindow::flash(const QString &text)
{
    m_note = text;
    m_noteUntil = clockNow() + 4000;
    wake();
    refresh();
}

void PlayerWindow::message(const QString &title, const QString &text, bool buttons)
{
    m_icon->setPixmap(pixmap(Glyph::Film, QColor(0x8F, 0x9A, 0xA1), px(52), devicePixelRatioF()));
    m_title->setText(title);
    m_text->setText(text);
    m_progress->setVisible(!buttons);
    m_again->setText(m_phase == Phase::Ended ? QStringLiteral("Смотреть ещё раз") : QStringLiteral("Попробовать ещё раз"));
    m_again->setVisible(buttons && m_index >= 0);
    m_elsewhere->setVisible(false);
    m_pages->setCurrentIndex(0);
}

// ---------------------------------------------------------------- Подписи и меню

void PlayerWindow::refresh()
{
    const bool ready = m_phase == Phase::Ready && m_player;
    const qint64 total = duration();
    m_bar->setPlaying(m_wantPlay && (ready || m_phase == Phase::Opening));
    m_bar->play->setEnabled(m_phase != Phase::Failed && m_phase != Phase::Idle);
    if (ready)
        m_bar->seek->setPosition(m_lastPos);
    const QString clock = total > 0 ? QStringLiteral("%1 / %2").arg(clockText(m_bar->seek->position()), clockText(total)) : QString();
    if (m_bar->time->text() != clock)
        m_bar->time->setText(clock);

    QString text;
    bool warning = false;
    const QString speed = m_state.speed > 0 ? QStringLiteral(" · ") + fmt::rateOrZero(m_state.speed) : QString();
    if (m_phase == Phase::Opening) {
        if (m_state.waiting)
            text = m_state.trouble.isEmpty() ? QStringLiteral("Загружаем начало файла") + speed : m_state.trouble;
        if (!m_info.key.isEmpty()) {
            const QString big = text.isEmpty() ? QStringLiteral("Открываем файл…") : text;
            if (m_text->text() != big)
                m_text->setText(big);
        }
        text.clear();
    } else if (ready && m_starved) {
        text = QStringLiteral("Буферизация %1 %").arg(m_percent) + speed;
        if (!m_state.trouble.isEmpty())
            text += QStringLiteral(". ") + m_state.trouble;
        warning = true;
    } else if (ready && !m_state.complete() && m_state.size > 0) {
        text = QStringLiteral("Загружено %1").arg(fmt::percent(double(m_state.done) / double(m_state.size))) + speed;
    }
    if (ready && !m_starved && (m_cuesToken || clockNow() < m_noteUntil))
        text = m_cuesToken ? QStringLiteral("Загружаем субтитры…") : m_note;
    m_bar->setStatus(text, warning);
    shell::keepDisplayOn(ready && m_wantPlay && m_player->hasVideo());
}

void PlayerWindow::fillFiles()
{
    QMenu *m = m_bar->files->menu();
    m->clear();
    QHash<int, int> seen; // номер файла → сколько процентов просмотрено
    for (const Place &p : places())
        if (p.task == m_task && p.total > 0)
            seen.insert(p.file, int(p.at * 100 / p.total));
    for (int i = 0; i < m_list.size(); ++i) {
        const int percent = seen.value(m_list[i].index, 0);
        QString name = menuText(nameOf(m_list[i]));
        if (percent >= 95)
            name += QStringLiteral("\tпросмотрен");
        else if (percent > 0)
            name += QStringLiteral("\t%1 %").arg(percent);
        QAction *a = m->addAction(name, this, [this, i] {
            if (i != m_index || m_phase == Phase::Failed) {
                m_wantPlay = true;
                open(i);
            } else if (m_phase == Phase::Ended) {
                seekTo(0);
            } else if (!m_wantPlay) {
                toggle();
            }
            QTimer::singleShot(0, this, &PlayerWindow::fillFiles); // щелчок снял отметку с текущего файла
        });
        a->setCheckable(true);
        a->setChecked(i == m_index);
    }
    const bool several = m_list.size() > 1;
    m_bar->files->setVisible(several);
    m_bar->previous->setVisible(several);
    m_bar->next->setVisible(several);
}

static QString languageName(QLocale::Language l)
{
    static const QHash<int, QString> known = {
        {QLocale::Russian, QStringLiteral("Русский")}, {QLocale::English, QStringLiteral("Английский")}, {QLocale::Ukrainian, QStringLiteral("Украинский")},
        {QLocale::Belarusian, QStringLiteral("Белорусский")}, {QLocale::Kazakh, QStringLiteral("Казахский")}, {QLocale::German, QStringLiteral("Немецкий")},
        {QLocale::French, QStringLiteral("Французский")}, {QLocale::Spanish, QStringLiteral("Испанский")}, {QLocale::Italian, QStringLiteral("Итальянский")},
        {QLocale::Portuguese, QStringLiteral("Португальский")}, {QLocale::Polish, QStringLiteral("Польский")}, {QLocale::Czech, QStringLiteral("Чешский")},
        {QLocale::Turkish, QStringLiteral("Турецкий")}, {QLocale::Japanese, QStringLiteral("Японский")}, {QLocale::Korean, QStringLiteral("Корейский")},
        {QLocale::Chinese, QStringLiteral("Китайский")}, {QLocale::Hindi, QStringLiteral("Хинди")}, {QLocale::Arabic, QStringLiteral("Арабский")},
        {QLocale::Hebrew, QStringLiteral("Иврит")}, {QLocale::Dutch, QStringLiteral("Нидерландский")}, {QLocale::Swedish, QStringLiteral("Шведский")},
        {QLocale::NorwegianBokmal, QStringLiteral("Норвежский")}, {QLocale::Danish, QStringLiteral("Датский")}, {QLocale::Finnish, QStringLiteral("Финский")}};
    if (const auto it = known.constFind(l); it != known.constEnd())
        return *it;
    const QString own = QLocale(l).nativeLanguageName();
    return own.isEmpty() ? QLocale::languageToString(l) : own.left(1).toUpper() + own.mid(1);
}

// «Русский — Дубляж». Язык и название дорожек записаны в самом файле.
static QString trackTitle(const QMediaMetaData &d, int number)
{
    QStringList out;
    const auto language = d.value(QMediaMetaData::Language).value<QLocale::Language>();
    if (language != QLocale::AnyLanguage && language != QLocale::C)
        out << languageName(language);
    const QString title = d.stringValue(QMediaMetaData::Title).simplified();
    if (!title.isEmpty())
        out << title;
    return out.isEmpty() ? QStringLiteral("Дорожка %1").arg(number + 1) : menuText(out.join(QStringLiteral(" — ")));
}

void PlayerWindow::fillTracks()
{
    QMenu *sound = m_bar->audio->menu(), *subs = m_bar->subtitles->menu();
    sound->clear();
    subs->clear();
    const bool ready = m_player && m_loaded;
    const auto entry = [this](QMenu *m, const QString &text, bool on, std::function<void()> run) {
        QAction *a = m->addAction(text, this, [this, run] {
            run();
            QTimer::singleShot(0, this, &PlayerWindow::fillTracks); // меню ещё открыто
        });
        a->setCheckable(true);
        a->setChecked(on);
    };
    const QList<QMediaMetaData> audio = ready ? m_player->audioTracks() : QList<QMediaMetaData>();
    for (int i = 0; i < audio.size(); ++i)
        entry(sound, trackTitle(audio[i], i), i == m_player->activeAudioTrack(), [this, i, language = languageCode(audio[i])] {
            m_audioLanguage = language;
            m_player->setActiveAudioTrack(i);
        });
    m_bar->audio->setVisible(audio.size() > 1);

    const auto inside = [this](int track, const QString &language) { // −1 — без субтитров
        m_subtitleLanguage = language;
        m_cues.clear();
        m_cuesName.clear();
        m_cuesToken = 0;
        m_player->setActiveSubtitleTrack(track);
    };
    const QList<QMediaMetaData> own = ready ? m_player->subtitleTracks() : QList<QMediaMetaData>();
    const int active = ready ? m_player->activeSubtitleTrack() : -1;
    entry(subs, QStringLiteral("Без субтитров"), active < 0 && m_cuesName.isEmpty(), [inside] { inside(-1, {}); });
    for (int i = 0; i < own.size(); ++i)
        entry(subs, trackTitle(own[i], i), i == active, [inside, i, language = languageCode(own[i])] { inside(i, language); });
    if (m_meta && m_index >= 0)
        for (const FileEntry &f : media::subtitlesFor(*m_meta, m_list.at(m_index)))
            entry(subs, menuText(nameOf(f)), nameOf(f) == m_cuesName, [this, file = f.index, name = nameOf(f)] {
                m_cuesName = name;
                useSubtitles(file);
            });
    subs->addSeparator();
    subs->addAction(QStringLiteral("Открыть файл субтитров…"), this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Файл субтитров"), folder(), QStringLiteral("Субтитры (*.srt *.vtt *.ass *.ssa);;Все файлы (*)"));
        QFile f(path);
        if (!path.isEmpty() && f.open(QIODevice::ReadOnly))
            loadSubtitles(f.read(8 * 1024 * 1024), QFileInfo(path).fileName());
    });
    m_bar->subtitles->setVisible(ready && m_player->hasVideo());
}

void PlayerWindow::useSubtitles(int file)
{
    m_cuesToken = nextToken();
    m_engine->post([task = m_task, file, token = m_cuesToken](Engine &e) { e.readFile(task, file, token); });
}

void PlayerWindow::loadSubtitles(const QByteArray &text, const QString &name)
{
    m_cuesToken = 0;
    m_cues = media::parseSubtitles(text);
    m_cuesName = m_cues.isEmpty() ? QString() : name;
    if (m_cues.isEmpty())
        flash(QStringLiteral("В этом файле нет субтитров"));
    if (!m_cues.isEmpty() && m_player && m_loaded)
        m_player->setActiveSubtitleTrack(-1);
    fillTracks();
}

// ---------------------------------------------------------------- Где остановились

QVector<PlayerWindow::Place> PlayerWindow::places() const
{
    QVector<Place> out;
    const QSettings s(m_stateFile, QSettings::IniFormat);
    for (const QString &line : s.value(QStringLiteral("player/places")).toStringList()) {
        const QStringList p = line.split(QLatin1Char('|'));
        if (p.size() == 4)
            out.push_back({p[0], p[1].toInt(), p[2].toLongLong(), p[3].toLongLong()});
    }
    return out;
}

void PlayerWindow::savePlace()
{
    if (!m_loaded || !m_player || m_player->duration() <= 0 || m_index < 0)
        return;
    const qint64 total = m_player->duration();
    const auto line = [](const QString &task, int file, qint64 at, qint64 all) { return QStringLiteral("%1|%2|%3|%4").arg(task).arg(file).arg(at).arg(all); };
    QStringList lines = {line(m_task, currentFile(), std::min(m_lastPos, total), total)};
    for (const Place &p : places())
        if ((p.task != m_task || p.file != currentFile()) && lines.size() < 300)
            lines << line(p.task, p.file, p.at, p.total);
    QSettings s(m_stateFile, QSettings::IniFormat);
    s.setValue(QStringLiteral("player/places"), lines);
}

// ---------------------------------------------------------------- Окно

void PlayerWindow::setFull(bool on)
{
    if (on == isFullScreen())
        return;
    if (on)
        m_wasMaximized = isMaximized();
    on ? showFullScreen() : (m_wasMaximized ? showMaximized() : showNormal());
}

// Во весь экран панель живёт в отдельном окошке поверх фильма и прячется сама.
void PlayerWindow::placeBar()
{
    const bool full = isFullScreen();
    m_bar->setFullScreen(full);
    if (full && !m_bar->isWindow()) {
        m_layout->removeWidget(m_bar);
        m_bar->setParent(this, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
        m_bar->setAttribute(Qt::WA_ShowWithoutActivating);
    } else if (!full && m_bar->isWindow()) {
        m_bar->setParent(this, Qt::Widget);
        m_layout->addWidget(m_bar);
        m_bar->show();
        m_video->unsetCursor();
        m_hide->stop();
    }
    if (full) {
        const QRect area = geometry();
        const int h = m_bar->sizeHint().height(), w = std::min(area.width(), px(1100));
        m_bar->setGeometry(area.center().x() - w / 2, area.bottom() - h + 1, w, h);
        wake();
    }
}

void PlayerWindow::wake()
{
    if (!isFullScreen() || !m_bar->isWindow())
        return;
    m_video->unsetCursor();
    if (!m_bar->isVisible())
        m_bar->show();
    m_bar->raise();
    m_hide->start();
}

bool PlayerWindow::eventFilter(QObject *o, QEvent *e)
{
    if (o == m_bar) { // во весь экран панель — отдельное окно, но клавиши управляют фильмом
        if (e->type() == QEvent::KeyPress) {
            keyPressEvent(static_cast<QKeyEvent *>(e));
            return true;
        }
        return QWidget::eventFilter(o, e);
    }
    switch (e->type()) {
    case QEvent::MouseMove: wake(); break;
    case QEvent::MouseButtonPress:
        if (static_cast<QMouseEvent *>(e)->button() == Qt::LeftButton)
            m_click->start(QApplication::doubleClickInterval()); // вдруг это двойной щелчок
        break;
    case QEvent::MouseButtonDblClick:
        m_click->stop();
        setFull(!isFullScreen());
        break;
    default: break;
    }
    return QWidget::eventFilter(o, e);
}

void PlayerWindow::keyPressEvent(QKeyEvent *e)
{
    const bool ctrl = e->modifiers() & Qt::ControlModifier;
    switch (e->key()) {
    case Qt::Key_Space:
    case Qt::Key_MediaPlay:
    case Qt::Key_MediaTogglePlayPause: toggle(); break;
    case Qt::Key_Left: seekTo(m_lastPos - (ctrl ? 60000 : 10000)); break;
    case Qt::Key_Right: seekTo(m_lastPos + (ctrl ? 60000 : 10000)); break;
    case Qt::Key_Home: seekTo(0); break;
    case Qt::Key_End: seekTo(duration() - 5000); break;
    case Qt::Key_Up: setVolume(m_volume + 5); break;
    case Qt::Key_Down: setVolume(m_volume - 5); break;
    case Qt::Key_M: setMuted(!m_muted); break;
    case Qt::Key_N:
    case Qt::Key_MediaNext: step(1); break;
    case Qt::Key_P:
    case Qt::Key_MediaPrevious: step(-1); break;
    case Qt::Key_F:
    case Qt::Key_F11:
    case Qt::Key_Return: setFull(!isFullScreen()); break;
    case Qt::Key_Escape: setFull(false); break;
    default: QWidget::keyPressEvent(e); return;
    }
    wake();
}

void PlayerWindow::wheelEvent(QWheelEvent *e)
{
    setVolume(m_volume + (e->angleDelta().y() > 0 ? 5 : -5));
    wake();
}

void PlayerWindow::changeEvent(QEvent *e)
{
    QWidget::changeEvent(e);
    if (e->type() == QEvent::WindowStateChange)
        QTimer::singleShot(0, this, &PlayerWindow::placeBar); // когда окно получит новый размер
}

void PlayerWindow::moveEvent(QMoveEvent *e)
{
    QWidget::moveEvent(e);
    if (m_bar->isWindow())
        placeBar();
}

void PlayerWindow::resizeEvent(QResizeEvent *e)
{
    QWidget::resizeEvent(e);
    if (m_bar->isWindow())
        placeBar();
}

void PlayerWindow::closeEvent(QCloseEvent *e)
{
    shut();
    QSettings s(m_stateFile, QSettings::IniFormat);
    if (!isFullScreen())
        s.setValue(QStringLiteral("player/geometry"), saveGeometry());
    s.setValue(QStringLiteral("player/volume"), m_volume);
    s.setValue(QStringLiteral("player/muted"), m_muted);
    s.setValue(QStringLiteral("player/audio"), m_audioLanguage);
    s.setValue(QStringLiteral("player/subtitles"), m_subtitleLanguage);
    QWidget::closeEvent(e);
}

} // namespace nord::ui
