// Program entry: options, window, frame pacing.
#include "runtime.h"
#include "game.h"
#include <windows.h>
#include <intrin.h>
#include <direct.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

int g_closing; int g_verbose; volatile int g_quit; extern int g_mute, g_no_rumble;
static FILE* s_logf; static int s_scripted, s_headless, s_fullscreen; int g_fast, g_occluded; static u32 s_max_fields, s_shot_every; static char s_shot_dir[400];
int cpu_setup(void); void cpu_start(u32 entry); void cpu_run(void); void cpu_dump(void); int extract_textures(const char* disc, const char* out); void gx_stats(void);

void rt_log(const char* fmt, ...) {
    va_list a; va_start(a, fmt); char b[2048]; vsnprintf(b, sizeof b, fmt, a); va_end(a);
    fprintf(stderr, "%s\n", b);
    if (s_logf) { fprintf(s_logf, "%s\n", b); fflush(s_logf); }
}

int r_vsync_interval(void); int gx_paced(void);
void window_fullscreen(void); void sample_start(void); void sample_report(void);
static void pace(void) {
    static LARGE_INTEGER freq, next; static HANDLE timer;
    LARGE_INTEGER now;
    static int synced;               // the display paces the game while its refresh allows it
    int sync = !s_headless && !g_occluded && (gx_paced() || r_vsync_interval() > 0);
    if (sync) { synced = 1; return; }
    if (synced) { synced = 0; QueryPerformanceCounter(&next); }
    if (!freq.QuadPart) {
        QueryPerformanceFrequency(&freq); QueryPerformanceCounter(&next);
        timer = CreateWaitableTimerExW(NULL, NULL, 2 /* high resolution */, TIMER_ALL_ACCESS);
    }
    next.QuadPart += freq.QuadPart * 1001 / 60000;
    QueryPerformanceCounter(&now);
    s64 left = next.QuadPart - now.QuadPart; LARGE_INTEGER was = now;
    if (left < -freq.QuadPart / 10) { next = now; return; }     // fell behind: do not race to catch up
    if (left > freq.QuadPart / 1000 && timer) {
        LARGE_INTEGER due; due.QuadPart = -(left * 10000000 / freq.QuadPart - 5000);
        if (due.QuadPart < 0) { SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE); WaitForSingleObject(timer, 100); }
    }
    do { YieldProcessor(); QueryPerformanceCounter(&now); } while (now.QuadPart < next.QuadPart);
    gx_rested((double)(now.QuadPart - was.QuadPart) * 1000 / freq.QuadPart);
}

