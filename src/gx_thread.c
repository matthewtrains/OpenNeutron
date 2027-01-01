// Drawing on a thread of its own. The game's thread only looks through the commands for the points where the game asks to be
// told that drawing is done (gx_scan.c), and waits there until it is. For the game everything stays as if drawn at once,
// so it runs the same way every time.
// The drawing thread also shows the pictures. While the display cannot take one yet, it goes on drawing the next.
#include "runtime.h"
#include <windows.h>
#include <intrin.h>
void draw_commands(const u8* d, u32 len); int draw_present(u32 xfb, int w, int h); int draw_present_step(void); void draw_poke(u32 a, u32 v);
int draw_init(void* wnd); void draw_shutdown(void); void draw_capture(const char* path); void draw_capture_between(const char* path);
int boot_active(void); void draw_boot_idle(void); void* r_turn(void); void r_turn_taken(void); void use_fast_cores(void); extern u64 g_t_gx, g_t_present; extern int g_fast;

enum { DATA, PRESENT, SKIP, QUIT };
typedef struct { u32 kind, len; u32 xfb; u16 w, h; } Rec;
#define RING (48u << 20)
#define CHUNK 8192                                            // hand over at least this much at a time
static u8* s_ring; static u64 s_open; static Rec* s_cur;      // s_open: end of what the game's thread has written
static volatile u64 s_head, s_tail, s_want; static volatile LONG s_shown_n, s_shown_want; static LONG s_posted;
static HANDLE s_thr, s_work, s_done; static unsigned s_csr;

