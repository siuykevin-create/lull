#include "lull.h"
#include <algorithm>
#include <audioclient.h>
#include <avrt.h>
#include <mmdeviceapi.h>

// Headphones in or out, or another device chosen in Windows: says so, and the sound moves over.
class DeviceWatcher final : public IMMNotificationClient {
public:
    std::atomic<bool> changed{false};
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **out) override {
        if (id != __uuidof(IUnknown) && id != __uuidof(IMMNotificationClient)) { *out = nullptr; return E_NOINTERFACE; }
        *out = this;
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }            // lives as long as the sound thread does
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override {
        if (flow == eRender && role == eConsole) changed = true;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }
};
static DeviceWatcher watcher;

SoundEngine::SoundEngine() {
    Random random;
    ambient = ambient_create(48000, random.s);
    wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    thread = CreateThread(nullptr, 0, [](void *self) -> DWORD { static_cast<SoundEngine *>(self)->run(); return 0; }, this, 0, nullptr);
}

SoundEngine::~SoundEngine() {
    leaving = true;
    SetEvent(wake);
    // Still stuck inside a sound driver after this long: leave the rest to Windows, which is about to end the app.
    if (WaitForSingleObject(thread, 2000) != WAIT_OBJECT_0) return;
    CloseHandle(thread);
    CloseHandle(wake);
    ambient_destroy(ambient);
}

void SoundEngine::apply(const Mix &mix, float fade) {
    for (int i = 0; i < kSounds; i++) ambient_set_level(ambient, i, mix.levels[i]);
    ambient_set_volume(ambient, mix.volume * fade);
    ambient_set_playing(ambient, mix.playing);
    if (wanted.exchange(mix.isSounding()) != mix.isSounding()) SetEvent(wake);
}

void SoundEngine::run() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    DWORD task = 0;
    const HANDLE priority = AvSetMmThreadCharacteristicsW(L"Audio", &task);
    while (!leaving) {
        if (!wanted) { WaitForSingleObject(wake, INFINITE); continue; }
        // No usable output just now, for example while a device is switching: try again in a moment.
        if (!play()) WaitForSingleObject(wake, 1000);
    }
    if (priority) AvRevertMmThreadCharacteristics(priority);
    CoUninitialize();
}

// Plays until nothing is wanted and the last echo has gone. False if the device could not be used.
bool SoundEngine::play() {
    Com<IMMDeviceEnumerator> devices;
    Com<IMMDevice> device;
    Com<IAudioClient> client;
    Com<IAudioRenderClient> out;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), devices.any()))) return false;
    watcher.changed = false;
    devices->RegisterEndpointNotificationCallback(&watcher);
    struct Unregister { IMMDeviceEnumerator *d; ~Unregister() { d->UnregisterEndpointNotificationCallback(&watcher); } } unregister{devices.p};

    if (FAILED(devices->GetDefaultAudioEndpoint(eRender, eConsole, device.out()))) return false;
    if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, client.any()))) return false;
    WAVEFORMATEX f{};
    f.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    f.nChannels = 2;
    f.nSamplesPerSec = 48000;
    f.wBitsPerSample = 32;
    f.nBlockAlign = 8;
    f.nAvgBytesPerSec = 48000 * 8;
    // Windows converts to whatever the device really runs at.
    const DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    if (FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 400000, 0, &f, nullptr))) return false;
    struct Event { HANDLE h = CreateEventW(nullptr, FALSE, FALSE, nullptr); ~Event() { CloseHandle(h); } } ready;
    UINT32 room = 0;
    if (FAILED(client->SetEventHandle(ready.h)) || FAILED(client->GetBufferSize(&room)) || FAILED(client->GetService(__uuidof(IAudioRenderClient), out.any()))) return false;

    const auto fill = [&]() -> bool {
        UINT32 queued = 0;
        if (FAILED(client->GetCurrentPadding(&queued))) return false;
        UINT32 left = room - queued;
        while (left > 0) {
            float l[512], r[512];
            const UINT32 n = std::min<UINT32>(left, 512);
            BYTE *raw = nullptr;
            if (FAILED(out->GetBuffer(n, &raw))) return false;
            ambient_render(ambient, l, r, int(n));
            float *samples = reinterpret_cast<float *>(raw), loudest = peak;
            for (UINT32 i = 0; i < n; i++) {
                samples[2 * i] = l[i]; samples[2 * i + 1] = r[i];
                loudest = std::max(loudest, std::max(std::fabs(l[i]), std::fabs(r[i])));
            }
            peak = loudest;
            if (FAILED(out->ReleaseBuffer(n, 0))) return false;
            left -= n;
        }
        return true;
    };
    if (!fill() || FAILED(client->Start())) return false;
    running = true;
    bool good = true;
    double quietBy = -1;
    while (!leaving) {
        if (watcher.changed.exchange(false)) break;                    // start again on the new device
        if (WaitForSingleObject(ready.h, 2000) != WAIT_OBJECT_0 || !fill()) { good = false; break; }
        if (wanted) { quietBy = -1; continue; }
        // Let fades and echoes finish first. They take two to four seconds.
        if (quietBy < 0) quietBy = now() + 8;
        if (ambient_is_idle(ambient) || now() > quietBy) break;
    }
    client->Stop();
    running = false;
    return good;
}
