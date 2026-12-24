#include "platform/SoundWaker.h"

#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <thread>

using Microsoft::WRL::ComPtr;

namespace nord::shell {

static constexpr qint64 kMaxWaitMs = 2500;      // JBL Charge 5 просыпается 1,7 с; дольше фильм из-за звука не задерживаем
static constexpr qint64 kMaxSilenceMs = 60'000; // тишина тоже звук, а играющий звук не даёт компьютеру уснуть

void SoundWaker::start(const QString &device)
{
    stop();
    m_shared = std::make_shared<Shared>();
    m_shared->since = qint64(GetTickCount64());
    std::thread([s = m_shared, id = device.toStdWString()] { run(s, id); }).detach();
}

void SoundWaker::stop()
{
    if (m_shared)
        m_shared->stop = true; // поток закончит сам: открытие спящего устройства может занять секунду
    m_shared.reset();
}

bool SoundWaker::ready() const
{
    return !m_shared || m_shared->ready || qint64(GetTickCount64()) - m_shared->since >= kMaxWaitMs;
}

void SoundWaker::run(const std::shared_ptr<Shared> &s, const std::wstring &device)
{
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) {
        s->ready = s->done = true;
        return;
    }
    [&] {
        ComPtr<IMMDeviceEnumerator> all;
        ComPtr<IMMDevice> out;
        ComPtr<IAudioClient> client;
        ComPtr<IAudioRenderClient> render;
        ComPtr<IAudioClock> clock;
        WAVEFORMATEX *format = nullptr;
        UINT32 size = 0;
        UINT64 second = 0;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&all))) || FAILED(all->GetDevice(device.c_str(), &out))
            || FAILED(out->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client)) || FAILED(client->GetMixFormat(&format)))
            return;
        const HRESULT opened = client->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 2'000'000, 0, format, nullptr); // 0,2 с
        CoTaskMemFree(format);
        if (FAILED(opened) || FAILED(client->GetBufferSize(&size)) || FAILED(client->GetService(IID_PPV_ARGS(&render))) || FAILED(client->GetService(IID_PPV_ARGS(&clock)))
            || FAILED(clock->GetFrequency(&second)))
            return;
        const auto fill = [&] {
            UINT32 busy = 0;
            BYTE *data = nullptr;
            if (FAILED(client->GetCurrentPadding(&busy)))
                return false; // устройство отключили
            return busy == size || (SUCCEEDED(render->GetBuffer(size - busy, &data)) && SUCCEEDED(render->ReleaseBuffer(size - busy, AUDCLNT_BUFFERFLAGS_SILENT)));
        };
        if (!fill() || FAILED(client->Start()))
            return;
        while (!s->stop && qint64(GetTickCount64()) - s->since < kMaxSilenceMs && fill()) {
            UINT64 played = 0;
            if (!s->ready && SUCCEEDED(clock->GetPosition(&played, nullptr)) && played > second / 20)
                s->ready = true;
            Sleep(s->ready ? 50 : 10);
        }
        client->Stop();
    }();
    s->ready = s->done = true;
    CoUninitialize();
}

} // namespace nord::shell
