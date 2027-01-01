// The games' movies (HVQM4, 640 x 480 at 30 pictures a second) in 4K.
// --make-movies: the game's own decoder reads every picture off the disc, Real-ESRGAN enlarges it, and Windows stores the
// result as H.264 video, with a list that tells each picture by the hash of its brightness.
// In play: when the game draws a picture on that list, the big one is drawn in its place, in the game's own colours.
extern "C" {
#include "gx_internal.h"
int cpu_setup(void); int disc_open(const char* root); u32 disc_boot(void); void hw_init(void);
}
#include "game.h"
#include <windows.h>
#include <stdio.h>
#include <string>
#include <vector>
#include <functional>
#include <algorithm>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <future>
#include <map>
#include <tuple>
#include <wrl/client.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <codecapi.h>
#include <strmif.h>
#include <d3d11.h>
#include <wincodec.h>
using Microsoft::WRL::ComPtr;

struct Movie { std::string name, path; u64 at; u32 size, frames; int w, h; };
static u32 at32(const std::vector<u8>& b, size_t o) { return read_be32(b.data() + o); }
static bool look(const std::string& name, const std::string& path, u64 at, u64 size, std::vector<Movie>& out) {
    FILE* f = fopen(path.c_str(), "rb"); if (!f) return false; u8 h[0x44]; bool ok = !_fseeki64(f, at, SEEK_SET) && fread(h, 1, sizeof h, f) == sizeof h && !memcmp(h, "HVQM4 1.5", 9); fclose(f);
    if (ok) out.push_back({name, path, at, (u32)size, read_be32(h + 0x1C), read_be16(h + 0x34), read_be16(h + 0x36)}); return ok;
}
static void search(const std::string& dir, std::vector<Movie>& out) {
    WIN32_FIND_DATAA d; HANDLE h = FindFirstFileA((dir + "/*").c_str(), &d); if (h == INVALID_HANDLE_VALUE) return;
    do {
        std::string n = d.cFileName, p = dir + "/" + n; if (n[0] == '.') continue; const char* e = strrchr(d.cFileName, '.');
        if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) search(p, out);
        else if (e && !_stricmp(e, ".h4m")) look(n.substr(0, n.size() - 4), p, 0, d.nFileSizeLow, out);
        else if (e && !_stricmp(n.c_str(), "FMV.pak")) {        // a header, a list of (name, offset, size), the names
            FILE* f = fopen(p.c_str(), "rb"); if (!f) continue; u8 hd[24], t[12]; u32 c = fread(hd, 1, 24, f) == 24 ? read_be32(hd + 20) : 0;
            for (u32 i = 0; i < c && i < 1000; i++) {
                char nm[64] = ""; if (fseek(f, 24 + i * 12, SEEK_SET) || fread(t, 1, 12, f) != 12 || fseek(f, read_be32(hd + 16) + read_be32(t), SEEK_SET)) break; fread(nm, 1, 63, f); std::string s = nm; s = s.substr(0, s.find('.'));
                look(s, p, read_be32(t + 4), read_be32(t + 8), out);
            }
            fclose(f);
        }
    } while (FindNextFileA(h, &d));
    FindClose(h); std::sort(out.begin(), out.end(), [](const Movie& a, const Movie& b) { return a.frames < b.frames; });
}

// Every picture in the order it is shown, as the three textures the game would draw: brightness, then two of colour at half size
enum : u32 { SEQ = 0x80700000u, INFO = 0x80700020u, WORK = 0x80720000u, PIC = 0x80800000u, CODE = 0x80C00000u };
static bool each_picture(const Movie& m, const std::function<bool(u32, const u8*)>& show) {
    std::vector<u8> b(m.size); FILE* f = fopen(m.path.c_str(), "rb"); if (!f) return false; bool ok = !_fseeki64(f, m.at, SEEK_SET) && fread(b.data(), 1, b.size(), f) == b.size(); fclose(f); if (!ok) return false;
    u32 a[5] = {SEQ, INFO}; memcpy(ram_ptr(INFO), b.data() + 0x34, 16); cpu_call(GAME_HVQM, a, 0); cpu_call(GAME_HVQM + 0x20, a, 2); a[1] = WORK; cpu_call(GAME_HVQM + 0xB8, a, 2);
    u32 size = (u32)m.w * m.h * 3 / 2, pic[3] = {PIC, PIC + 0x100000, PIC + 0x200000}, shown = 0; bool held = false;
    u32 &spare = pic[0], &newer = pic[1], &older = pic[2]; size_t p = at32(b, 0x10);
    for (u32 left = at32(b, 0x18); left && p + 20 <= b.size(); left--) {
        size_t end = p + 20 + at32(b, p + 4); p += 20;
        while (p + 8 <= end && end <= b.size()) {
            u32 kind = read_be16(&b[p]), type = read_be16(&b[p + 2]), n = at32(b, p + 4); p += 8; if (p + n > end) return false;
            if (kind == 1 && n > 4 && n < 0x300000) {
                memcpy(ram_ptr(CODE), &b[p + 4], n - 4); u32 g[5] = {SEQ, CODE, spare, older, newer};
                if (type == 0x30) { cpu_call(GAME_HVQM + 0xA50, g, 5); if (!show(shown++, ram_ptr(spare))) return false; }
                else {
                    if (held && !show(shown++, ram_ptr(newer))) return false;
                    if (type == 0x10) cpu_call(GAME_HVQM + 0x51C, g, 3); else { g[3] = newer; cpu_call(GAME_HVQM + 0xA2C, g, 4); }
                    u32 t = older; older = newer; newer = spare; spare = t; held = true;
                }
            }
            p += n;
        }
        p = end;
    }
    (void)size; return !held || show(shown++, ram_ptr(newer));
}


