// Extra pictures between the game's own. The game moves everything once per 60 Hz field, so running it faster would
// only speed it up. Instead every finished frame is kept as a list of draws; for a picture in between, the list is
// drawn again into a second frame buffer with each vertex part of the way from where it was one frame earlier.
// Pieces of geometry are paired between frames by where their display list and vertices sit in the game's memory (curved
// surfaces share one display list), or by their texture coordinates when the game sends them directly.
#include "gx_internal.h"
#include <math.h>
#include <stdlib.h>

typedef struct { u64 key, list; u32 v, n; int prev, missed; } Seg;  // list: its display list alone, 0 for none; prev: first matching vertex of the earlier frame, or -1
enum { C_DRAW, C_CLEAR, C_COPY, C_BLIT, C_OUTSIDE, C_ROOM };
typedef struct { int op; u32 v, nv, i, ni, s, ns; GxDrawState st; GxPixelConst pc; int a[8]; float f[5]; } Cmd;
typedef struct {
    GxVertex* v; u16* i; Seg* s; Cmd* c; u32 nv, ni, ns, nc, cv, ci, cs, cc, seq; int id, bad;
    RoomConst room; int has_room; OutConst out; int has_out;                               // the neighborhood outside the windows, once a picture
    u32 paired_with; int still;                              // the frame prev refers to; still: nothing worth blending
} Frame;
#define NFRAME 6
static Frame s_f[NFRAME]; static Frame* s_rec; static u32 s_seq = 1, s_min = 1, s_shown, s_before;
static Seg s_pend[8192]; static u32 s_npend;
static struct { int id, sid; u32 pass; } s_map[64]; static int s_nmap; static u32 s_pass;
int g_smooth; u32 g_smooth_keep;                            // textures freed while recording frame n are kept until g_smooth_keep > n
static u64 s_st_seg, s_st_hit, s_st_frames, s_st_cuts;

#define GROW(p, n, cap, need) ((n) + (need) <= (cap) || grow((void**)&(p), &(cap), (n) + (need), sizeof *(p)))
static int grow(void** p, u32* cap, u32 need, size_t sz) {
    u32 c = *cap ? *cap : 1024; while (c < need) c *= 2;
    void* n = realloc(*p, c * sz); if (!n) return 0; *p = n; *cap = c; return 1;
}
u32 sm_recording(void) { return s_seq; }
static Frame* rec(void) {
    if (s_rec) return s_rec;
    Frame* o = NULL;                                         // the oldest one that is not on screen
    for (int k = 0; k < NFRAME; k++) { Frame* f = &s_f[k]; if (f->seq && (f->seq == s_shown || f->seq == s_before)) continue; if (!o || f->seq < o->seq) o = f; }
    o->nv = o->ni = o->ns = o->nc = 0; o->seq = 0; o->id = -1; o->bad = 0; o->paired_with = 0; o->has_out = o->has_room = 0; return s_rec = o;
}
static Cmd* cmd(int op) {
    Frame* f = rec(); if (!GROW(f->c, f->nc, f->cc, 1)) { f->bad = 1; return NULL; }
    Cmd* c = &f->c[f->nc++]; c->op = op; return c;
}

