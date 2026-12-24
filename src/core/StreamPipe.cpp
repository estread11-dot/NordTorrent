#include "core/StreamPipe.h"

#include <QCoreApplication>
#include <QEvent>
#include <QThread>

#include <algorithm>
#include <cstring>

namespace nord {

using namespace std::chrono_literals;

static constexpr size_t kChunks = 3; // звук и картинка иногда лежат в соседних частях
static constexpr auto kSeekLimit = 2s; // если плеер так и не принял перемотку

qint64 StreamPipe::read(qint64 at, char *to, qint64 max)
{
    if (at < 0 || at >= m_size || max <= 0)
        return 0;
    std::unique_lock lock(m_lock);
    for (bool asked = false;;) {
        for (size_t i = 0; i < m_chunks.size(); ++i) {
            if (at < m_chunks[i].begin || at >= m_chunks[i].end)
                continue;
            std::rotate(m_chunks.begin(), m_chunks.begin() + std::ptrdiff_t(i), m_chunks.begin() + std::ptrdiff_t(i) + 1);
            const Chunk &c = m_chunks.front();
            const qint64 n = std::min(max, c.end - at);
            std::memcpy(to, c.data.get() + (at - c.begin), size_t(n));
            m_wanted = -1;
            if (m_seeksEnded < m_seeksSent)
                m_seekAt = std::chrono::steady_clock::now(); // прежнее чтение ещё продолжается
            return n;
        }
        if (m_closed || abandoned(at)) {
            m_wanted = -1;
            return m_closed ? -1 : 0;
        }
        m_wanted = at;
        if (!asked) {
            asked = true;
            lock.unlock();
            m_need();
            lock.lock();
            continue; // данные могли прийти, пока замок был открыт
        }
        m_changed.wait(lock);
    }
}

// Нужно ли бросить чтение этого места. Оглавление в конце файла дочитываем всегда: оно понадобится и
// на новом месте, а прочитать его второй раз FFmpeg уже не попробует.
bool StreamPipe::abandoned(qint64 at) const
{
    constexpr qint64 kMB = 1024 * 1024;
    return m_seeksEnded < m_seeksSent && at < m_size - std::clamp(m_size / 33, kMB, 64 * kMB) && std::chrono::steady_clock::now() - m_seekAt < kSeekLimit;
}

bool StreamPipe::atEnd(qint64 at) const
{
    const std::lock_guard lock(m_lock);
    return at >= m_size || (abandoned(at) && std::none_of(m_chunks.begin(), m_chunks.end(), [at](const Chunk &c) { return at >= c.begin && at < c.end; }));
}

void StreamPipe::seekSent()
{
    {
        const std::lock_guard lock(m_lock);
        ++m_seeksSent;
        m_seekAt = std::chrono::steady_clock::now();
    }
    m_changed.notify_all();
}

void StreamPipe::endSeek()
{
    std::unique_lock lock(m_lock);
    m_changed.wait_for(lock, kSeekLimit, [this] { return m_closed || m_seeksSent > m_seeksEnded; });
    ++m_seeksEnded;
}

void StreamPipe::close()
{
    {
        const std::lock_guard lock(m_lock);
        m_closed = true;
        m_chunks.clear();
    }
    m_changed.notify_all();
}

qint64 StreamPipe::wanted() const
{
    const std::lock_guard lock(m_lock);
    return m_wanted;
}

void StreamPipe::put(qint64 at, std::shared_ptr<const char> data, qint64 size)
{
    {
        const std::lock_guard lock(m_lock);
        if (m_closed || size <= 0)
            return;
        m_chunks.insert(m_chunks.begin(), Chunk{at, at + size, std::move(data)});
        if (m_chunks.size() > kChunks)
            m_chunks.pop_back();
    }
    m_changed.notify_all();
}

// ---------------------------------------------------------------- Устройство

// Метка в очереди событий потока, который читает файл. Её ставят перед перемоткой, поэтому поток
// доходит до неё, когда закончил с прежним местом и ещё не взялся за новое.
class StreamDevice::Marker : public QObject {
public:
    explicit Marker(std::shared_ptr<StreamPipe> pipe) : m_pipe(std::move(pipe)) {}
    static QEvent::Type type()
    {
        static const int t = QEvent::registerEventType();
        return QEvent::Type(t);
    }
    bool event(QEvent *e) override
    {
        if (e->type() != type())
            return QObject::event(e);
        m_pipe->endSeek();
        return true;
    }

private:
    const std::shared_ptr<StreamPipe> m_pipe;
};

StreamDevice::~StreamDevice() = default; // плеер уже удалён, его потоки завершены

// Брошенному чтению плеер верит, будто файл кончился, поэтому бросаем его только после перемотки:
// тогда этот «конец» относится уже к прежнему месту. Об ошибке сообщать нельзя: FFmpeg запомнит её, и
// настоящий конец фильма тоже покажется сбоем.
void StreamDevice::reposition(const std::function<void()> &seek)
{
    bool marked = false;
    {
        const std::lock_guard lock(m_markerLock);
        if (!m_markers.empty())
            if (const QThread *reader = m_markers.back()->thread(); reader && reader->isRunning()) {
                QCoreApplication::postEvent(m_markers.back().get(), new QEvent(Marker::type()), Qt::HighEventPriority); // как и сама перемотка
                marked = true;
            }
    }
    seek();
    m_pipe->seekSent();
    if (!marked) // читать прежнее место некому
        m_pipe->endSeek();
}

StreamDevice::StreamDevice(std::shared_ptr<StreamPipe> pipe, QObject *parent) : QIODevice(parent), m_pipe(std::move(pipe))
{
    open(QIODevice::ReadOnly | QIODevice::Unbuffered);
}

bool StreamDevice::seek(qint64 pos)
{
    if (pos < 0 || pos > size() || !QIODevice::seek(pos))
        return false;
    m_at = pos;
    return true;
}

qint64 StreamDevice::readData(char *to, qint64 max)
{
    if (QThread *reader = QThread::currentThread(); reader->loopLevel() > 0) {
        const std::lock_guard lock(m_markerLock);
        if (m_markers.empty() || m_markers.back()->thread() != reader)
            m_markers.push_back(std::make_unique<Marker>(m_pipe));
    }
    const qint64 n = m_pipe->read(m_at, to, max);
    if (n > 0)
        m_at += n;
    return n;
}

} // namespace nord