static u64 hash(const u8* p, u32 n) { u64 h = 0x9E3779B97F4A7C15ull ^ n; for (u32 i = 0; i + 8 <= n; i += 8) { u64 v; memcpy(&v, p + i, 8); h = (h ^ v) * 0xFF51AFD7ED558CCDull; h ^= h >> 32; } return h; }
#ifdef GAME_MOVIE_Y
static void game_y(u8* __restrict p, size_t n) { for (size_t i = 0; i < n; i++) { int v = GAME_MOVIE_Y((int)p[i]); p[i] = (u8)(v < 0 ? 0 : v > 255 ? 255 : v); } }
#else
static void game_y(u8*, size_t) {}
#endif
#define OW 2880                         // 4:3 at the height of 4K
static int out_h(int h) { return (h * OW / 640) & ~15; }
struct Big { int w, h; std::vector<u8> nv12; std::vector<u32> rgb; bool whole; };     // brightness, then both colours at half size
static std::wstring wide(const std::string& s) { std::wstring w(s.size() + 1, 0); w.resize(MultiByteToWideChar(CP_ACP, 0, s.c_str(), -1, &w[0], (int)w.size()) - 1); return w; }
static u8 clamp8(float v) { return (u8)(v < 0 ? 0 : v > 255 ? 255 : v + 0.5f); }

#define LIST 0x3249564Fu                // "OVI2": width and height of the original, number of pictures, then three hashes for each: brightness and both colours