static void notify(void) { MemoryBarrier(); if ((s_want && s_tail >= s_want) || (s_shown_want && s_shown_n - s_shown_want >= 0)) SetEvent(s_done); }
static DWORD WINAPI worker(void* u) {
    (void)u; int job = 0; _mm_setcsr(s_csr); use_fast_cores(); SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    for (;;) {
        Rec* r = s_head != s_tail ? (Rec*)(s_ring + s_tail % RING) : NULL;
        if (job && !(r && r->kind != PRESENT && r->kind != QUIT)) {                 // nothing to draw meanwhile: wait for the display or for work
            HANDLE h[2] = {r_turn(), s_work}; int only = r != NULL;
            if (h[0]) { DWORD w = WaitForMultipleObjects(only ? 1 : 2, h, FALSE, 100); if (w == WAIT_OBJECT_0 + 1) continue; r_turn_taken(); }
        } else if (job) {
            HANDLE h = r_turn(); if (h && WaitForSingleObject(h, 0) != WAIT_OBJECT_0) goto draw; r_turn_taken();
        } else if (!r) { if (!boot_active()) WaitForSingleObject(s_work, INFINITE); else if (WaitForSingleObject(s_work, 50) == WAIT_TIMEOUT) draw_boot_idle(); continue; }
        else goto draw;
        { u64 t = __rdtsc(); if (draw_present_step()) { job = 0; InterlockedIncrement(&s_shown_n); notify(); } g_t_present += __rdtsc() - t; }
        continue;
    draw:
        if (r->kind == DATA) draw_commands((u8*)(r + 1), r->len);
        else if (r->kind == PRESENT) {
            u64 t = __rdtsc(); job = !draw_present(r->xfb, r->w, r->h); if (!job) InterlockedIncrement(&s_shown_n); g_t_present += __rdtsc() - t;
        }
        int quit = r->kind == QUIT; MemoryBarrier(); s_tail += r->len + 15 + sizeof(Rec) & ~15ull; notify(); if (quit) return 0;
    }
}
static void wait_for(volatile u64* want, u64 v, int presents) {
    #define READY (presents ? s_shown_n - (LONG)v >= 0 : s_tail >= v)
    for (int i = 0; i < 2000 && !READY; i++) YieldProcessor();
    if (READY) return;
    if (presents) s_shown_want = (LONG)v ? (LONG)v : 1; else *want = v;
    MemoryBarrier();
    while (!READY) {      // the display may need an answer from the window while its size changes
        MSG m; if (MsgWaitForMultipleObjects(1, &s_done, FALSE, 100, QS_SENDMESSAGE) == WAIT_OBJECT_0 + 1) PeekMessageW(&m, NULL, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
    }
    if (presents) s_shown_want = 0; else *want = 0;
}
static void publish(void) {
    if (!s_cur) return;
    s_open += s_cur->len + 15 + sizeof(Rec) & ~15ull; s_cur = NULL; MemoryBarrier(); s_head = s_open; SetEvent(s_work);
}
static Rec* space(u32 len) {                                  // room for a record of len bytes in one piece
    u32 need = len + 64, at = (u32)(s_open % RING);
    if (at + need > RING) { while (s_open + (RING - at) + 16 - s_tail > RING) wait_for(&s_want, s_tail + 1, 0); Rec* r = (Rec*)(s_ring + at); r->kind = SKIP; r->len = RING - at - sizeof(Rec); s_cur = r; publish(); }
    while (s_open + need - s_tail > RING) wait_for(&s_want, s_tail + 1, 0);
    return (Rec*)(s_ring + s_open % RING);
}
static u32 s_room;
static void push(const u8* d, u32 n) {
    if (s_cur && s_cur->len + n > s_room) publish();
    if (!s_cur) { s_room = n > CHUNK * 2 ? n : CHUNK * 2; s_cur = space(s_room); s_cur->kind = DATA; s_cur->len = 0; }
    memcpy((u8*)(s_cur + 1) + s_cur->len, d, n); s_cur->len += n; if (s_cur->len >= CHUNK) publish();
}
static double s_waited; static double ms(void) { static LARGE_INTEGER f; LARGE_INTEGER t; if (!f.QuadPart) QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t); return (double)t.QuadPart * 1000 / f.QuadPart; }
void gx_rested(double t) { s_waited += t; }
void gx_sync(void) {                                          // until everything asked for so far is drawn
    if (!s_thr) return; publish(); if (s_tail >= s_open) return; double t = ms(); wait_for(&s_want, s_open, 0); s_waited += ms() - t;
}
u32 gx_run(const u8* d, u32 len) {
    u32 p = 0, sig[16]; int n;
    do {
        n = 0; u32 u = gx_scan(d + p, len - p, sig, &n, 16); if (u) push(d + p, u); p += u;
        if (n) { gx_sync(); for (int i = 0; i < n; i++) gx_signal(sig[i]); }
    } while (n);
    return p;
}
// The game may run ahead by one field when it needs the time. Otherwise it waits, so that buttons act as soon as they can.
void gx_present(u32 xfb, int w, int h) {
    publish(); Rec* r = space(0); r->kind = PRESENT; r->len = 0; r->xfb = xfb; r->w = (u16)w; r->h = (u16)h; s_cur = r; publish(); s_posted++;
}
void gx_rest(void) {                                          // until the last picture has had its time on the display
    static double last; static u64 drawn; static int ahead; static double tsc; static u64 t0; static double m0; double now = ms();
    if (!t0) { t0 = __rdtsc(); m0 = now; } else if (now - m0 > 200) tsc = (double)(__rdtsc() - t0) / (now - m0);
    double busy = now - last - s_waited + (tsc > 0 ? (double)(g_t_gx - drawn) / tsc : 0); drawn = g_t_gx;
    if (busy > 9) ahead = 120; else if (ahead) ahead--;
    wait_for(NULL, (u64)(u32)(s_posted - (ahead || g_fast ? 1 : 0)), 1);
    last = ms(); s_waited = 0;
}
void gx_poke(u32 a, u32 v) { gx_sync(); draw_poke(a, v); }
void gx_capture(const char* path, const char* between) { gx_sync(); draw_capture(path); draw_capture_between(between); }
int gx_init(void* wnd) {
    if (!draw_init(wnd)) return 0;
    s_ring = VirtualAlloc(NULL, RING, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE); s_work = CreateEventW(NULL, FALSE, FALSE, NULL); s_done = CreateEventW(NULL, FALSE, FALSE, NULL);
    s_csr = _mm_getcsr(); s_thr = s_ring ? CreateThread(NULL, 0, worker, NULL, 0, NULL) : NULL; return s_thr != NULL;
}
void gx_shutdown(void) {
    if (s_thr) { publish(); Rec* r = space(0); r->kind = QUIT; r->len = 0; s_cur = r; publish(); WaitForSingleObject(s_thr, 2000); s_thr = NULL; }
    draw_shutdown();
}
