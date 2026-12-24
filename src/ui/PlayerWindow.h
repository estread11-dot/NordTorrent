#pragma once
// Встроенный плеер. Показывает видео и музыку из торрента, в том числе ещё не загруженные:
// данные добывает движок, см. EngineStream.cpp и StreamPipe.

#include <QImage>
#include <QWidget>

#include "core/Media.h"
#include "core/Settings.h"
#include "core/Types.h"
#include "platform/SoundWaker.h"

class QAudioOutput;
class QLabel;
class QMediaPlayer;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class QTimer;
class QVBoxLayout;
class QVideoWidget;

namespace nord {
class Engine;
class StreamDevice;
}

namespace nord::ui {

class PlayerBar;
class TaskModel;

class PlayerWindow : public QWidget {
    Q_OBJECT
public:
    PlayerWindow(Engine *engine, const TaskModel *model, const Settings &settings, const QString &stateFile);
    ~PlayerWindow() override;

    // file — номер файла в торренте; меньше нуля — продолжить там, где остановились.
    void play(const QString &task, int file);
    QString task() const { return m_task; }
    void setSettings(const Settings &s) { m_settings = s; }

    enum class Phase { Idle, Opening, Ready, Ended, Failed };
    Phase phase() const { return m_phase; }
    bool buffering() const { return m_starved; } // данных не хватило, ждём
    bool wantsPlay() const { return m_wantPlay; }
    qint64 position() const;
    qint64 duration() const;
    int currentFile() const;
    QImage frame() const; // то, что сейчас на экране, в исходном размере
    QString subtitleText() const;

signals:
    void elsewhereRequested(const QString &task, const QString &path); // «Открыть в другой программе»

protected:
    bool eventFilter(QObject *o, QEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void closeEvent(QCloseEvent *e) override;
    void changeEvent(QEvent *e) override;
    void moveEvent(QMoveEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;

private:
    void open(int index, qint64 from = -1); // from — с какого места, мс; −1 — с запомненного
    void ask(int file);                     // просит движок открыть файл
    int following(int index) const;
    QString folder() const;                 // где файлы торрента лежат сейчас
    void shut();                            // закрывает нынешний файл и запоминает место
    void startPlayer();
    void stopPlayer();
    void loaded();
    void showTrack(); // вместо картинки — название песни
    void run(); // играть или стоять, смотря по желанию пользователя и запасу данных
    void tick();
    void seekTo(qint64 ms);
    void toggle();
    void finished();
    void recover();
    void fail(const QString &why);
    void message(const QString &title, const QString &text, bool buttons = false);
    void flash(const QString &text);
    void setVolume(int percent);
    void setMuted(bool on);
    void setFull(bool on);
    void placeBar();
    void wake();       // показывает панель и указатель поверх полноэкранного фильма
    void step(int by); // следующий или предыдущий файл

    bool enough(); // хватит ли загруженного, чтобы смотреть без остановок
    qint64 readyUntil(qint64 at) const;
    void refresh(); // подписи и полоса времени
    void fillFiles();
    void fillTracks();
    void useSubtitles(int file); // из торрента
    void loadSubtitles(const QByteArray &text, const QString &name);

    struct Place { // где остановились
        QString task;
        int file = -1;
        qint64 at = 0;
        qint64 total = 0;
    };
    QVector<Place> places() const;
    void savePlace();

    Engine *m_engine;
    const TaskModel *m_model;
    Settings m_settings;
    QString m_stateFile;

    QString m_task;
    TorrentMetaPtr m_meta;
    QString m_folder;
    QVector<FileEntry> m_list;
    int m_index = -1;

    Phase m_phase = Phase::Idle;
    quint64 m_token = 0;
    StreamInfo m_info;
    StreamState m_state;

    QMediaPlayer *m_player = nullptr;
    std::unique_ptr<StreamDevice> m_device;
    QAudioOutput *m_audio = nullptr;
    shell::SoundWaker m_waker;
    bool m_holding = false;  // ждём, пока проснётся колонка
    qint64 m_soundAt = 0;    // когда звуковое устройство работало в последний раз
    qint64 m_playedSince = 0;
    bool m_loaded = false;
    bool m_wantPlay = true; // пользователь хочет смотреть
    bool m_starved = false;
    qint64 m_starveAt = 0;  // с этого байта файла данных не хватило
    int m_percent = 0;      // какая часть нужного запаса накоплена
    qint64 m_from = 0;
    qint64 m_lastPos = 0;
    qint64 m_movedAt = 0;
    qint64 m_quietUntil = 0; // ошибки чтения до этого мига вызваны перемоткой
    qint64 m_steadySince = 0;
    int m_recoveries = 0;
    double m_rate = 1;
    int m_volume = 80;
    bool m_muted = false;
    QString m_audioLanguage; // выбранный язык действует и для следующих серий
    QString m_subtitleLanguage;

    QVector<media::Cue> m_cues;
    QString m_cuesName;
    quint64 m_cuesToken = 0;
    QString m_note; // короткое сообщение на панели
    qint64 m_noteUntil = 0;
    QString m_cueShown;

    QVBoxLayout *m_layout;
    QStackedWidget *m_pages;
    QVideoWidget *m_video;
    QLabel *m_icon;
    QLabel *m_title;
    QLabel *m_text;
    QProgressBar *m_progress;
    QPushButton *m_again;
    QPushButton *m_elsewhere;
    PlayerBar *m_bar;
    QTimer *m_tick;
    QTimer *m_hide;
    QTimer *m_click;
    bool m_wasMaximized = false;
};

} // namespace nord::ui
