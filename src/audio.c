// Audio output through WASAPI shared mode, with gentle rate control to track the game clock.
#define COBJMACROS
#include "runtime.h"
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <stdio.h>

const CLSID CLSID_MMDeviceEnumerator = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
const IID IID_IMMDeviceEnumerator = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
const IID IID_IAudioClient = {0x1CB9AD4C, 0xDBFA, 0x4C32, {0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2}};
const IID IID_IAudioRenderClient = {0xF294ACFC, 0x3146, 0x4483, {0xA7, 0xBF, 0xAD, 0xDC, 0xA7, 0xC2, 0x60, 0xE2}};

#define RING 16384                  // stereo frames, power of two
static s16 s_ring[RING][2]; static volatile LONG s_w, s_r;
static HANDLE s_thread, s_event; static volatile int s_stop, s_ok; static u32 s_out_rate = 48000; static volatile u32 s_in_rate = 32000;
int g_mute, g_volume = 100, g_paused; static FILE* s_wav; static u32 s_wavn; static u32 s_under, s_skips;

static volatile int s_target = 26;    // ms of sound kept ready. More when gaps keep coming, slowly less again while all goes well
int audio_queued_ms(void) { return (int)((u64)(u32)(s_w - s_r) * 1000 / s_in_rate); }

static DWORD WINAPI worker(void* arg) {
    (void)arg; CoInitializeEx(NULL, COINIT_MULTITHREADED);
    while (!s_stop) {
        IMMDeviceEnumerator* en = NULL; IMMDevice* dev = NULL; IAudioClient* ac = NULL; IAudioRenderClient* rc = NULL; UINT32 size = 0; double pos = 0; s16 h[4][2] = {0}; int primed = 0;
        WAVEFORMATEX f = {WAVE_FORMAT_PCM, 2, s_out_rate, s_out_rate * 4, 4, 16, 0};
        HRESULT hr = CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL, &IID_IMMDeviceEnumerator, (void**)&en);
        if (SUCCEEDED(hr)) hr = IMMDeviceEnumerator_GetDefaultAudioEndpoint(en, eRender, eConsole, &dev);
        if (SUCCEEDED(hr)) hr = IMMDevice_Activate(dev, &IID_IAudioClient, CLSCTX_ALL, NULL, (void**)&ac);
        if (SUCCEEDED(hr)) hr = IAudioClient_Initialize(ac, AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK | 0x80000000u /* AUTOCONVERTPCM */ | 0x08000000u /* SRC quality */, 0 /* the shortest there is */, 0, &f, NULL);
        if (SUCCEEDED(hr)) hr = IAudioClient_SetEventHandle(ac, s_event);
        if (SUCCEEDED(hr)) hr = IAudioClient_GetBufferSize(ac, &size);
        if (SUCCEEDED(hr)) hr = IAudioClient_GetService(ac, &IID_IAudioRenderClient, (void**)&rc);
        if (SUCCEEDED(hr)) hr = IAudioClient_Start(ac);
        s_ok = SUCCEEDED(hr); { static int told; if (s_ok && !told++) rt_log("audio: %.1f ms in Windows, %d ms ready", size * 1000.0 / s_out_rate, s_target); } DWORD calm = GetTickCount();
        while (!s_stop && SUCCEEDED(hr)) {
            WaitForSingleObject(s_event, 100); UINT32 pad; BYTE* d;
            if (FAILED(hr = IAudioClient_GetCurrentPadding(ac, &pad))) break;
            UINT32 n = size - pad; if (!n) continue;
            if (FAILED(hr = IAudioRenderClient_GetBuffer(rc, n, &d))) break;
            s16* o = (s16*)d; int q = s_w - s_r, target = (int)s_in_rate * s_target / 1000;
            if (s_target > 26 && GetTickCount() - calm > 4000) { s_target -= 2; calm = GetTickCount(); }
            // After a hitch the game catches up, and more is waiting than needed: everything would be heard late. Skip it, with a short fade
            int fade = (int)s_in_rate / 200, skip = q - target; if (skip > (int)s_in_rate * 30 / 1000 && q > skip + fade) {
                for (int i = 0; i < fade; i++) for (int c = 0; c < 2; c++) { s16* to = &s_ring[(s_r + skip + i) & (RING - 1)][c]; *to = (s16)((s_ring[(s_r + i) & (RING - 1)][c] * (fade - i) + *to * i) / fade); }
                InterlockedExchangeAdd(&s_r, skip); q -= skip; s_skips++;
            }
            if (!primed && q >= target) primed = 1;
            double adj = (double)(q - target) / target * 0.005; if (adj > 0.005) adj = 0.005; if (adj < -0.005) adj = -0.005;
            double step = (double)s_in_rate / s_out_rate * (1 + adj);
            for (UINT32 i = 0; i < n; i++) {
                if (primed) for (pos += step; pos >= 1; pos -= 1) {
                    memmove(h, h + 1, 12);
                    if (s_w - s_r > 0) { memcpy(h[3], s_ring[s_r & (RING - 1)], 4); InterlockedIncrement(&s_r); }
                    else { h[3][0] = (s16)(h[2][0] * 15 / 16); h[3][1] = (s16)(h[2][1] * 15 / 16); primed = 0; if (!g_paused) s_under++; if (!g_paused && GetTickCount() - calm < 4000 && s_target < 50) s_target += 6; calm = GetTickCount(); }
                    if (!primed) { pos = 0; break; }
                }
                float t = (float)pos;
                for (int c = 0; c < 2; c++) {
                    float p0 = h[0][c], p1 = h[1][c], p2 = h[2][c], p3 = h[3][c], v = p1 + 0.5f * t * (p2 - p0 + t * (2 * p0 - 5 * p1 + 4 * p2 - p3 + t * (3 * (p1 - p2) + p3 - p0)));
                    if (!primed) { v = 0; h[0][c] = h[1][c] = h[2][c] = h[3][c] = 0; }
                    v *= g_volume / 100.0f; o[i * 2 + c] = (s16)(v < -32768 ? -32768 : v > 32767 ? 32767 : v);
                }
            }
            IAudioRenderClient_ReleaseBuffer(rc, n, g_mute ? AUDCLNT_BUFFERFLAGS_SILENT : 0);
        }
        s_ok = 0;
        if (rc) IAudioRenderClient_Release(rc); if (ac) { IAudioClient_Stop(ac); IAudioClient_Release(ac); } if (dev) IMMDevice_Release(dev); if (en) IMMDeviceEnumerator_Release(en);
        if (!s_stop) Sleep(500);    // device lost or missing: try again
    }
    CoUninitialize(); return 0;
}