void sm_prim(u64 key, u64 list, u32 first, u32 count) {
    if (!g_smooth || !count) return;
    if (s_npend == sizeof s_pend / sizeof *s_pend) { rec()->bad = 1; return; }
    s_pend[s_npend++] = (Seg){key, list, first, count, -1};
}
void sm_drop(void) { s_npend = 0; }
u32 sm_take(void** seg, u32* cap) { u32 n = s_npend; s_npend = 0; if (n > *cap && !grow(seg, cap, n, sizeof(Seg))) return 0; if (n) memcpy(*seg, s_pend, n * sizeof(Seg)); return n; }
void sm_give(const void* seg, u32 n) { if (n) memcpy(s_pend, seg, n * sizeof(Seg)); s_npend = n; }
void sm_draw(const GxVertex* v, u32 nv, const u16* idx, u32 ni, const GxDrawState* st, const GxPixelConst* pc) {
    if (!g_smooth) return;
    Frame* f = rec(); Cmd* c = cmd(C_DRAW); if (!c) return;
    if (!GROW(f->v, f->nv, f->cv, nv) || !GROW(f->i, f->ni, f->ci, ni) || !GROW(f->s, f->ns, f->cs, s_npend)) { f->nc--; f->bad = 1; return; }
    c->v = f->nv; c->nv = nv; c->i = f->ni; c->ni = ni; c->s = f->ns; c->ns = s_npend; c->st = *st; c->pc = *pc;
    memcpy(f->v + f->nv, v, nv * sizeof *v); memcpy(f->i + f->ni, idx, ni * 2);
    for (u32 k = 0; k < s_npend; k++) { f->s[f->ns + k] = s_pend[k]; f->s[f->ns + k].v += f->nv; }
    f->nv += nv; f->ni += ni; f->ns += s_npend; s_npend = 0;
}
void sm_clear(int x, int y, int w, int h, int color, int alpha, int depth, const float rgba[4], float z) {
    if (!g_smooth) return; Cmd* c = cmd(C_CLEAR); if (!c) return;
    int a[8] = {x, y, w, h, color, alpha, depth, 0}; memcpy(c->a, a, sizeof a); memcpy(c->f, rgba, 16); c->f[4] = z;
}
void sm_copy(int x, int y, int w, int h, int half, int mode, int id) {
    if (!g_smooth) return; Cmd* c = cmd(C_COPY); if (!c) return;
    int a[8] = {x, y, w, h, half, mode, id, 0}; memcpy(c->a, a, sizeof a);
}
void sm_blit(int id, int x, int y, int w, int h) {
    if (!g_smooth) return; Cmd* c = cmd(C_BLIT); if (!c) return;
    int a[8] = {id, x, y, w, h, 0, 0, 0}; memcpy(c->a, a, sizeof a);
}
void sm_outside(const OutConst* c) { if (!g_smooth) return; Frame* f = rec(); if (cmd(C_OUTSIDE)) { f->out = *c; f->has_out = 1; } }
void sm_room(const RoomConst* c) { if (!g_smooth) return; Frame* f = rec(); if (cmd(C_ROOM)) { f->room = *c; f->has_room = 1; } }
void sm_frame(int id) {                                      // the picture went to display buffer id: the list is complete
    if (!g_smooth) return; Frame* f = rec(); f->id = id; f->seq = s_seq++; s_rec = NULL;
}

