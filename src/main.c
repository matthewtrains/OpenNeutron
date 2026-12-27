// Program entry: options, window, frame pacing.
#include "runtime.h"
#include "game.h"
#include <windows.h>
#include <intrin.h>
#include <direct.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

int g_verbose; volatile int g_quit;
static FILE* s_logf; static int s_headless, s_fullscreen; int g_fast, g_occluded; static u32 s_max_fields, s_shot_every; static char s_shot_dir[400];
int cpu_setup(void); void cpu_start(u32 entry); void cpu_run(void); void cpu_dump(void); int extract_textures(const char* disc, const char* out); void gx_stats(void);

void rt_log(const char* fmt, ...) {
    va_list a; va_start(a, fmt); char b[2048]; vsnprintf(b, sizeof b, fmt, a); va_end(a);
    fprintf(stderr, "%s\n", b);
    if (s_logf) { fprintf(s_logf, "%s\n", b); fflush(s_logf); }
}

int r_vsync_interval(void);
void window_fullscreen(void); void sample_start(void); void sample_report(void);
static void pace(void) {
    static LARGE_INTEGER freq, next; static HANDLE timer;
    LARGE_INTEGER now;
    static int synced;               // the display paces the game while its refresh allows it
    int sync = !s_headless && !g_occluded && r_vsync_interval() > 0;
    if (sync) { synced = 1; return; }
    if (synced) { synced = 0; QueryPerformanceCounter(&next); }
    if (!freq.QuadPart) {
        QueryPerformanceFrequency(&freq); QueryPerformanceCounter(&next);
        timer = CreateWaitableTimerExW(NULL, NULL, 2 /* high resolution */, TIMER_ALL_ACCESS);
    }
    next.QuadPart += freq.QuadPart * 1001 / 60000;
    QueryPerformanceCounter(&now);
    s64 left = next.QuadPart - now.QuadPart;
    if (left < -freq.QuadPart / 10) { next = now; return; }     // fell behind: do not race to catch up
    if (left > freq.QuadPart / 1000 && timer) {
        LARGE_INTEGER due; due.QuadPart = -(left * 10000000 / freq.QuadPart - 5000);
        if (due.QuadPart < 0) { SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE); WaitForSingleObject(timer, 100); }
    }
    do { YieldProcessor(); QueryPerformanceCounter(&now); } while (now.QuadPart < next.QuadPart);
}

// Windows runs programs whose window is not active in a power-saving mode (slower cores, coarser timers).
// Opt out, and put the game thread slightly ahead of ordinary background work such as compilers.
// On processors with fast and slow cores, keep the game thread on the fast ones
static void use_fast_cores(void) {
    ULONG len = 0; GetSystemCpuSetInformation(NULL, 0, &len, GetCurrentProcess(), 0);
    SYSTEM_CPU_SET_INFORMATION* s = malloc(len); if (!s || !GetSystemCpuSetInformation(s, len, &len, GetCurrentProcess(), 0)) { free(s); return; }
    ULONG ids[256], n = 0, all = 0; BYTE best = 0; char* p = (char*)s, * e = p + len;
    for (char* q = p; q < e; q += ((SYSTEM_CPU_SET_INFORMATION*)q)->Size) { SYSTEM_CPU_SET_INFORMATION* i = (void*)q; if (i->Type == CpuSetInformation) { all++; if (i->CpuSet.EfficiencyClass > best) best = i->CpuSet.EfficiencyClass; } }
    for (char* q = p; q < e; q += ((SYSTEM_CPU_SET_INFORMATION*)q)->Size) { SYSTEM_CPU_SET_INFORMATION* i = (void*)q; if (i->Type == CpuSetInformation && i->CpuSet.EfficiencyClass == best && n < 256) ids[n++] = i->CpuSet.Id; }
    if (n && n < all && SetThreadSelectedCpuSets(GetCurrentThread(), ids, n)) rt_log("cpu: using the %lu performance threads of %lu", n, all);
    free(s);
}
static void keep_full_speed(void) {
    PROCESS_POWER_THROTTLING_STATE p = {PROCESS_POWER_THROTTLING_CURRENT_VERSION, 1 | 4 /* execution speed, timer resolution */, 0};
    if (!SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &p, sizeof p)) {
        p.ControlMask = 1;      // Windows 10 only knows the first one
        if (!SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &p, sizeof p)) rt_log("could not turn off background throttling (error %lu)", GetLastError());
    }
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
}

