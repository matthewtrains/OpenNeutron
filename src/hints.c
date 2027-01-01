// "Tutorial messages: off". Attack of the Twonkies explains its controls in Jimmy's lab: Vox talks, the camera is taken away and
// Jimmy is held still. These lessons are part of the game's scripts, which also unlock the next door, hand out the pickups and
// count the points. So the scripts stay, and only the talking, the camera work and the waiting are jumped over: at the
// start of each such stretch the script gets a "go to" to its end. The scripts read the same on the disc and in memory, so
// it is done while the level is read, and in memory when the setting changes during play.
#include "runtime.h"
#include "game.h"
#include <string.h>

int g_no_hints;

#ifdef GAME_HINTS
enum { OP_BRA = 26, OP_BRZ = 27, OP_RET = 32, FIRST0 = 40, FIRST1 = 51 };         // GameMonkey byte code; a "go to" is its number and the place, counted in bytes. FIRST: how every stretch below starts
typedef struct { u16 from, to; } Skip;
typedef struct { u32 at, len; u16 key, key_to; const Skip* skip; int n; } Script;      // at = where in the file; key = a "go to if not" that tells it from others

static const Skip s_ready[] = { {352, 488}, {664, 800} };
static const Skip s_lessons[] = {
    {420, 652}, {708, 820}, {908, 948}, {980, 1200}, {1312, 1468}, {1568, 1600},                                            // a button to press
    {1824, 1856}, {2028, 2068}, {2096, 2392}, {2436, 2468}, {2588, 2620}, {2652, 3012}, {3112, 3144}, {3260, 3416}, {3588, 3628},    // jumping
    {4012, 5296}, {5340, 5412}, {5444, 5536},           // the camera
    {5824, 5924}, {6024, 6092},                         // pickups
    {6296, 6436}, {6576, 6644}, {6784, 6884},           // inventions, the quick choice, Goddard
    {7124, 7396}, {7472, 7572}, {7760, 7824}, {7948, 8012},         // blueprints
    {8376, 8476},                                       // saving
};
static const Skip s_later[] = { {32, 148} }, s_push[] = { {32, 144} };
#define S(a) a, sizeof a / sizeof *a
static const Script s_script[] = {
    { 4135712, 876, 56, 100, S(s_ready) }, { 4136616, 8828, 52, 96, S(s_lessons) },
    { 4173504, 152, 64, 148, S(s_later) },              // a hint after a while
    { 4174168, 184, 64, 180, S(s_push) },               // Vox, when nothing has been done for some time
};

static u32 be(const u8* p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static void put(u8* p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }
static int is_script(const Script* s, const u8* p) { return be(p + s->key) == OP_BRZ && be(p + s->key + 4) == s->key_to && be(p + s->len - 4) == OP_RET; }

// A piece of a file has been read
void hints_read(const char* path, u32 at, u8* d, u32 len) {
    if (!g_no_hints || _stricmp(path, GAME_HINTS)) return;
    for (int i = 0; i < 4; i++) for (int k = 0; k < s_script[i].n; k++) {
        u32 p = s_script[i].at + s_script[i].skip[k].from; u8 w[8]; put(w, OP_BRA); put(w + 4, s_script[i].skip[k].to);
        for (u32 b = 0; b < 8; b++) if (p + b >= at && p + b < at + len) d[p + b - at] = w[b];
    }
}

// Once a field: has the setting changed during play?
void hints_field(void) {
    static int was; if (was == g_no_hints) return; was = g_no_hints;
    int found = 0;
    for (int i = 0; i < 4; i++) {
        const Script* s = &s_script[i]; const Skip* a = s->skip;
        for (u32 p = 0; p + s->len <= GC_MAIN_RAM_SIZE; p += 4) {
            u8* d = ram_ptr(0x80000000u + p); if (!is_script(s, d)) continue;
            int off = be(d + a->from) == OP_BRA && be(d + a->from + 4) == a->to;
            if (off == g_no_hints) continue;
            int same = 1; for (int k = 0; k < s->n && same; k++) same = off ? be(d + a[k].from) == OP_BRA && be(d + a[k].from + 4) == a[k].to : be(d + a[k].from) == FIRST0 && be(d + a[k].from + 4) == FIRST1;
            if (!same) continue;
            for (int k = 0; k < s->n; k++) { put(d + a[k].from, off ? FIRST0 : OP_BRA); put(d + a[k].from + 4, off ? FIRST1 : a[k].to); }
            found++;
        }
    }
    rt_log("tutorial messages: %s, %d scripts changed", g_no_hints ? "off" : "on", found);
}
#else
void hints_read(const char* path, u32 at, u8* d, u32 len) { }
void hints_field(void) { }
#endif