// Windows runs programs whose window is not active in a power-saving mode (slower cores, coarser timers).
// Opt out, and put the game thread slightly ahead of ordinary background work such as compilers.
// On processors with fast and slow cores, keep the game thread on the fast ones
void use_fast_cores(void) {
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

extern u64 g_t_gx; u64 g_t_present; static u64 s_t0;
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
void host_field(void) {
    field_stats(g_frames); jimmy_field(); cpu_shape_field(); hints_field();
    if (getenv("JN_RAMSEQ")) {    // JN_RAMSEQ=dir,from,count: dump memory on consecutive fields (debugging)
        char dir[300]; u32 from = 0, cnt = 0; if (sscanf(getenv("JN_RAMSEQ"), "%299[^,],%u,%u", dir, &from, &cnt) == 3 && g_vi_fields >= from && g_vi_fields < from + cnt) {
            char p[340]; snprintf(p, sizeof p, "%s/%04u.bin", dir, g_vi_fields - from); FILE* f = fopen(p, "wb"); if (f) { fwrite(ram_ptr(0), 1, GC_MAIN_RAM_SIZE, f); fclose(f); }
        }
    }
    if (getenv("JN_POKE")) {      // JN_POKE=field:address=hexbytes[,...]: change memory on that field (debugging)
        char* p = getenv("JN_POKE"); u32 f, a; int n; while (sscanf(p, "%u:%x=%n", &f, &a, &n) == 2) { p += n; for (u32 b; sscanf(p, "%2x", &b) == 1; p += 2, a++) if (f == g_vi_fields && ram_ok(a, 1)) *ram_ptr(a) = (u8)b; if (*p++ != ',') break; }
    }
    if (!s_t0) s_t0 = __rdtsc();
    exi_field(); { static int left = 300; if (g_closing && (!exi_card_busy() || !left--)) g_quit = 1; }      // not in the middle of a save
}
void host_picture(u32 xfb, int w, int h) {
    gx_present(xfb, w, h);
    if (s_shot_every && g_vi_fields >= s_shot_from && g_vi_fields % s_shot_every == 0) {
        char p[500]; snprintf(p, sizeof p, "%s/f%06u.png", s_shot_dir, g_vi_fields);
        char q[500]; snprintf(q, sizeof q, "%s/f%06u_between.png", s_shot_dir, g_vi_fields); gx_capture(p, q);
    }
    if (s_max_fields && g_vi_fields >= s_max_fields) g_quit = 1;
    if (!s_headless) window_pump();
    gx_rest(); if (!g_fast) pace();
    if (!s_headless) window_pump();          // the mouse, as it is now
    while (menu_step() && !g_quit && !g_closing) {      // settings are open: the same picture again, and no time passes for the game
        gx_present(xfb, w, h); gx_rest(); if (!g_fast) pace(); if (!s_headless) window_pump();
    }
}

static double process_ms(void) { FILETIME x, y, k, u; GetProcessTimes(GetCurrentProcess(), &x, &y, &k, &u); return ((double)k.dwLowDateTime + u.dwLowDateTime + (double)(k.dwHighDateTime + u.dwHighDateTime) * 4294967296.0) / 1e4; }
int movies_make(const char* disc, const char* out, const char* tool, u32 limit);
int main(int argc, char** argv) {
    const char* disc = "disc"; const char* save = "save"; const char* extract = NULL; const char *movies = NULL, *tool = NULL;
    for (int i = 1; i < argc; i++) {
        const char* a = argv[i]; const char* v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--disc") && v) disc = argv[++i];
        else if (!strcmp(a, "--save") && v) save = argv[++i];
        else if (!strcmp(a, "--log") && v) s_logf = fopen(argv[++i], "w");
        else if (!strcmp(a, "--fields") && v) s_max_fields = strtoul(argv[++i], NULL, 0);
        else if (!strcmp(a, "--shots") && i + 2 < argc) { s_shot_every = strtoul(argv[++i], NULL, 0); snprintf(s_shot_dir, sizeof s_shot_dir, "%s", argv[++i]); }
        else if (!strcmp(a, "--input") && v) { if (!input_script(argv[++i])) return 2; s_scripted = 1; }
        else if (!strcmp(a, "--wav") && v) _putenv_s("JN_WAV", argv[++i]);
        else if (!strcmp(a, "--scale") && v) _putenv_s("JN_SCALE", argv[++i]);
        else if (!strcmp(a, "--fps") && v) _putenv_s("JN_FPS", argv[++i]);
        else if (!strcmp(a, "--textures") && v) _putenv_s("JN_TEXTURES", argv[++i]);
        else if (!strcmp(a, "--jimmy") && v) _putenv_s("JN_JIMMY", argv[++i]);
        else if (!strcmp(a, "--extract-textures") && v) extract = argv[++i];
        else if (!strcmp(a, "--make-movies") && i + 2 < argc) { movies = argv[++i]; tool = argv[++i]; }
        else if (!strcmp(a, "--movies") && v) _putenv_s("JN_MOVIES", argv[++i]);
        else if (!strcmp(a, "--textures-off")) g_textures_on = 0;       // known, for the settings during play
        else if (!strcmp(a, "--movies-off")) g_movies_on = 0;
        else if (!strcmp(a, "--outside") && v) _putenv_s("JN_OUTSIDE", argv[++i]);
        else if (!strcmp(a, "--outside-textures") && v) _putenv_s("JN_OUTTEX", argv[++i]);
        else if (!strcmp(a, "--outside-off")) g_outside = 0;
        else if (!strcmp(a, "--outside-plain")) g_outside = 2;
        else if (!strcmp(a, "--jimmy-off")) _putenv_s("JN_JIMMYOFF", "1");
        else if (!strcmp(a, "--invert-x")) g_invert_x = 1;
        else if (!strcmp(a, "--invert-y")) g_invert_y = 1;
        else if (!strcmp(a, "--mouse-speed") && v) g_mouse_speed = atoi(argv[++i]);
        else if (!strcmp(a, "--volume") && v) g_volume = atoi(argv[++i]);
        else if (!strcmp(a, "--no-hints")) g_no_hints = 1;
        else if (!strcmp(a, "--fullscreen")) s_fullscreen = 1;
        else if (!strcmp(a, "--headless")) s_headless = 1;
        else if (!strcmp(a, "--no-rumble")) g_no_rumble = 1;
        else if (!strcmp(a, "--buttons") && v) { if (!input_show_buttons(argv[++i])) { fprintf(stderr, "--buttons: auto, keyboard, xbox, playstation or gamecube\n"); return 2; } }
        else if (!strcmp(a, "--wide")) g_wide = 1;
        else if (!strcmp(a, "--original-animation")) g_motion = 0;
        else if (!strcmp(a, "--mute")) g_mute = 1;
        else if (!strcmp(a, "--fast")) g_fast = 1;
        else if (!strcmp(a, "-v")) g_verbose++;
        else { fprintf(stderr, "usage: %s [--disc dir] [--save dir] [--log file] [--fields n] [--shots n dir] [--scale 1-8] [--fps 60-240] [--textures dir] [--extract-textures dir] [--movies dir] [--make-movies dir upscaler-dir] [--jimmy common.pak] [--outside NhoodN.pak] [--outside-textures dir] [--outside-plain] [--fullscreen] [--wide] [--original-animation] [--input script] [--wav file] [--mute] [--no-rumble] [--buttons auto|keyboard|xbox|playstation|gamecube] [--invert-x] [--invert-y] [--mouse-speed percent] [--volume percent] [--no-hints] [--textures-off] [--movies-off] [--jimmy-off] [--outside-off] [--headless] [--fast] [-v]\n", argv[0]); return 2; }
    }
    if (movies) return movies_make(disc, movies, tool, getenv("JN_MOVIEPICS") ? strtoul(getenv("JN_MOVIEPICS"), NULL, 0) : ~0u);
    if (extract) return extract_textures(disc, extract);
    if (getenv("JN_SHOTFROM")) s_shot_from = strtoul(getenv("JN_SHOTFROM"), NULL, 0);
    sample_start(); if (getenv("JN_EXTRA")) g_extra = (float)atof(getenv("JN_EXTRA"));
    if (getenv("JN_STATS")) s_stat_from = strtoul(getenv("JN_STATS"), NULL, 0);
    _mkdir(save); _putenv_s("JN_SAVEDIR", save);
    use_fast_cores();
    if (!s_headless) keep_full_speed();
    void* wnd = NULL;
    if (!disc_open(disc) || !cpu_setup()) return 1;
    hw_init(); dsp_init(); if (!exi_init(save)) return 1; audio_init(s_headless || g_fast);
    if (!s_headless) { wnd = window_create(1280, g_wide ? 720 : 960, save); if (s_fullscreen) window_fullscreen(); }
    menu_init(save); if (!gx_init(wnd)) return 1;
    boot_status("Loading the game's program"); u32 entry = disc_boot(); if (!entry) return 1;
    boot_status("Starting the game");
    cpu_start(entry);
    if (!s_headless && !s_scripted) cpu_set_clock(clock_now());     // tests stay repeatable
    LARGE_INTEGER f, t0, t1; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0);
    cpu_run();
    QueryPerformanceCounter(&t1);
    gx_sync(); double sec = (double)(t1.QuadPart - t0.QuadPart) / f.QuadPart;
    rt_log("ran %u fields in %.2fs (%.0f%% of real time)", g_vi_fields, sec, g_vi_fields / 59.94 / sec * 100);
    rt_log("time: drawing thread busy %.0f%% drawing, %.0f%% showing", 100.0 * g_t_gx / (__rdtsc() - s_t0), 100.0 * g_t_present / (__rdtsc() - s_t0));
    { FILETIME x, y, k, u; GetThreadTimes(GetCurrentThread(), &x, &y, &k, &u); rt_log("processor time: game thread %.1f ms, all %.1f ms a field", ((u64)(k.dwHighDateTime + u.dwHighDateTime) * 4294967296.0 + k.dwLowDateTime + u.dwLowDateTime) / 1e4 / g_vi_fields, process_ms() / g_vi_fields); }
    sample_report(); if (getenv("JN_PROF")) cpu_dump();
    rt_log("field time ms <4:%u <8:%u <12:%u <16:%u <20:%u <33:%u <60:%u more:%u worst %.1f; picture held 1:%u 2:%u 3:%u 4+:%u", s_hist[0], s_hist[1], s_hist[2], s_hist[3], s_hist[4], s_hist[5], s_hist[6], s_hist[7], s_worst, s_hold[1], s_hold[2], s_hold[3], s_hold[4] + s_hold[5] + s_hold[6] + s_hold[7]);
    if (g_verbose || g_quit == 2) cpu_dump();
    input_shutdown(); gx_stats(); audio_shutdown(); gx_shutdown();
    return g_quit == 2 ? 3 : 0;
}
