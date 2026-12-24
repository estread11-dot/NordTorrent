#pragma once
// Bluetooth-колонка без звука засыпает и, проснувшись, начинает играть не сразу. Плеер в это время
// придерживал бы картинку под запоздавший звук, и первые секунды фильма шли бы медленнее.
// Поэтому, пока файл открывается, устройству уже играется тишина.

#include <QString>

#include <atomic>
#include <memory>

namespace nord::shell {

class SoundWaker {
public:
    ~SoundWaker() { stop(); }
    // Начинает играть тишину; всё делает отдельный поток, вызов не ждёт.
    void start(const QString &device);
    void stop();
    // Устройство действительно играет — либо ждать больше нет смысла.
    bool ready() const;
    bool working() const { return m_shared && !m_shared->done; }

private:
    struct Shared {
        std::atomic_bool stop = false, ready = false, done = false;
        qint64 since = 0;
    };
    static void run(const std::shared_ptr<Shared> &s, const std::wstring &device);
    std::shared_ptr<Shared> m_shared;
};

} // namespace nord::shell