// ---- pairing --------------------------------------------------------------------------------------------------------
// How far a vertex moved, compared with its distance from the eye. Not divided by depth alone: walls often reach past
// the camera, and all drawing passes over one wall must come to the same answer or they no longer cover each other.
static float moved(const GxVertex* a, const GxVertex* b) {
    float m = 0, far_ = 1e-3f;
    for (int k = 0; k < 4; k++) if (k != 2) {
        float d = fabsf(a->pos[k] - b->pos[k]), x = fabsf(a->pos[k]), y = fabsf(b->pos[k]);
        if (d > m) m = d; if (x > far_) far_ = x; if (y > far_) far_ = y;
    }
    return m / far_;
}
#define FAR_3D 0.5f
#define FAR_2D 0.15f
static int is_flat(const GxVertex* v) { return v->pos[3] == 1.0f; }
static int close_enough(const GxVertex* a, const GxVertex* b, u32 n) {
    float lim = is_flat(b) ? FAR_2D : FAR_3D; if (is_flat(a) != is_flat(b)) return 0;
    return moved(a, b) < lim && moved(a + n / 2, b + n / 2) < lim && moved(a + n - 1, b + n - 1) < lim;
}
// Pieces of a character can trade places in memory from one frame to the next. Two different ones differ in both their shape and their texture coordinates.
static int same_piece(const GxVertex* a, const GxVertex* b, u32 n) {
    float e = 0, l = 1e-6f, te = 0, tl = 1e-6f; if (is_flat(b)) return 1;
    for (u32 q = 1; q < n; q++) for (int j = 0; j < 2; j++) { float x = a[q].tex[0][j] - a[q - 1].tex[0][j], y = b[q].tex[0][j] - b[q - 1].tex[0][j]; te += fabsf(x - y); tl += fabsf(y); }
    if (te < 0.1f * tl) return 1;
    for (u32 q = 1; q < n; q++) for (int j = 0; j < 2; j++) {
        float x = a[q].pos[j] - a[q - 1].pos[j], y = b[q].pos[j] - b[q - 1].pos[j]; e += fabsf(x - y); l += fabsf(y);
    }
    return e < 0.2f * l;
}
static u64 by_look(const Frame* f, const Seg* s) {           // its texture coordinates, which stay the same when it moves
    u64 h = 0xCBF29CE484222325ull; const GxVertex* v = f->v + s->v; if (is_flat(v)) return 0;
    for (u32 q = 0; q < s->n; q++) { u64 x; memcpy(&x, v[q].tex[0], 8); h = (h ^ x) * 0x100000001B3ull; h ^= h >> 29; } return h | 1;
}
typedef struct { u64 key; u32 seg; } Ent;
static u32 s_pairing;                                       // the earlier one of the two frames being paired
// Sorts by key, 11 bits at a time; pieces with the same key stay in the order they were drawn in
static Ent* sort_keys(Ent* a, Ent* tmp, u32 n) {
    static u32 cnt[6][2048]; memset(cnt, 0, sizeof cnt);
    for (u32 k = 0; k < n; k++) for (int d = 0; d < 6; d++) cnt[d][a[k].key >> (d * 11) & 2047]++;
    for (int d = 0; d < 6; d++) {
        if (!n || cnt[d][a[0].key >> (d * 11) & 2047] == n) continue; u32 at = 0; for (int q = 0; q < 2048; q++) { u32 c = cnt[d][q]; cnt[d][q] = at; at += c; }
        for (u32 k = 0; k < n; k++) tmp[cnt[d][a[k].key >> (d * 11) & 2047]++] = a[k]; Ent* t = a; a = tmp; tmp = t;
    }
    return a;
}
static u8 s_want[8192];                                     // after the first pass: only what may be a match for a piece still alone
#define WANT(key) s_want[((key) * 0x9E3779B97F4A7C15ull) >> 51]
static u64 key_of(const Seg* s, int pass) { return pass ? s->list : s->key; }
static Ent* index_of(const Frame* f, Ent** buf, u32* cap, int pass, u32* n) {     // pass 0: by memory, 1: by display list alone, 2: by look
    if (f->ns > *cap) { Ent* n = realloc(*buf, f->ns * 4 * sizeof(Ent)); if (!n) return NULL; *buf = n; *cap = f->ns * 2; }
    u32 m = 0; for (u32 k = 0; k < f->ns; k++) {
        const Seg* s = &f->s[k]; u64 key = key_of(s, pass == 1); if (pass && !WANT(pass == 1 ? key ^ (u64)s->n << 40 : s->n)) continue;
        if (pass == 2) key = s->prev < 0 || f->paired_with != s_pairing ? by_look(f, s) : 0;
        if (key) (*buf)[m++] = (Ent){key ^ (u64)s->n << 40, k};
    }
    *n = m; return sort_keys(*buf, *buf + *cap, m);
}
static void pair(Frame* p, Frame* c) {
    static Ent* ba, * bb; static u32 ca, cb; if (c->paired_with == p->seq) return;
    c->paired_with = s_pairing = p->seq; c->still = 1; for (u32 k = 0; k < c->ns; k++) c->s[k].prev = -1, c->s[k].missed = 0;
    if (p->bad || c->bad) return;
    // Characters are often moved in two buffers in turn, so what the addresses did not pair is tried by display list alone
    u32 solid = 0, far_ = 0, hit = 0;
    for (int pass = 0; pass < 3; pass++) {
    if (pass) {
        int any = 0; memset(s_want, 0, sizeof s_want);
        for (u32 k = 0; k < c->ns; k++) { const Seg* s = &c->s[k]; if (s->prev >= 0 || (pass == 2 && is_flat(c->v + s->v))) continue; any = 1; WANT(pass == 1 ? s->list ^ (u64)s->n << 40 : s->n) = 1; }
        if (!any) break;
    }
    u32 i = 0, j = 0, na, nb; Ent* A = index_of(p, &ba, &ca, pass, &na), * B = index_of(c, &bb, &cb, pass, &nb); if (!A || !B) return;
    while (i < na && j < nb) {
        if (A[i].key < B[j].key) { i++; continue; } if (A[i].key > B[j].key) { j++; continue; }
        u32 i2 = i, j2 = j; while (i2 < na && A[i2].key == A[i].key) i2++; while (j2 < nb && B[j2].key == B[j].key) j2++;
        for (u32 k = j; k < j2; k++) {
            Seg* s = &c->s[B[k].seg]; if (s->prev >= 0) continue; const GxVertex* v = c->v + s->v; int best = -1;
            if (i2 - i == j2 - j) {                          // as many as before: same order
                const Seg* q = &p->s[A[i + k - j].seg]; if (q->n == s->n && close_enough(p->v + q->v, v, s->n) && same_piece(p->v + q->v, v, s->n)) best = (int)q->v;
            }
            if (best < 0 && i2 - i > 1) {                    // otherwise the nearest one
                float bd = 0.1f; u32 lo = i, hi = i2; if (hi - lo > 64) { lo = i + (k - j) > i + 32 ? i + (k - j) - 32 : i; if (lo + 64 < hi) hi = lo + 64; }
                for (u32 m = lo; m < hi; m++) { const Seg* q = &p->s[A[m].seg]; if (q->n != s->n) continue; float d = moved(p->v + q->v, v); if (d < bd && close_enough(p->v + q->v, v, s->n) && same_piece(p->v + q->v, v, s->n)) { bd = d; best = (int)q->v; } }
            }
            if (!is_flat(v)) { if (!pass) { solid++; if (best < 0) far_++; } else if (best >= 0 && s->missed && far_) far_--; if (!pass) s->missed = best < 0; }
            if (best >= 0) { s->prev = best; hit++; }
        }
        i = i2; j = j2;
    }
    }
    // Most of the scene jumped: the camera cut to another view, and nothing should slide from one to the other
    int cut = solid > 8 && far_ * 2 > solid; s_st_seg += c->ns; s_st_hit += hit; s_st_frames++; s_st_cuts += cut;
    c->still = cut || !hit;
}