// ---- making them ---------------------------------------------------------------------------------------------------
static void say(const char* f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); printf("\n"); fflush(stdout); }
// Is the video complete? Its last part is the list of where each picture is; a file without it cannot be played.
static bool whole(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb"); if (!f) return false; u8 h[16]; u64 at = 0, len; bool list = false; _fseeki64(f, 0, SEEK_END); len = (u64)_ftelli64(f);
    while (at + 8 <= len) {
        memset(h, 0, 16); _fseeki64(f, (long long)at, SEEK_SET); if (fread(h, 1, 16, f) < 8) break; u64 n = 0; for (int i = 0; i < 4; i++) n = n << 8 | h[i];
        if (n == 1) { n = 0; for (int i = 8; i < 16; i++) n = n << 8 | h[i]; } if (n < 8) break; list |= !memcmp(h + 4, "moov", 4); at += n;
    }
    fclose(f); return list && at == len;
}
static bool write_small(const std::string& path, const u8* p, int w, int h) {       // a bitmap; the upscaler goes by what is in the file
    int row = (w * 3 + 3) & ~3; std::vector<u8> b(54 + row * h); u32 hd[13] = {(u32)b.size(), 0, 54, 40, (u32)w, (u32)h, 1 | 24 << 16, 0, (u32)(row * h)};
    b[0] = 'B'; b[1] = 'M'; memcpy(&b[2], hd, 52); const u8 *U = p + w * h, *V = U + w * h / 4; int cw = w / 2, ch = h / 2;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        int cx = x / 2, cy = y / 2, nx = std::clamp(cx + (x & 1 ? 1 : -1), 0, cw - 1), ny = std::clamp(cy + (y & 1 ? 1 : -1), 0, ch - 1);
        auto c = [&](const u8* q) { return (q[cy * cw + cx] * 9 + q[cy * cw + nx] * 3 + q[ny * cw + cx] * 3 + q[ny * cw + nx]) / 16.0f - 128; };
        float Y = p[y * w + x], u = c(U), v = c(V); u8* o = &b[54 + (h - 1 - y) * row + x * 3]; o[0] = clamp8(Y + 1.772f * u); o[1] = clamp8(Y - 0.344136f * u - 0.714136f * v); o[2] = clamp8(Y + 1.402f * v);
    }
    FILE* f = fopen(path.c_str(), "wb"); if (!f) return false; bool ok = fwrite(b.data(), 1, b.size(), f) == b.size(); fclose(f); return ok;
}
static bool read_big(const std::string& path, std::vector<u8>& bgr, int& w, int& h) {
    static thread_local ComPtr<IWICImagingFactory> wic; if (!wic) { CoInitializeEx(NULL, COINIT_MULTITHREADED); if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) return false; }
    ComPtr<IWICBitmapDecoder> d; ComPtr<IWICBitmapFrameDecode> f; ComPtr<IWICBitmapSource> c; UINT a, b;
    if (FAILED(wic->CreateDecoderFromFilename(wide(path).c_str(), NULL, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &d)) || FAILED(d->GetFrame(0, &f)) || FAILED(WICConvertBitmapSource(GUID_WICPixelFormat24bppBGR, f.Get(), &c)) || FAILED(c->GetSize(&a, &b))) return false;
    w = a; h = b; bgr.resize((size_t)a * b * 3); return SUCCEEDED(c->CopyPixels(NULL, a * 3, (UINT)bgr.size(), bgr.data()));
}
// A plane to another size: Catmull-Rom, wider when it gets smaller
static void resize(const std::vector<float>& s, int w, int h, int ow, int oh, std::vector<float>& o) {
    struct Tap { int at; float k[12]; }; int n;
    auto taps = [&n](int from, int to) {
        std::vector<Tap> t(to); double r = (double)from / to, wd = r > 1 ? r : 1; n = std::min(12, (int)ceil(wd * 4));
        for (int i = 0; i < to; i++) { double c = (i + .5) * r - .5, sum = 0; t[i].at = (int)floor(c - wd * 2) + 1; for (int j = 0; j < n; j++) { double x = fabs((t[i].at + j - c) / wd), k = x < 1 ? 1.5 * x * x * x - 2.5 * x * x + 1 : x < 2 ? -.5 * x * x * x + 2.5 * x * x - 4 * x + 2 : 0; t[i].k[j] = (float)k; sum += k; } for (int j = 0; j < n; j++) t[i].k[j] /= (float)sum; } return t; };
    auto tx = taps(w, ow); int nx = n; std::vector<float> m((size_t)ow * h), row(w + 24);
    for (int y = 0; y < h; y++) {
        const float* q = &s[(size_t)y * w]; for (int i = 0; i < 12; i++) { row[i] = q[0]; row[w + 12 + i] = q[w - 1]; } memcpy(&row[12], q, w * 4);
        for (int x = 0; x < ow; x++) { const float* a = &row[tx[x].at + 12]; float v = 0; for (int j = 0; j < nx; j++) v += a[j] * tx[x].k[j]; m[(size_t)y * ow + x] = v; }
    }
    auto ty = taps(h, oh); int ny = n; o.assign((size_t)ow * oh, 0);
    for (int y = 0; y < oh; y++) for (int j = 0; j < ny; j++) { const float* a = &m[(size_t)std::clamp(ty[y].at + j, 0, h - 1) * ow]; float k = ty[y].k[j], *d = &o[(size_t)y * ow]; for (int x = 0; x < ow; x++) d[x] += a[x] * k; }
}
// Broad shifts of brightness and colour that the upscaler made are taken back
static void keep_tone(std::vector<float>& big, int w, int h, const u8* orig, int sw, int sh) {
    const int B = 16; int gw = (sw + B - 1) / B, gh = (sh + B - 1) / B, kx = w / sw, ky = h / sh; std::vector<float> d(gw * gh), z;
    for (int y = 0; y < gh; y++) for (int x = 0; x < gw; x++) {
        int x1 = std::min(sw, x * B + B), y1 = std::min(sh, y * B + B); double a = 0, b = 0; for (int v = y * B; v < y1; v++) for (int u = x * B; u < x1; u++) a += orig[v * sw + u];
        for (int v = y * B * ky; v < y1 * ky; v++) for (int u = x * B * kx; u < x1 * kx; u++) b += big[(size_t)v * w + u];
        double n = (x1 - x * B) * (y1 - y * B); d[y * gw + x] = (float)(a / n - b / (n * kx * ky));
    }
    resize(d, gw, gh, gw * B * kx, gh * B * ky, z); for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) big[(size_t)y * w + x] += z[(size_t)y * gw * B * kx + x];
}
static bool finish(const std::string& png, const std::vector<u8>& orig, int sw, int sh, Big& out) {
    std::vector<u8> c; int w, h; if (!read_big(png, c, w, h) || w != sw * 4 || h != sh * 4) return false; size_t n = (size_t)w * h;
    std::vector<float> Y(n), U(n / 4), V(n / 4), o;
    for (size_t i = 0; i < n; i++) Y[i] = 0.114f * c[i * 3] + 0.587f * c[i * 3 + 1] + 0.299f * c[i * 3 + 2];
    for (int y = 0; y < h / 2; y++) for (int x = 0; x < w / 2; x++) { size_t i = ((size_t)y * w + x) * 2, j[4] = {i, i + 1, i + w, i + w + 1}; float b = 0, r = 0, l = 0; for (size_t q : j) { b += c[q * 3]; r += c[q * 3 + 2]; l += Y[q]; } U[(size_t)y * (w / 2) + x] = (b - l) / 4 / 1.772f + 128; V[(size_t)y * (w / 2) + x] = (r - l) / 4 / 1.402f + 128; }
    const u8* s = orig.data(); keep_tone(Y, w, h, s, sw, sh); keep_tone(U, w / 2, h / 2, s + sw * sh, sw / 2, sh / 2); keep_tone(V, w / 2, h / 2, s + sw * sh * 5 / 4, sw / 2, sh / 2);
    out.w = OW; out.h = out_h(sh); n = (size_t)out.w * out.h; out.nv12.resize(n * 3 / 2);
    resize(Y, w, h, out.w, out.h, o); for (size_t i = 0; i < n; i++) out.nv12[i] = clamp8(o[i]);
    resize(U, w / 2, h / 2, out.w / 2, out.h / 2, o); for (size_t i = 0; i < n / 4; i++) out.nv12[n + i * 2] = clamp8(o[i]);
    resize(V, w / 2, h / 2, out.w / 2, out.h / 2, o); for (size_t i = 0; i < n / 4; i++) out.nv12[n + i * 2 + 1] = clamp8(o[i]);
    return true;
}
static const LONGLONG TICK = 333667;
struct Writer {
    ComPtr<IMFSinkWriter> w; DWORD s = 0; HRESULT hr = S_OK; bool hard = true;
    static void format(IMFMediaType* t, const GUID& k, int w, int h) {
        t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video); t->SetGUID(MF_MT_SUBTYPE, k); t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive); MFSetAttributeSize(t, MF_MT_FRAME_SIZE, w, h); MFSetAttributeRatio(t, MF_MT_FRAME_RATE, 30000, 1001); MFSetAttributeRatio(t, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    }
    bool open(const std::string& path, int W, int H) {
        for (int go = 0; go < 2; go++) {        // the graphics card's encoder, or Windows' own
            ComPtr<IMFAttributes> a; ComPtr<IMFMediaType> o, i; w.Reset(); MFCreateAttributes(&a, 3); a->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, !go); a->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, 1); a->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4); hard = !go;
            if (FAILED(hr = MFCreateSinkWriterFromURL(wide(path).c_str(), NULL, a.Get(), &w))) continue;
            MFCreateMediaType(&o); format(o.Get(), MFVideoFormat_H264, W, H); o->SetUINT32(MF_MT_AVG_BITRATE, 40000000); o->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
            MFCreateMediaType(&i); format(i.Get(), MFVideoFormat_NV12, W, H); ComPtr<IMFAttributes> e; MFCreateAttributes(&e, 4);
            e->SetUINT32(CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_Quality); e->SetUINT32(CODECAPI_AVEncCommonQuality, 82); e->SetUINT32(CODECAPI_AVEncMPVGOPSize, 30); e->SetUINT32(CODECAPI_AVEncMPVDefaultBPictureCount, 0);
            if (SUCCEEDED(hr = w->AddStream(o.Get(), &s)) && SUCCEEDED(hr = w->SetInputMediaType(s, i.Get(), e.Get())) && SUCCEEDED(hr = w->BeginWriting())) return true;
        }
        return false;
    }
    bool add(const Big& b, u32 n) {
        ComPtr<IMFMediaBuffer> m; ComPtr<IMFSample> p; BYTE* d; if (FAILED(hr = MFCreateMemoryBuffer((DWORD)b.nv12.size(), &m)) || FAILED(hr = m->Lock(&d, NULL, NULL))) return false; memcpy(d, b.nv12.data(), b.nv12.size()); m->Unlock(); m->SetCurrentLength((DWORD)b.nv12.size());
        MFCreateSample(&p); p->AddBuffer(m.Get()); p->SetSampleTime(n * TICK); p->SetSampleDuration(TICK); return SUCCEEDED(hr = w->WriteSample(s, p.Get()));
    }
    bool close() { return SUCCEEDED(hr = w->Finalize()); }
};
static void wipe(const std::string& dir) { WIN32_FIND_DATAA d; HANDLE h = FindFirstFileA((dir + "/*.png").c_str(), &d); if (h == INVALID_HANDLE_VALUE) return; do DeleteFileA((dir + "/" + d.cFileName).c_str()); while (FindNextFileA(h, &d)); FindClose(h); }
static bool enlarge(const std::string& tool, const std::string& in, const std::string& out) {
    std::string c = "\"" + tool + "/realesrgan-ncnn-vulkan.exe\" -i \"" + in + "\" -o \"" + out + "\" -m \"" + tool + "/models\" -n realesr-animevideov3 -s 4 -j 2:2:8 -f png";
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE}; HANDLE nul = CreateFileA("NUL", GENERIC_WRITE, FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, NULL); STARTUPINFOA si = {sizeof si}; si.dwFlags = STARTF_USESTDHANDLES; si.hStdOutput = si.hStdError = nul; PROCESS_INFORMATION pi;
    static HANDLE job = [] { HANDLE j = CreateJobObjectA(NULL, NULL); JOBOBJECT_EXTENDED_LIMIT_INFORMATION l = {}; l.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE; SetInformationJobObject(j, JobObjectExtendedLimitInformation, &l, sizeof l); return j; }();     // it ends when we do
    BOOL ok = CreateProcessA(NULL, &c[0], NULL, NULL, TRUE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, NULL, NULL, &si, &pi); CloseHandle(nul); if (!ok) return false;
    AssignProcessToJobObject(job, pi.hProcess); WaitForSingleObject(pi.hProcess, INFINITE); DWORD code = 1; GetExitCodeProcess(pi.hProcess, &code); CloseHandle(pi.hThread); CloseHandle(pi.hProcess); return code == 0;
}
extern "C" int movies_make(const char* disc, const char* out, const char* tool, u32 limit) {
    if (!disc_open(disc) || !cpu_setup()) return 1; hw_init(); if (!disc_boot()) return 1; if (FAILED(MFStartup(MF_VERSION))) return 1;
    std::vector<Movie> all; search(std::string(disc) + "/files", all); if (all.empty()) { say("ERROR: no movies on this disc"); return 1; }
    std::string dir = out, work = dir + "/work"; CreateDirectoryA(dir.c_str(), NULL); auto in = [&](u32 k) { return work + ".in" + std::to_string(k % 3); }; auto big = [&](u32 k) { return work + ".out" + std::to_string(k % 3); };
    for (u32 k = 0; k < 3; k++) { CreateDirectoryA(in(k).c_str(), NULL); CreateDirectoryA(big(k).c_str(), NULL); } std::atomic<u64> t1{0}, t2{0}, t3{0};
    const char* only = getenv("JN_MOVIE"); u64 total = 0; std::atomic<u64> done{0}; for (auto& m : all) if (!only || m.name == only) total += std::min(m.frames, limit);
    for (auto& m : all) {
        if (only && m.name != only) continue; std::string mp4 = dir + "/" + m.name + ".mp4", part = dir + "/" + m.name + ".part.mp4", idx = dir + "/" + m.name + ".idx";
        if (GetFileAttributesA(idx.c_str()) != INVALID_FILE_ATTRIBUTES && whole(mp4)) { done += std::min(m.frames, limit); continue; }       // made before
        Writer w; if (!w.open(part, OW, out_h(m.h))) { say("ERROR: Windows cannot store the video (%08lX)", w.hr); return 1; }
        std::vector<u64> ids; std::vector<std::vector<u8>> now; u32 written = 0, round = 0; std::shared_future<bool> drawn[3], stored[3]; bool bad = false; const size_t BATCH = 240; int threads = std::clamp((int)std::thread::hardware_concurrency() / 3, 2, 8);
        // Three things go on at once, each a batch ahead of the next: reading pictures, enlarging them, storing them
        auto flush = [&]() {
            if (now.empty()) return true; u32 k = round++; auto batch_ = std::make_shared<std::vector<std::vector<u8>>>(std::move(now)); now.clear(); auto& batch = *batch_; u64 t = GetTickCount64();
            if (k >= 3 && !stored[k % 3].get()) return false; wipe(in(k)); wipe(big(k)); auto name = [](const std::string& d, size_t i) { char q[32]; snprintf(q, sizeof q, "/%05zu.png", i); return d + q; };
            // Pictures that stay the same are enlarged once
            auto of_ = std::make_shared<std::vector<size_t>>(batch.size()); auto& of = *of_; for (size_t i = 0; i < batch.size(); i++) { of[i] = i && batch[i] == batch[i - 1] ? of[i - 1] : i; if (of[i] == i && !write_small(name(in(k), i), batch[i].data(), m.w, m.h)) { say("ERROR: the disk is full"); return false; } }
            t1 += GetTickCount64() - t; std::shared_future<bool> before, last; if (k) { before = drawn[(k - 1) % 3]; last = stored[(k - 1) % 3]; }
            drawn[k % 3] = std::async(std::launch::async, [&, k, before] {
                if (before.valid() && !before.get()) return false; u64 t = GetTickCount64(); bool ok = enlarge(tool, in(k), big(k)); t2 += GetTickCount64() - t; if (!ok) say("ERROR: The upscaler did not finish. It needs a graphics card with Vulkan."); return ok; }).share();
            stored[k % 3] = std::async(std::launch::async, [&, k, last, name, batch_, of_, ready_ = drawn[k % 3]] {
            if (!ready_.get() || (last.valid() && !last.get())) return false; auto& batch = *batch_; auto& of = *of_; u64 t = GetTickCount64();
            std::map<size_t, Big> ready; std::mutex mu; std::condition_variable cv; std::atomic<size_t> next{0}; size_t want = 0; bool fail = false; std::vector<std::thread> pool;
            for (int t = 0; t < threads; t++) pool.emplace_back([&] {
                for (size_t i; (i = next++) < batch.size();) {
                    if (of[i] != i) continue; { std::unique_lock<std::mutex> l(mu); cv.wait(l, [&] { return i < want + 24 || fail; }); if (fail) return; }
                    Big b; bool ok = finish(name(big(k), i), batch[i], m.w, m.h, b); std::lock_guard<std::mutex> l(mu); if (ok) ready[i] = std::move(b); else fail = true; cv.notify_all();
                } });
            for (size_t i = 0; i < batch.size(); i++) {
                Big b; { std::unique_lock<std::mutex> l(mu); want = i; cv.notify_all(); cv.wait(l, [&] { return fail || ready.count(of[i]); }); if (fail) break; while (ready.begin()->first < of[i]) ready.erase(ready.begin()); }
                if (!w.add(ready[of[i]], written++)) { std::lock_guard<std::mutex> l(mu); fail = true; cv.notify_all(); break; }
            }
            { std::lock_guard<std::mutex> l(mu); if (fail) next = batch.size(); cv.notify_all(); } for (auto& t : pool) t.join();
            if (fail) { say("ERROR: %s could not be saved (%08lX)", m.name.c_str(), w.hr); return false; }
            done += batch.size(); t3 += GetTickCount64() - t; say("PROGRESS %.4f %s", (double)done / total, m.name.c_str()); return true; }).share();
            return true;
        };
        each_picture(m, [&](u32 i, const u8* p) { if (i >= limit) return false; int n = m.w * m.h; std::vector<u8> y(p, p + n); game_y(y.data(), n); ids.push_back(hash(y.data(), n)); ids.push_back(hash(p + n, n / 4)); ids.push_back(hash(p + n + n / 4, n / 4)); now.emplace_back(p, p + m.w * m.h * 3 / 2); if (now.size() == BATCH && !flush()) { bad = true; return false; } return true; });
        if (!bad) bad = !flush(); for (auto& f : stored) if (f.valid() && !f.get()) bad = true; if (bad) return 1; if (!w.close()) { say("ERROR: %s could not be finished (%08lX)", m.name.c_str(), w.hr); return 1; }
        if (!whole(part)) { say("ERROR: %s was not stored completely", m.name.c_str()); return 1; }
        FILE* f = fopen((idx + ".part").c_str(), "wb"); if (!f) return 1; u32 hd[4] = {LIST, (u32)m.w, (u32)m.h, (u32)ids.size() / 3}; fwrite(hd, 4, 4, f); fwrite(ids.data(), 8, ids.size(), f); fclose(f);
        MoveFileExA(part.c_str(), mp4.c_str(), MOVEFILE_REPLACE_EXISTING); MoveFileExA((idx + ".part").c_str(), idx.c_str(), MOVEFILE_REPLACE_EXISTING); rt_log("%s: %zu pictures, %s encoder", m.name.c_str(), ids.size() / 3, w.hard ? "hardware" : "software");
    }
    for (u32 k = 0; k < 3; k++) { wipe(in(k)); wipe(big(k)); RemoveDirectoryA(in(k).c_str()); RemoveDirectoryA(big(k).c_str()); }
    rt_log("reading %.0f s, enlarging %.0f s, storing %.0f s", t1 / 1e3, t2 / 1e3, t3 / 1e3); if (!only && limit == ~0u) { FILE* f = fopen((dir + "/made.txt").c_str(), "w"); if (f) { fputs("1", f); fclose(f); } } say("DONE"); return 0;
}

