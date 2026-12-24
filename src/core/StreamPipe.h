#pragma once
// Связь встроенного плеера с движком. Плеер читает файл из собственного потока и ждёт, пока
// движок добудет нужное место: прочтёт с диска или дождётся загрузки.

#include <QIODevice>

#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace nord {

class StreamPipe {
public:
    // need() вызывается из потока плеера, когда данных не хватило.
    StreamPipe(qint64 size, std::function<void()> need) : m_size(size), m_need(std::move(need)) {}

    qint64 size() const { return m_size; }
    // Сколько байт прочитано; 0 — место уже не нужно, −1 — просмотр закрыт. Вызывает плеер.
    qint64 read(qint64 at, char *to, qint64 max);
    bool atEnd(qint64 at) const; // читать отсюда больше нечего или незачем
    void close();                // все чтения возвращаются ни с чем; из любого потока

    // Перемотка, см. StreamDevice::reposition(). Между seekSent() и endSeek() чтение, которому не
    // хватило данных, не ждёт их: прежнее место плееру уже не нужно.
    void seekSent(); // плеер получил новое место
    void endSeek();  // из потока чтения; если нужно, дожидается seekSent()

    // Вызывает движок
    qint64 wanted() const; // какого места ждёт плеер; −1 — всё, что нужно, у него есть
    void put(qint64 at, std::shared_ptr<const char> data, qint64 size);

private:
    struct Chunk {
        qint64 begin = 0;
        qint64 end = 0;
        std::shared_ptr<const char> data;
    };
    bool abandoned(qint64 at) const;

    const qint64 m_size;
    const std::function<void()> m_need;
    mutable std::mutex m_lock;
    std::condition_variable m_changed;
    std::vector<Chunk> m_chunks; // последние части, к которым обращался плеер
    qint64 m_wanted = -1;
    int m_seeksSent = 0, m_seeksEnded = 0;
    std::chrono::steady_clock::time_point m_seekAt;
    bool m_closed = false;
};

// То же в виде устройства, которое понимает QMediaPlayer.
class StreamDevice : public QIODevice {
public:
    explicit StreamDevice(std::shared_ptr<StreamPipe> pipe, QObject *parent = nullptr);
    ~StreamDevice() override;

    // Перематывает плеер. seek — сама перемотка. Плеер читает файл в своём потоке и сначала доделывает
    // начатое чтение прежнего места, а если данных там нет, застрял бы на нём до их загрузки.
    void reposition(const std::function<void()> &seek);

    bool isSequential() const override { return false; }
    bool atEnd() const override { return m_pipe->atEnd(m_at); }
    qint64 size() const override { return m_pipe->size(); }
    bool seek(qint64 pos) override;

protected:
    qint64 readData(char *to, qint64 max) override;
    qint64 writeData(const char *, qint64) override { return -1; }

private:
    class Marker;
    std::shared_ptr<StreamPipe> m_pipe;
    qint64 m_at = 0;
    std::mutex m_markerLock;
    std::vector<std::unique_ptr<Marker>> m_markers; // последний — в потоке, который читает сейчас
};

} // namespace nord