// ---- drawing ----------------------------------------------------------------------------------------------------------
static void blend(const GxVertex* a, const GxVertex* b, u32 n, float t, GxVertex* o) {
    for (u32 k = 0; k < n; k++) {
        o[k] = b[k];
        for (int j = 0; j < 4; j++) o[k].pos[j] = a[k].pos[j] + (b[k].pos[j] - a[k].pos[j]) * t;
        for (int j = 0; j < 2; j++) o[k].clip[j] = a[k].clip[j] + (b[k].clip[j] - a[k].clip[j]) * t;
        if (memcmp(a[k].tex, b[k].tex, sizeof a->tex)) for (int m = 0; m < 8; m++) {
            const float* x = a[k].tex[m], * y = b[k].tex[m]; if (!memcmp(x, y, 12)) continue;
            if (fabsf(y[0] - x[0]) > 0.5f * fabsf(y[2]) || fabsf(y[1] - x[1]) > 0.5f * fabsf(y[2])) continue;   // wrapped around
            for (int j = 0; j < 3; j++) o[k].tex[m][j] = x[j] + (y[j] - x[j]) * t;
        }
        for (int m = 0; m < 2; m++) if (a[k].col[m] != b[k].col[m]) {
            u32 r = 0; for (int s = 0; s < 32; s += 8) { float x = (float)(a[k].col[m] >> s & 255), y = (float)(b[k].col[m] >> s & 255); r |= (u32)(x + (y - x) * t + 0.5f) << s; }
            o[k].col[m] = r;
        }
    }
}
static int mapped(int id) { for (int k = 0; k < s_nmap; k++) if (s_map[k].id == id && s_map[k].pass == s_pass) return s_map[k].sid; return id; }
static int copy_again(const Cmd* c) {
    int k = 0; while (k < s_nmap && s_map[k].id != c->a[6]) k++;
    if (k == s_nmap) { if (s_nmap == 64) return 0; s_map[s_nmap++].sid = -1; s_map[k].id = c->a[6]; }
    int old = s_map[k].sid, id = r_efb_copy(c->a[0], c->a[1], c->a[2], c->a[3], c->a[4], c->a[5], old);
    if (old > 0 && old != id) r_tex_free(old);
    s_map[k].sid = id; s_map[k].pass = s_pass; return id;
}
static int render(const Frame* p, const Frame* f, float t) {
    static GxVertex* tmp; static u32 cap; int out = -1; s_pass++;
    r_second(1);
    for (u32 k = 0; k < f->nc; k++) {
        const Cmd* c = &f->c[k];
        switch (c->op) {
        case C_DRAW: {
            const GxVertex* v = f->v + c->v; u32 m = 0; while (m < c->ns && f->s[c->s + m].prev < 0) m++;
            if (m < c->ns && GROW(tmp, 0, cap, c->nv)) {
                u32 done = 0;                      // what is not blended is copied
                for (; m < c->ns; m++) {
                    const Seg* s = &f->s[c->s + m]; if (s->prev < 0) continue; u32 at = s->v - c->v;
                    if (at > done) memcpy(tmp + done, v + done, (at - done) * sizeof *v);
                    blend(p->v + s->prev, f->v + s->v, s->n, t, tmp + at); if (at + s->n > done) done = at + s->n;
                }
                if (c->nv > done) memcpy(tmp + done, v + done, (c->nv - done) * sizeof *v);
                v = tmp;
            }
            GxPixelConst pc = c->pc; for (int i = 0; i < 8; i++) if (pc.tex[i][0] > 0) pc.tex[i][0] = mapped(pc.tex[i][0]);
            r_draw(v, c->nv, f->i + c->i, c->ni, &c->st, &pc); break; }
        case C_CLEAR: r_clear(c->a[0], c->a[1], c->a[2], c->a[3], c->a[4], c->a[5], c->a[6], c->f, c->f[4]); break;
        case C_OUTSIDE: {                          // it stands still, so blending how it is turned is the same as blending each corner
            OutConst o = f->out; if (p->has_out) for (int i = 0; i < 36; i++) o.m[0][i] = p->out.m[0][i] + (o.m[0][i] - p->out.m[0][i]) * t;
            r_outside(&o); break; }
        case C_ROOM: { RoomConst r = f->room; if (p->has_room) for (int i = 0; i < 12; i++) r.a[i] = p->room.a[i] + (r.a[i] - p->room.a[i]) * t; r_room(&r); break; }
        case C_COPY: out = copy_again(c); break;
        case C_BLIT: r_blit(mapped(c->a[0]), c->a[1], c->a[2], c->a[3], c->a[4]); break;
        }
    }
    r_second(0); return out;
}