// ---- playing them --------------------------------------------------------------------------------------------------
struct Clip { std::string file; u32 count; int h; }; struct Spot { u64 id; u32 clip, pic; };
static std::vector<Clip> s_clips; static std::vector<Spot> s_spots[3]; typedef std::shared_ptr<Big> Pic;
// To red, green and blue, as the display does it
static void colour(Big& b, int from, int to) {
    int w = b.w, h = b.h; const u8* c0 = b.nv12.data() + (size_t)w * h; int r[OW], g[OW], u[OW], hr[OW / 2], hg[OW / 2], hu[OW / 2];
    for (int y = from; y < to; y++) {
        const u8 *__restrict Y = b.nv12.data() + (size_t)y * w, *__restrict C = c0 + (size_t)(y / 2) * w; u32* __restrict o = &b.rgb[(size_t)y * w];
        if (!(y & 1)) {
            for (int x = 0; x < w / 2; x++) { int cb = C[x * 2] - 128, cr = C[x * 2 + 1] - 128; hr[x] = 409 * cr + 128; hg[x] = -100 * cb - 208 * cr + 128; hu[x] = 516 * cb + 128; }
            for (int x = 0; x < w / 2; x++) r[x * 2] = r[x * 2 + 1] = hr[x]; for (int x = 0; x < w / 2; x++) g[x * 2] = g[x * 2 + 1] = hg[x]; for (int x = 0; x < w / 2; x++) u[x * 2] = u[x * 2 + 1] = hu[x];
        }
        for (int x = 0; x < w; x++) { int v = 298 * (Y[x] - 16), i = (v + r[x]) >> 8, j = (v + g[x]) >> 8, k = (v + u[x]) >> 8; i = i < 0 ? 0 : i; i = i > 255 ? 255 : i; j = j < 0 ? 0 : j; j = j > 255 ? 255 : j; k = k < 0 ? 0 : k; k = k > 255 ? 255 : k; o[x] = 0xFF000000u | (u32)i | (u32)j << 8 | (u32)k << 16; }
    }
}
static void colour(Big& b) {
    b.rgb.resize((size_t)b.w * b.h); int n = b.h / 4 & ~1; std::future<void> f[3]; for (int i = 0; i < 3; i++) f[i] = std::async(std::launch::async, [&b, i, n] { colour(b, i * n, i * n + n); }); colour(b, 3 * n, b.h); for (auto& x : f) x.get();
}
static struct Player {
    std::mutex mu; std::condition_variable cv; std::thread th; bool quit = false; int clip = -1; u32 pic = 0; std::atomic<bool> whole{false}; std::map<u32, Pic> have;     // what is on screen, and the pictures from there on
    ComPtr<ID3D11Device> dev; ComPtr<IMFDXGIDeviceManager> man; ComPtr<IMFSourceReader> rd; int open = -1; u32 next = 0; bool broken = false;
    static const u32 AHEAD = 6; std::vector<Pic> spares;
    Pic blank() { for (auto& p : spares) if (p.use_count() == 1) return p; spares.push_back(std::make_shared<Big>()); return spares.back(); }       // fresh memory costs more than the work done in it
    u32 dist(u32 k) const { u32 n = s_clips[clip].count; return (k + n - pic) % n; }        // movies in menus start over
    bool start(int c) {
        rd.Reset(); for (int go = 0; go < 2; go++) {
            ComPtr<IMFAttributes> a; ComPtr<IMFMediaType> t; MFCreateAttributes(&a, 3); a->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, 1); if (!go && man) a->SetUnknown(MF_SOURCE_READER_D3D_MANAGER, man.Get()); else if (!go) continue;
            if (FAILED(MFCreateSourceReaderFromURL(wide(s_clips[c].file).c_str(), a.Get(), &rd))) continue; MFCreateMediaType(&t); t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video); t->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
            if (SUCCEEDED(rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, NULL, t.Get()))) { open = c; next = 0; return true; } rd.Reset();
        }
        rt_log("movies: %s cannot be played", s_clips[c].file.c_str()); return false;
    }
    bool seek(u32 k) { PROPVARIANT v; PropVariantInit(&v); v.vt = VT_I8; v.hVal.QuadPart = k * TICK + TICK / 4; next = k; return SUCCEEDED(rd->SetCurrentPosition(GUID_NULL, v)); }
    bool read(u32& k, Pic& p) {         // the next picture; k is its number
        for (;;) {
            DWORD fl = 0; LONGLONG at = 0; ComPtr<IMFSample> smp; if (FAILED(rd->ReadSample((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, NULL, &fl, &at, &smp)) || (fl & MF_SOURCE_READERF_ENDOFSTREAM)) return false; if (!smp) continue;
            k = (u32)((at + TICK / 2) / TICK); if (k < next) continue;         // on the way from the last whole picture
            { std::lock_guard<std::mutex> l(mu); if (open == clip && k < pic && pic - k < 60 && dist(k) >= AHEAD) continue; }      // too late for this one
            ComPtr<IMFMediaBuffer> b; ComPtr<IMF2DBuffer> two; p = blank(); p->w = OW; p->h = out_h(s_clips[open].h); size_t n = (size_t)p->w * p->h * 3 / 2; p->nv12.resize(n); if (FAILED(smp->GetBufferByIndex(0, &b))) return false;
            if (SUCCEEDED(b.As(&two))) { if (FAILED(two->ContiguousCopyTo(p->nv12.data(), (DWORD)n))) return false; }
            else { BYTE* d; DWORD len; if (FAILED(b->Lock(&d, NULL, &len))) return false; memcpy(p->nv12.data(), d, std::min((size_t)len, n)); b->Unlock(); }
            return true;
        }
    }
    void run() {
        CoInitializeEx(NULL, COINIT_MULTITHREADED); MFStartup(MF_VERSION); UINT tok; ComPtr<ID3D10Multithread> mt;
        if (SUCCEEDED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, D3D11_CREATE_DEVICE_VIDEO_SUPPORT, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, NULL)) && SUCCEEDED(MFCreateDXGIDeviceManager(&tok, &man))) { if (SUCCEEDED(dev.As(&mt))) mt->SetMultithreadProtected(TRUE); if (FAILED(man->ResetDevice(dev.Get(), tok))) man.Reset(); }
        std::unique_lock<std::mutex> l(mu);
        while (!quit) {
            u32 k = 0; bool need = false; if (clip >= 0 && !broken) { for (auto i = have.begin(); i != have.end();) if (dist(i->first) >= AHEAD) i = have.erase(i); else ++i; u32 n = std::min(AHEAD, s_clips[clip].count); for (u32 j = 0; j < n && !need; j++) { k = (pic + j) % s_clips[clip].count; need = !have.count(k); } }
            if (!need) { cv.wait(l); continue; }
            int c = clip; l.unlock(); bool ok = true; if (open != c) ok = start(c); if (ok && (k < next || k > next + 40)) ok = seek(k); u32 got = k; Pic p; if (ok) { ok = read(got, p); if (!ok) { ok = seek(k) && read(got, p); } next = got + 1; } if (ok) { p->whole = whole; if (whole) colour(*p); else game_y(p->nv12.data(), (size_t)p->w * p->h); }
            l.lock(); if (!ok) { broken = true; open = -1; rd.Reset(); } else if (c == clip) { have[got] = p; if (got > k) for (u32 j = k; j < got; j++) if (!have.count(j)) have[j] = p; } cv.notify_all();
        }
        rd.Reset(); man.Reset(); dev.Reset(); MFShutdown();
    }
} s_play;
static u64 s_shown, s_late;
static const Spot* find(int q, u64 id, int h, u32& far_) {      // many are alike: the next one of the movie that is on
    const Spot* best = NULL; for (auto i = std::lower_bound(s_spots[q].begin(), s_spots[q].end(), id, [](const Spot& a, u64 b) { return a.id < b; }); i != s_spots[q].end() && i->id == id; ++i) {
        if (s_clips[i->clip].h != h) continue; u32 f = (int)i->clip == s_play.clip ? s_play.dist(i->pic) : 0x40000000u + i->pic; if (f < far_) { far_ = f; best = &*i; }
    }
    return best;
}
static void turn_to(const Spot* b) { Player& P = s_play; if (P.clip != (int)b->clip) { P.clip = b->clip; P.have.clear(); P.broken = false; } P.pic = b->pic; P.cv.notify_all(); }
// The game has begun to read a movie: get its first pictures ready
static std::vector<std::tuple<std::string, u64, u32>> s_where;
extern "C" { int g_movies_on = 1; }
extern "C" void movie_opened(const char* path, u32 off) {
    for (auto& w : s_where) if (std::get<1>(w) - off < 2048 && !_stricmp(path, std::get<0>(w).c_str())) { std::lock_guard<std::mutex> l(s_play.mu); if (s_play.clip != (int)std::get<2>(w)) { Spot b = {0, std::get<2>(w), 0}; turn_to(&b); } return; }
}
static Pic picture(std::unique_lock<std::mutex>& l, u32 k) {
    Player& P = s_play; auto it = P.have.find(k); if (it == P.have.end() && g_fast) { P.cv.wait_for(l, std::chrono::seconds(5), [&] { return P.have.count(k) || P.broken; }); it = P.have.find(k); }
    if (it == P.have.end()) { s_late++; return nullptr; } s_shown++; return it->second;
}
extern "C" void movie_init(void) {
    const char* dir = getenv("JN_MOVIES"); if (!dir || !*dir) return; WIN32_FIND_DATAA d; HANDLE h = FindFirstFileA((std::string(dir) + "/*.idx").c_str(), &d); if (h == INVALID_HANDLE_VALUE) { rt_log("movies: none in %s", dir); return; }
    do {
        std::string p = std::string(dir) + "/" + d.cFileName; FILE* f = fopen(p.c_str(), "rb"); if (!f) continue; u32 hd[4]; std::vector<u64> v;
        if (fread(hd, 4, 4, f) == 4 && hd[0] == LIST && hd[3] && hd[3] < 100000) { v.resize(hd[3] * 3); if (fread(v.data(), 8, v.size(), f) == v.size()) { for (u32 i = 0; i < v.size(); i++) s_spots[i % 3].push_back({v[i], (u32)s_clips.size(), i / 3}); s_clips.push_back({p.substr(0, p.size() - 4) + ".mp4", hd[3], (int)hd[2]}); } } fclose(f);
    } while (FindNextFileA(h, &d));
    FindClose(h); for (auto& v : s_spots) std::sort(v.begin(), v.end(), [](const Spot& a, const Spot& b) { return a.id != b.id ? a.id < b.id : a.clip != b.clip ? a.clip < b.clip : a.pic < b.pic; });
    std::vector<Movie> m; search(std::string(disc_root()) + "/files", m); for (auto& x : m) for (u32 i = 0; i < s_clips.size(); i++) if (s_clips[i].file.size() > x.name.size() + 5 && s_clips[i].file.substr(std::string(dir).size() + 1) == x.name + ".mp4") s_where.push_back({x.path.substr(strlen(disc_root()) + 7), x.at, i});
    rt_log("movies: %zu in 4K, %zu on the disc", s_clips.size(), s_where.size()); if (!s_clips.empty()) s_play.th = std::thread([] { s_play.run(); });
}
extern "C" void movie_shutdown(void) {
    if (!s_play.th.joinable()) return; { std::lock_guard<std::mutex> l(s_play.mu); s_play.quit = true; s_play.cv.notify_all(); } s_play.th.join(); if (s_shown || s_late) rt_log("movies: %llu pictures in 4K, %llu not ready in time", s_shown / 3, (s_late + 2) / 3);
}
// A plain brightness texture the size of a movie or of its colours. Returns a texture with the big picture, or 0.
extern "C" int movie_texture(const u8* tiled, int w, int h) {
    if (s_clips.empty() || !g_movies_on || !((w == 640 && h >= 448 && h <= 480) || (w == 320 && h >= 224 && h <= 240))) return 0;
    static std::vector<u8> px; px.resize(w * h); for (int y = 0; y < h; y += 4) for (int x = 0; x < w; x += 8, tiled += 32) for (int j = 0; j < 4 && y + j < h; j++) memcpy(&px[(y + j) * w + x], tiled + j * 8, 8);
    u64 id = hash(px.data(), w * h); Player& P = s_play; const Spot* best = NULL; int plane = 0; u32 far_ = ~0u; std::unique_lock<std::mutex> l(P.mu);
    if (w == 640) best = find(0, id, h, far_); else for (int q = 1; q < 3; q++) if (const Spot* b = find(q, id, h * 2, far_)) { best = b; plane = q; }
    if (!best) return 0; if (!plane || (int)best->clip != P.clip || P.dist(best->pic) < 30) turn_to(best);
    Pic b = picture(l, best->pic); l.unlock(); if (!b || b->whole) return 0;
    size_t n = (size_t)b->w * b->h; return plane ? r_tex_plane(b->w / 2, b->h / 2, b->nv12.data() + n, 2, plane - 1) : r_tex_plane(b->w, b->h, b->nv12.data(), 1, 0);
}
// A display buffer that the game filled itself. Returns 1 when the big picture is in *tex.
extern "C" int movie_frame(const u8* yuyv, int w, int h, int* tex) {
    static int id, clip = -1; static u32 pic; if (s_clips.empty() || !g_movies_on || w != 640 || h != 480) return 0;
    static std::vector<u8> px; px.resize(w * h); for (int i = 0; i < w * h; i++) px[i] = yuyv[i * 2];
    Player& P = s_play; std::unique_lock<std::mutex> l(P.mu); const Spot* b = NULL; u32 far_ = ~0u; for (int y = 480; y >= 448 && !b; y -= 8) b = find(0, hash(px.data() + (480 - y) / 2 * w, w * y), y, far_);
    if (!b) return 0; P.whole = true; turn_to(b); if (id && clip == (int)b->clip && pic == b->pic) { *tex = id; return 1; }      // it is still on
    Pic p = picture(l, b->pic); l.unlock(); if (!p || !p->whole) return 0;
    if (id) r_tex_free(id);
    if (p->h == OW * 3 / 4) { const u32* q = p->rgb.data(); id = r_tex_create(p->w, p->h, 1, &q); }
    else { static std::vector<u32> full; full.assign((size_t)OW * (OW * 3 / 4), 0xFF000000u); memcpy(&full[(size_t)(OW * 3 / 4 - p->h) / 2 * OW], p->rgb.data(), p->rgb.size() * 4); const u32* q = full.data(); id = r_tex_create(OW, OW * 3 / 4, 1, &q); }
    s_shown += 2; clip = b->clip; pic = b->pic; *tex = id; return 1;
}