extern u64 g_t_gx; static u64 s_t_present, s_t0;
// Frame rhythm: how long each field took to compute, and how many fields each picture stayed up
static u32 s_shot_from; static u32 s_hist[8], s_hold[8], s_stat_from; static double s_worst;
static void field_stats(u32 xfb) {
    static LARGE_INTEGER f, last_end; static u32 last_xfb, held; LARGE_INTEGER now; if (!f.QuadPart) QueryPerformanceFrequency(&f); QueryPerformanceCounter(&now);
    if (last_end.QuadPart && g_vi_fields >= s_stat_from) {
        double ms = (double)(now.QuadPart - last_end.QuadPart) * 1000 / f.QuadPart; if (ms > s_worst) s_worst = ms;
        s_hist[ms < 4 ? 0 : ms < 8 ? 1 : ms < 12 ? 2 : ms < 16 ? 3 : ms < 20 ? 4 : ms < 33 ? 5 : ms < 60 ? 6 : 7]++;
        if (xfb != last_xfb) { s_hold[held < 7 ? held : 7]++; held = 0; } held++;
    }
    last_xfb = xfb;
    last_end = now;
}
extern u32 g_frames;
void host_field(u32 xfb, int w, int h) {
    field_stats(g_frames);
    if (getenv("JN_RAMSEQ")) {    // JN_RAMSEQ=dir,from,count: dump memory on consecutive fields (debugging)
        char dir[300]; u32 from = 0, cnt = 0; if (sscanf(getenv("JN_RAMSEQ"), "%299[^,],%u,%u", dir, &from, &cnt) == 3 && g_vi_fields >= from && g_vi_fields < from + cnt) {
            char p[340]; snprintf(p, sizeof p, "%s/%04u.bin", dir, g_vi_fields - from); FILE* f = fopen(p, "wb"); if (f) { fwrite(ram_ptr(0), 1, GC_MAIN_RAM_SIZE, f); fclose(f); }
        }
    }
    u64 t = __rdtsc(); if (!s_t0) s_t0 = t;
    if (!s_headless) window_pump();
    gx_present(xfb, w, h); s_t_present += __rdtsc() - t;
    if (s_shot_every && g_vi_fields >= s_shot_from && g_vi_fields % s_shot_every == 0) {
        char p[500]; snprintf(p, sizeof p, "%s/f%06u.png", s_shot_dir, g_vi_fields); gx_capture(p);
    }
    if (s_max_fields && g_vi_fields >= s_max_fields) g_quit = 1;
    if (!g_fast) pace();
}

int main(int argc, char** argv) {
    const char* disc = "disc"; const char* save = "save"; const char* extract = NULL;
    for (int i = 1; i < argc; i++) {
        const char* a = argv[i]; const char* v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--disc") && v) disc = argv[++i];
        else if (!strcmp(a, "--save") && v) save = argv[++i];
        else if (!strcmp(a, "--log") && v) s_logf = fopen(argv[++i], "w");
        else if (!strcmp(a, "--fields") && v) s_max_fields = strtoul(argv[++i], NULL, 0);
        else if (!strcmp(a, "--shots") && i + 2 < argc) { s_shot_every = strtoul(argv[++i], NULL, 0); snprintf(s_shot_dir, sizeof s_shot_dir, "%s", argv[++i]); }
        else if (!strcmp(a, "--input") && v) { if (!input_script(argv[++i])) return 2; }
        else if (!strcmp(a, "--wav") && v) _putenv_s("JN_WAV", argv[++i]);
        else if (!strcmp(a, "--scale") && v) _putenv_s("JN_SCALE", argv[++i]);
        else if (!strcmp(a, "--textures") && v) _putenv_s("JN_TEXTURES", argv[++i]);
        else if (!strcmp(a, "--extract-textures") && v) extract = argv[++i];
        else if (!strcmp(a, "--fullscreen")) s_fullscreen = 1;
        else if (!strcmp(a, "--headless")) s_headless = 1;
        else if (!strcmp(a, "--fast")) g_fast = 1;
        else if (!strcmp(a, "-v")) g_verbose++;
        else { fprintf(stderr, "usage: %s [--disc dir] [--save dir] [--log file] [--fields n] [--shots n dir] [--scale 1-8] [--textures dir] [--extract-textures dir] [--fullscreen] [--input script] [--wav file] [--headless] [--fast] [-v]\n", argv[0]); return 2; }
    }
    if (extract) return extract_textures(disc, extract);
    if (getenv("JN_SHOTFROM")) s_shot_from = strtoul(getenv("JN_SHOTFROM"), NULL, 0);
    sample_start();
    if (getenv("JN_STATS")) s_stat_from = strtoul(getenv("JN_STATS"), NULL, 0);
    _mkdir(save);
    use_fast_cores();
    if (!s_headless) keep_full_speed();
    void* wnd = NULL;
    if (!disc_open(disc) || !cpu_setup()) return 1;
    hw_init(); dsp_init(); exi_init(save); audio_init(s_headless || g_fast);
    if (!s_headless) { wnd = window_create(1280, 960, save); if (s_fullscreen) window_fullscreen(); }
    if (!gx_init(wnd)) return 1;
    u32 entry = disc_boot(); if (!entry) return 1;
    cpu_start(entry);
    LARGE_INTEGER f, t0, t1; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0);
    cpu_run();
    QueryPerformanceCounter(&t1);
    double sec = (double)(t1.QuadPart - t0.QuadPart) / f.QuadPart;
    rt_log("ran %u fields in %.2fs (%.0f%% of real time)", g_vi_fields, sec, g_vi_fields / 59.94 / sec * 100);
    rt_log("time: gx %.0f%%, present %.0f%%, game code and hardware %.0f%%", 100.0 * g_t_gx / (__rdtsc() - s_t0), 100.0 * s_t_present / (__rdtsc() - s_t0), 100.0 - 100.0 * (g_t_gx + s_t_present) / (__rdtsc() - s_t0));
    sample_report();
    rt_log("field time ms <4:%u <8:%u <12:%u <16:%u <20:%u <33:%u <60:%u more:%u worst %.1f; picture held 1:%u 2:%u 3:%u 4+:%u", s_hist[0], s_hist[1], s_hist[2], s_hist[3], s_hist[4], s_hist[5], s_hist[6], s_hist[7], s_worst, s_hold[1], s_hold[2], s_hold[3], s_hold[4] + s_hold[5] + s_hold[6] + s_hold[7]);
    if (g_verbose || g_quit == 2) cpu_dump();
    gx_stats(); audio_shutdown(); gx_shutdown();
    return g_quit == 2 ? 3 : 0;
}