int audio_init(int silent) {
    const char* w = getenv("JN_WAV");
    if (w) { s_wav = fopen(w, "wb"); if (s_wav) fseek(s_wav, 44, SEEK_SET); }
    if (silent) return 1;
    s_event = CreateEventW(NULL, FALSE, FALSE, NULL); s_thread = CreateThread(NULL, 0, worker, NULL, 0, NULL);
    if (s_thread) SetThreadPriority(s_thread, THREAD_PRIORITY_TIME_CRITICAL);
    return s_thread != NULL;
}
void audio_push(const u8* p, u32 frames, u32 rate) {
    s_in_rate = rate;
    for (u32 i = 0; i < frames; i++, p += 4) {
        s16 l = (s16)read_be16(p + 2), r = (s16)read_be16(p);
        if (s_wav) { s16 o[2] = {l, r}; fwrite(o, 4, 1, s_wav); s_wavn++; }
        if (s_thread && s_w - s_r < RING - 1) { s16* d = s_ring[s_w & (RING - 1)]; d[0] = l; d[1] = r; InterlockedIncrement(&s_w); }
    }
}
void audio_shutdown(void) {
    if (s_thread) { s_stop = 1; SetEvent(s_event); WaitForSingleObject(s_thread, 2000); rt_log("audio: %u underruns, %u skips, %d ms kept ready at the end", s_under, s_skips, s_target); }
    if (s_wav) {
        u32 b = s_wavn * 4, h[11] = {0x46464952, 36 + b, 0x45564157, 0x20746D66, 16, 0x00020001, s_in_rate, s_in_rate * 4, 0x00100004, 0x61746164, b};
        fseek(s_wav, 0, SEEK_SET); fwrite(h, 4, 11, s_wav); fclose(s_wav);
    }
}