static Frame* find(u32 seq) { for (int k = 0; k < NFRAME; k++) if (seq && s_f[k].seq == seq) return &s_f[k]; return NULL; }
static u32 s_age, s_hold, s_dur = 1;
// Which frame display buffer id holds now. Called once per field, before sm_between.
void sm_show(int id) {
    if (!g_smooth) return;
    Frame* f = NULL; for (int k = 0; k < NFRAME; k++) if (s_f[k].seq && s_f[k].id == id && (!f || s_f[k].seq > f->seq)) f = &s_f[k];
    if (!f) s_min = s_seq + 1;                               // a movie: textures of frames up to now need not be kept
    if (!f || f->seq < s_min) { s_shown = s_before = 0; g_smooth_keep = s_min; return; }
    g_smooth_keep = f->seq;
    if (f->seq != s_shown) { s_before = s_shown; s_shown = f->seq; s_dur = s_hold < 1 ? 1 : s_hold > 3 ? 3 : s_hold; s_age = s_hold = 0; } else s_age++;
    s_hold++;
}
// The picture for the moment p (0 to 1) of this field, or -1 when that is simply the game's own
int sm_between(float p) {
    if (!g_smooth) return -1;
    float t = ((float)s_age + p) / (float)s_dur; if (t > 0.995f) return -1;
    Frame* c = find(s_shown), * b = find(s_before); if (!c || !b) return -1;
    pair(b, c); if (c->still) return -1;
    return render(b, c, t);
}
void sm_reset(void) { s_npend = 0; if (s_rec) s_rec->bad = 1; s_min = s_seq + 1; s_shown = s_before = 0; g_smooth_keep = s_min; }      // nothing drawn before can be used
void sm_stats(void) { if (s_st_frames) rt_log("smooth: %llu frames blended, %.1f%% of the geometry paired, %llu camera cuts", s_st_frames, 100.0 * s_st_hit / (s_st_seg ? s_st_seg : 1), s_st_cuts); }
