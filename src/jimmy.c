// Characters: mouths that follow the voice, and the newer Jimmy, which draws the model from Attack of the Twonkies in place of the one in Boy Genius.
// The game skins each character on the CPU just before drawing it. A table entry in one of its
// classes is pointed at the host, so every time a skin is prepared we learn which character it is, where its vertices
// go and where its bones are. When the game then draws from those vertices, the newer model is posed with the same
// bones and drawn instead. The two skeletons differ in proportions and rest pose, so only rotations are taken over;
// lengths come from the newer model. Model and texture are read from
// the player's own copy of that disc.
#include "gx_internal.h"
#include "game.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define NB 63
#define HOOK_PC 0x00F00000u                 // an address no code lives at
#define SLOT 0x80278BA4u                    // the mesh class's "how many normals" entry, asked for by the skinning code
#define SLOT_FN 0x8017F770u
#define JIMMY 0x981C1D3Fu                   // name of the skin, P_JIMMY
typedef struct { float p[3], n[3], uv[2]; u8 b[4]; float w[4]; } MV;
static MV* s_mv; static u16* s_mi; static u32 s_nmv, s_nmi; static int s_tex = -1, s_on;
static float s_bp0[NB][3];                  // rest position of each bone
static int s_par[NB], s_order[NB];           // bones with every parent before its children
// Which of the game's bones turns each bone, and the pair of bones whose direction it has to match at rest
typedef struct { u32 id; s8 from, to; u32 gto; } Map;
#define FL 0xB09BE82Fu
#define FR 0xD49971CCu
#define PEL 0x81ABB368u
#define HEAD 0x91661B28u
#define LID 1.1f                          // how far a lid turns to shut
static const Map MAP[NB] = {
    {PEL}, {PEL}, {PEL}, {PEL}, {0xBE34132C}, {0x0C107107}, {0x59A7FB72}, {0xC66D7FC7, 7, 8, 0x533E84DE}, {0x533E84DE, 8, 10, 0x43A84389}, {0x533E84DE, 8, 10, 0x43A84389}, {0x43A84389, 10, 14, FL},
    {FL, 10, 14, FL}, {FL, 10, 14, FL}, {FL, 10, 14, FL}, {FL, 10, 14, FL}, {FL, 10, 14, FL}, {FL, 10, 14, FL}, {FL, 10, 14, FL}, {FL, 10, 14, FL}, {FL, 10, 14, FL}, {0xC75E9E27, 10, 14, FL}, {0xC75E9E27, 10, 14, FL}, {0xC75E9E27, 10, 14, FL},
    {0x3096D86B}, {0xFF0ACE9C, 24, 25, 0x64DF634D}, {0x64DF634D, 25, 27, 0x7A742062}, {0x64DF634D, 25, 27, 0x7A742062}, {0x7A742062, 27, 32, FR},
    {0x7A742062, 27, 32, FR}, {FR, 27, 32, FR}, {FR, 27, 32, FR}, {FR, 27, 32, FR}, {FR, 27, 32, FR}, {FR, 27, 32, FR}, {FR, 27, 32, FR}, {FR, 27, 32, FR}, {FR, 27, 32, FR}, {FR, 27, 32, FR}, {0xF0BF79B4, 27, 32, FR}, {0xF0BF79B4, 27, 32, FR}, {0xF0BF79B4, 27, 32, FR},
    {0x16843BE7}, {HEAD}, {HEAD}, {HEAD}, {HEAD}, {HEAD}, {HEAD}, {HEAD}, {0x2B11526E}, {0x5B7BA6E1}, {0x9E216B17}, {0xB8BD4469}, {0x8F5CA3FA},
    {PEL}, {0xFC162461, 55, 56, 0xCEB24207}, {0xCEB24207, 56, 57, 0xA98EBAAC}, {0xA98EBAAC}, {0x33DEDAA8}, {0x23C60D82, 59, 60, 0xF76E21EC}, {0xF76E21EC, 60, 61, 0x9052D947}, {0x9052D947}, {0x0A02B943},
};

// ---- small matrix helpers (row vectors, like the game) ------------------------------------------------------------
typedef struct { float r[3][3], t[3]; } M;
static float g32(u32 a) { u32 v = read_be32(ram_ptr(a & 0x3FFFFFF)); float f; memcpy(&f, &v, 4); return f; }
static u32 u32at(u32 a) { a &= 0x3FFFFFF; return ram_ok(a, 4) ? read_be32(ram_ptr(a)) : 0; }
static int load_m(u32 a, M* m) {
    if (!a || !ram_ok(a & 0x3FFFFFF, 64)) return 0;
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) m->r[i][j] = g32(a + i * 16 + j * 4);
    for (int j = 0; j < 3; j++) m->t[j] = g32(a + 48 + j * 4); return 1;
}
static void mulv(const float* v, const float r[3][3], float* o) { float x[3]; for (int j = 0; j < 3; j++) x[j] = v[0] * r[0][j] + v[1] * r[1][j] + v[2] * r[2][j]; memcpy(o, x, 12); }
static void mul3(const float a[3][3], const float b[3][3], float o[3][3]) { float x[3][3]; for (int i = 0; i < 3; i++) mulv(a[i], b, x[i]); memcpy(o, x, 36); }
static int inv3(const float a[3][3], float o[3][3]) {
    float c[3][3]; for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) { int p = (i + 1) % 3, q = (i + 2) % 3, r = (j + 1) % 3, s = (j + 2) % 3; c[j][i] = a[p][r] * a[q][s] - a[p][s] * a[q][r]; }
    float d = a[0][0] * c[0][0] + a[0][1] * c[1][0] + a[0][2] * c[2][0]; if (fabsf(d) < 1e-9f) return 0;
    for (int i = 0; i < 9; i++) o[0][i] = c[0][i] / d; return 1;
}
static void between(const float* a, const float* b, float o[3][3]) {        // the shortest turn from a to b
    float la = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]), lb = sqrtf(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]);
    memset(o, 0, 36); o[0][0] = o[1][1] = o[2][2] = 1; if (la < 1e-6f || lb < 1e-6f) return;
    float x[3], y[3]; for (int i = 0; i < 3; i++) { x[i] = a[i] / la; y[i] = b[i] / lb; }
    float c = x[0] * y[0] + x[1] * y[1] + x[2] * y[2]; if (c < -0.999f) return;
    float v[3] = {x[1] * y[2] - x[2] * y[1], x[2] * y[0] - x[0] * y[2], x[0] * y[1] - x[1] * y[0]}, k = 1 / (1 + c);
    float K[3][3] = {{0, v[2], -v[1]}, {-v[2], 0, v[0]}, {v[1], -v[0], 0}}, K2[3][3]; mul3(K, K, K2);
    for (int i = 0; i < 9; i++) o[0][i] += K[0][i] + K2[0][i] * k;
}

// ---- what the game is about to draw --------------------------------------------------------------------------------
typedef struct { u32 buf; int mesh; u32 seen, fmt[4], first[4]; float r[NB][3][3], t[NB][3]; } Skin;     // each bone: v' = (v - rest) r + t
static Skin s_skin[64]; static int s_nskin; static u32 s_stamp; static u64 s_posed, s_drawn; static u32 s_hide = 0x3;

static u32 handle(u32 h) {          // the game's object handles: 24-bit index, 8-bit generation
    u32 e = u32at(u32at(0x80199FE8u + 280) + 8) + (u32)((s32)(h << 8) >> 8) * 16;
    return (u32at(e + 12) >> 24) == h >> 24 ? u32at(e) : 0;
}
typedef struct { u32 id; M bind, cur; } GB;
static const GB* find(const GB* g, int n, u32 id) { for (int i = 0; i < n; i++) if (g[i].id == id) return &g[i]; return NULL; }
static void turn_x(float a, float m[3][3]) { float c = cosf(a), z = sinf(a), r[3][3] = {{1, 0, 0}, {0, c, z}, {0, -z, c}}; mul3(r, m, m); }     // nod: chin and lids go down
static float blink(void) {                  // 0 open, 1 shut; every two and a half to five seconds
    static u32 next, seed = 1; u32 f = g_vi_fields; if (f > next + 12 || next > f + 400) { seed = seed * 1103515245u + 12345u; next = f + 150 + (seed >> 16) % 150; }
    if (f < next) return 0; f -= next; return f < 3 ? 0.6f : f < 8 ? 1.0f : 0.4f;
}
static int pose(Skin* s, u32 data, u32 skel) {
    GB g[80]; int n = 0; u32 slots = u32at(skel), live = u32at(data + 40), rest = u32at(skel + 8);
    for (u32 i = 0; i < slots && i < 512 && n < 80; i++) {      // a sparse table: 161 places for 69 bones
        u32 a = handle(u32at(live + i * 4)), b = handle(u32at(rest + i * 4)); if (!a || !b) continue;
        g[n].id = u32at(b); if (load_m(u32at(b + 292), &g[n].bind) && load_m(u32at(a + 292), &g[n].cur)) n++;
    }
    float d[NB][3][3];
    for (int b = 0; b < NB; b++) {
        const Map* m = &MAP[b]; const GB* q = find(g, n, m->id); if (!q) return 0;
        float inv[3][3]; if (!inv3(q->bind.r, inv)) return 0; mul3(inv, q->cur.r, d[b]);
        if (m->gto) {
            const GB* z = find(g, n, m->gto); const GB* y = m->gto == FL ? find(g, n, 0x43A84389) : m->gto == FR ? find(g, n, 0x7A742062) : q; if (!z || !y) return 0;
            float u[3], v[3], a[3][3]; for (int i = 0; i < 3; i++) { u[i] = s_bp0[m->to][i] - s_bp0[m->from][i]; v[i] = z->bind.t[i] - y->bind.t[i]; }
            between(u, v, a); mul3(a, d[b], d[b]);
        }
        // His lips lie closer together than the original's, so the jaw turns twice as far
        if (b == 51) { float h[3][3], q[3][3]; if (inv3(d[42], h)) { mul3(d[b], h, q); turn_x(atan2f(q[1][2], q[1][1]), d[b]); } }
        if (b == 47 || b == 48) turn_x(blink() * LID, d[b]);
        memcpy(s->r[b], d[b], 36);
    }
    const GB* pel = find(g, n, PEL); float k = s_bp0[55][1] / 0.27f;      // hips: same height above the ground, scaled to the legs
    for (int j = 0; j < NB; j++) {
        int b = s_order[j]; if (b < 3) for (int i = 0; i < 3; i++) s->t[b][i] = s_bp0[b][i] + (pel->cur.t[i] - pel->bind.t[i]) * k;
        else { float o[3]; for (int i = 0; i < 3; i++) o[i] = s_bp0[b][i] - s_bp0[s_par[b]][i]; mulv(o, s->r[s_par[b]], o); for (int i = 0; i < 3; i++) s->t[b][i] = s->t[s_par[b]][i] + o[i]; }
    }
    s_posed++; return 1;
}

// ---- talking mouths -----------------------------------------------------------------------------------------------
// While a character's own line plays, the jaw follows the sound. The game's bones are turned just before it skins the
// character and put back afterwards. All speaking characters share the names of their face bones.
#define JAW 0x9E216B17u
#define LIP 0x69919E27u
static const struct { char who[4]; u32 skin; } VOICE[] = {
    {"JIM", JIMMY}, {"CRL", 0xD1D0B4CD}, {"CIN", 0x4C30016E}, {"CIN", 0xC240C774}, {"SHN", 0x0849D1DE}, {"ZAC", 0xF16DB8B8}, {"NIK", 0x39D5ECD1}, {"NIS", 0xBC09920C},
    {"ROS", 0x8AED4712}, {"HUM", 0x591471B4}, {"GRC", 0x640C81B5}, {"SAM", 0xE2AAF4A2}, {"REG", 0x60D771A6}, {"OOB", 0xE5AE685E}, {"GOB", 0x5C32AEDE}, {"MRW", 0x0FD7D76F},
    {"MSW", 0xDFCCECEF}, {"MSV", 0x333646D3}, {"YOK", 0xBEBB1F91}, {"YOK", 0xBB50511C}, {"YOK", 0x3F357371}, {"YOK", 0x810572D9}, {"YOK", 0x8D7C3B38}, {"YOK", 0x403D64DF}, {"YOK", 0x35B41EC1}, {"YOK", 0x6A5CF2C7}};
static struct { u32 at; u8 was[64], set[64]; } s_undo[100]; static int s_nundo, s_quiet; static float s_jim[3]; static u64 s_talk; static float s_wide;
static struct { u32 who; float d; u32 field; } s_near;     // of several alike, the one nearest to Jimmy talks
static void mouth_back(void) {              // unless the game has moved the bone since
    while (s_nundo) { s_nundo--; u8* p = ram_ptr(s_undo[s_nundo].at); if (!memcmp(p, s_undo[s_nundo].set, 64)) memcpy(p, s_undo[s_nundo].was, 64); }
}
static void store_m(u32 a, const M* m) {
    a &= 0x3FFFFFF; u8* p = ram_ptr(a); s_undo[s_nundo].at = a; memcpy(s_undo[s_nundo].was, p, 64);
    for (int i = 0; i < 4; i++) for (int j = 0; j < 3; j++) { u32 v; float f = i < 3 ? m->r[i][j] : m->t[j]; memcpy(&v, &f, 4); write_be32(p + i * 16 + j * 4, v); }
    memcpy(s_undo[s_nundo++].set, p, 64);
}
// Every character the game skins moves its bones by motion.c
static void smooth(u32 data, u32 skel) {
    static float m[96][12]; static u32 at[96]; int n = 0; u32 slots = u32at(skel), live = u32at(data + 40); if (!g_motion) return;
    for (u32 i = 0; i < slots && i < 512 && n < 96; i++) { u32 a = handle(u32at(live + i * 4)); if (a && load_m(a = u32at(a + 292), (M*)m[n])) at[n++] = a; }
    motion_smooth(data, g_vi_fields, m, n, 3); for (int i = 0; i < n; i++) store_m(at[i], (M*)m[i]);
}
static void mouth(u32 name, u32 data, u32 skel) {
    float open; const char* who = speech_now(&open); int ok = 0; if (!who && name != JIMMY) return;
    for (int i = 0; who && i < (int)(sizeof VOICE / sizeof *VOICE); i++) ok |= VOICE[i].skin == name && !memcmp(VOICE[i].who, who, 3); if (!ok && name != JIMMY) return;
    M jw, jb, hw, hb, lw, lb; u32 ja = 0, la = 0, ha = 0, slots = u32at(skel), live = u32at(data + 40), rest = u32at(skel + 8);
    for (u32 i = 0; i < slots && i < 512; i++) {
        u32 b = handle(u32at(rest + i * 4)), id = u32at(b), a; if (!b || (id != JAW && id != LIP && id != HEAD) || !(a = handle(u32at(live + i * 4)))) continue; a = u32at(a + 292); b = u32at(b + 292);
        if (id == JAW && load_m(a, &jw) && load_m(b, &jb)) ja = a; if (id == LIP && load_m(a, &lw) && load_m(b, &lb)) la = a; if (id == HEAD && load_m(a, &hw) && load_m(b, &hb)) ha = a;
    }
    if (ha && name == JIMMY) memcpy(s_jim, hw.t, 12); if (!ok || !ja || !la || !ha) return;
    float d = 0; for (int i = 0; i < 3; i++) d += (hw.t[i] - s_jim[i]) * (hw.t[i] - s_jim[i]);
    if (s_near.who != data && d >= s_near.d && g_vi_fields - s_near.field < 10) return; s_near.who = data; s_near.d = d; s_near.field = g_vi_fields;
    float hd[3][3], q[3][3], a[3][3]; if (!inv3(hb.r, a)) return; mul3(a, hw.r, hd); if (!inv3(jb.r, a)) return; mul3(a, jw.r, q); if (!inv3(hd, a)) return; mul3(q, a, q);       // q: the jaw's turn within the head
    float side = lb.t[2] < jb.t[2] ? -1.0f : 1.0f, now = atan2f(q[1][2], q[1][1]), t = side * open * 0.30f - now, c = cosf(t), s = sinf(t), rx[3][3] = {{1, 0, 0}, {0, c, s}, {0, -s, c}}, r[3][3];
    mul3(a, rx, r); mul3(r, hd, r); mul3(jw.r, r, jw.r); mul3(lw.r, r, lw.r);
    float o[3]; for (int i = 0; i < 3; i++) o[i] = lw.t[i] - jw.t[i]; mulv(o, r, o); for (int i = 0; i < 3; i++) lw.t[i] = jw.t[i] + o[i];
    store_m(ja, &jw); store_m(la, &lw); s_talk++; if (open > s_wide) s_wide = open;
}

u32 jimmy_hook(CPUState* c) {               // called for every skinned mesh; returns the function the game meant to call
    if (c->lr != 0x8022FD38u) return SLOT_FN;
    gx_sync();                              // what is changed here may still be waiting to be drawn
    u32 skel = u32at(u32at(0x80199FE8u + 324) + 184) + u32at(c->gpr[23] + 60) * 20; mouth_back(); smooth(c->gpr[23], skel); if (!s_quiet) mouth(u32at(c->gpr[22]), c->gpr[23], skel); if (!s_on) return SLOT_FN;
    // r22 = skin, r23 = the character on screen, r24 = mesh, r27 = where the vertices go (used again by the next mesh)
    u32 buf = c->gpr[27] & 0x3FFFFFF, mesh = c->gpr[24]; Skin* s = NULL; int jimmy = u32at(c->gpr[22]) == JIMMY;
    for (int i = 0; i < s_nskin && !s; i++) if (s_skin[i].buf == buf) s = &s_skin[i];
    if (!s) { if (!jimmy) return SLOT_FN; if (s_nskin < 64) s = &s_skin[s_nskin++]; else { s = &s_skin[0]; for (int i = 1; i < 64; i++) if (s_skin[i].seen < s->seen) s = &s_skin[i]; } }
    s->buf = buf; s->mesh = -1; memset(s->fmt, 0, sizeof s->fmt); s->seen = ++s_stamp;
    if (jimmy && mesh < 32 && s_hide >> mesh & 1 && (mesh || pose(s, c->gpr[23], skel))) s->mesh = (int)mesh;
    return SLOT_FN;
}
int jimmy_pc(u32 pc) { return pc == HOOK_PC; }
void jimmy_field(void) {                    // the table is loaded with the program; the game restarts it on a reset
#ifdef GAME_TOTEMTECH
    mouth_back(); if (u32at(SLOT) == SLOT_FN) { u32 v = _byteswap_ulong(HOOK_PC); memcpy(ram_ptr(SLOT & 0x3FFFFFF), &v, 4); }
#endif
}
// Is this vertex buffer one of Jimmy's? 0 = no, 1 = leave the mesh out, 2 = leave it out and draw the newer model.
// His mesh is some 280 display lists; the newer model takes the place of the first in each pass (picture, shadow),
// and a pass is told by its vertex format.
int jimmy_mesh(u32 buf, u32 list, u32 fmt, int* which) {
    if (!s_on) return 0; Skin* s = NULL; for (int i = 0; i < s_nskin; i++) if (s_skin[i].buf == buf && s_skin[i].mesh >= 0) { s = &s_skin[i]; *which = i; } if (!s) return 0;
    if (s->mesh) return 1; for (int i = 0; i < 4; i++) { if (!s->fmt[i]) { s->fmt[i] = fmt; s->first[i] = list; } if (s->fmt[i] == fmt) return s->first[i] == list ? 2 : 1; } return 1;
}
int jimmy_texture(void) { return s_tex; }
u32 jimmy_indices(const u16** i) { *i = s_mi; return s_nmi; }
u32 jimmy_vertices(int which, float (*pos)[3], float (*nrm)[3], float (*uv)[2]) {
    const Skin* s = &s_skin[which]; s_drawn++;
    for (u32 k = 0; k < s_nmv; k++) {
        const MV* m = &s_mv[k]; float p[3] = {0}, n[3] = {0};
        for (int j = 0; j < 4 && m->w[j] > 0; j++) {
            int b = m->b[j]; float o[3] = {m->p[0] - s_bp0[b][0], m->p[1] - s_bp0[b][1], m->p[2] - s_bp0[b][2]}, q[3];
            mulv(o, s->r[b], o); mulv(m->n, s->r[b], q);
            for (int i = 0; i < 3; i++) { p[i] += m->w[j] * (o[i] + s->t[b][i]); n[i] += m->w[j] * q[i]; }
        }
        memcpy(pos[k], p, 12); memcpy(nrm[k], n, 12); memcpy(uv[k], m->uv, 8);
    }
    return s_nmv;
}
void jimmy_stats(void) { if (s_talk) rt_log("mouths: moved %llu times, widest %.0f%%", s_talk, s_wide * 100); if (s_on) rt_log("jimmy: newer model posed %llu times, drawn %llu times", s_posed, s_drawn); }

// ---- the model files: RenderWare, GameCube flavour -----------------------------------------------------------------
static u32 le32(const u8* p) { u32 v; memcpy(&v, p, 4); return v; }
static float bef(const u8* p) { u32 v = read_be32(p); float f; memcpy(&f, &v, 4); return f; }
static float lef(const u8* p) { float f; memcpy(&f, p, 4); return f; }
typedef struct { u32 tris, verts; const u8 *nat, *skin; u32 nnat, nskin; } Geo;
static Geo s_geo[16]; static int s_ngeo; static struct { float r[12]; int par; } s_fr[80]; static u32 s_nfr; static int s_hid[80]; static int s_nhid;
static void walk(const u8* b, u32 o, u32 e, Geo* g) {
    while (o + 12 <= e) {
        u32 t = le32(b + o), s = le32(b + o + 4), q = o + 12; if (s > e - q) return;
        if (t == 0xE && s >= 16) {
            u32 n = le32(b + q + 12), p = q + 16; if (n > 80 || p + n * 56 > q + s) return; s_nfr = n;
            for (u32 i = 0; i < n; i++, p += 56) { for (int k = 0; k < 12; k++) s_fr[i].r[k] = lef(b + p + k * 4); s_fr[i].par = (int)le32(b + p + 48); }
            walk(b, p, q + s, NULL);
        } else if (t == 0xF && s_ngeo < 16 && s >= 28) { Geo* n = &s_geo[s_ngeo++]; n->tris = le32(b + q + 16); n->verts = le32(b + q + 20); walk(b, q, q + s, n); }
        else if (t == 0x510 && g) { g->nat = b + q; g->nnat = s; }
        else if (t == 0x116 && g) { g->skin = b + q; g->nskin = s; }
        else if (t == 0x11E && s_nhid < 80) s_hid[s_nhid++] = (int)le32(b + q + 4);
        else if (t == 3 || t == 0x10 || t == 0x1A) walk(b, q, q + s, g);
        o = q + s;
    }
}
static int add_geo(const Geo* g) {
    if (!g->nat || !g->skin || g->nnat < 48 || g->nskin < 24) return 0;
    const u8* n = g->nat + 12; u32 left = g->nnat - 12, na = read_be32(n + 20), p = 24; struct { u32 off; int id, st, ty; } A[8]; if (na > 8 || 24 + na * 8 + 8 > left) return 0;
    int step = 0; for (u32 i = 0; i < na; i++, p += 8) { A[i].off = read_be32(n + p); A[i].id = n[p + 4]; A[i].st = n[p + 5]; A[i].ty = n[p + 6]; step += A[i].ty == 2 ? 1 : 2; }
    u32 lo = read_be32(n + p), end = lo + read_be32(n + p + 4); const u8* D = n + p + 8; left -= p + 8; if (end > left || end < lo) return 0;
    int mx = 0; for (int k = 1; k >= 0; k--) {       // with or without a matrix index in front of every vertex
        u32 r = lo, t = 0; int ok = 1; while (r < end) { if (!D[r]) { r++; continue; } int op = D[r] & 0xF8; if ((op != 0x98 && op != 0x90) || r + 3 > end) { ok = 0; break; } u32 c = read_be16(D + r + 1); t += op == 0x98 ? c - 2 : c / 3; r += 3 + c * (step + k); }
        if (ok && r <= end && t >= g->tris) { mx = k; break; } if (!k) return 0;
    }
    const u8* S = g->skin + 12; u32 sl = g->nskin - 12; int nu = S[5], nw = S[6]; const u8* B = S + 8 + nu; const u8* W = B + g->verts * nw;
    if (S[4] != NB || nw < 1 || nw > 4 || (nw > 1 && 8 + nu + g->verts * nw * 2 > sl)) return 0;
    u32 base = s_nmv, q = lo;
    while (q < end) {
        int op = D[q] & 0xF8; if (!D[q]) { q++; continue; } u32 c = read_be16(D + q + 1); q += 3; if (c > 4096) return 0; static u16 ix[4096];
        for (u32 i = 0; i < c; i++) {
            q += mx; MV v = {0}; u32 pi = 0;
            for (u32 a = 0; a < na; a++) {
                u32 k = A[a].ty == 2 ? D[q] : read_be16(D + q); q += A[a].ty == 2 ? 1 : 2; const u8* f = D + A[a].off + k * A[a].st; if (f + A[a].st > D + left) return 0;
                if (A[a].id == 9) { pi = k; for (int j = 0; j < 3; j++) v.p[j] = bef(f + j * 4); } else if (A[a].id == 10) for (int j = 0; j < 3; j++) v.n[j] = bef(f + j * 4); else if (A[a].id == 13) for (int j = 0; j < 2; j++) v.uv[j] = bef(f + j * 4);
            }
            if (pi >= g->verts) return 0;
            if (nw == 1) { v.b[0] = S[8]; v.w[0] = 1; }
            else { float sum = 0; int m = 0; for (int j = 0; j < nw; j++) { float w = W[pi * nw + j]; if (w > 0) { v.b[m] = B[pi * nw + j]; v.w[m++] = w; sum += w; } } if (!m) return 0; for (int j = 0; j < m; j++) { v.w[j] /= sum; if (v.b[j] >= NB) return 0; } }
            u32 k = base; while (k < s_nmv && memcmp(&s_mv[k], &v, sizeof v)) k++;
            if (k == s_nmv) { if (s_nmv == 8192) return 0; s_mv[s_nmv++] = v; } ix[i] = (u16)k;
        }
        for (u32 i = 0; i + 2 < c; i += op == 0x98 ? 1 : 3) { if (s_nmi + 3 > 60000) return 0; int f = op == 0x98 && i & 1; s_mi[s_nmi++] = ix[i + f]; s_mi[s_nmi++] = ix[i + !f]; s_mi[s_nmi++] = ix[i + 2]; }
    }
    return 1;
}
// One file out of an archive of Attack of the Twonkies: a list of (name, position, size) after a 24-byte header
u8* tw_file(FILE* h, const char* name, u32* size) {
    u8 hd[24]; if (fseek(h, 0, SEEK_SET) || fread(hd, 1, 24, h) != 24) return NULL;
    u32 nl = read_be32(hd + 8), no = read_be32(hd + 16), n = read_be32(hd + 20); if (!n || n > 65536 || !nl || nl > 1 << 24) return NULL;
    u8* d = malloc(n * 12); char* nm = calloc(nl + 1, 1); u8* out = NULL;
    if (d && nm && fread(d, 12, n, h) == n && !fseek(h, no, SEEK_SET) && fread(nm, 1, nl, h) == nl) for (u32 i = 0; i < n && !out; i++) {
        u32 s = read_be32(d + i * 12), o = read_be32(d + i * 12 + 4), l = read_be32(d + i * 12 + 8); if (s >= nl || strcmp(nm + s, name) || !l || l > 1 << 24) continue;
        if ((out = malloc(l)) && (fseek(h, o, SEEK_SET) || fread(out, 1, l, h) != l)) { free(out); out = NULL; } *size = l;
    }
    free(d); free(nm); return out;
}
// Its textures. kind: 0 solid, 1 with holes, 2 see-through; the start of the name says so, tex, tx1 or tx8
int tw_texture(const u8* t, u32 n, const char* name) {
    int kind = tw_kind(name); if (n < 128 || memcmp(t, "DDS ", 4)) return -1; u32 h = le32(t + 12), w = le32(t + 16), bits = memcmp(t + 84, "DXT1", 4) ? le32(t + 88) : 4; if (!w || !h || w > 2048 || h > 2048 || w & 3 || h & 3) return -1;
    if ((bits != 4 && bits != 8 && bits != 32) || 128 + (u64)w * h * bits / 8 + (bits == 8 ? 512 : 0) > n) return -1;
    u32* lv[12]; int nl = 0; lv[0] = malloc(w * h * 4); if (!lv[0]) return -1; const u8* s = t + 128;
    if (bits == 32) memcpy(lv[0], s, w * h * 4); if (bits == 32) for (u32 i = 0; i < w * h; i++) { lv[0][i] = lv[0][i] >> 8 | lv[0][i] << 24; }
    if (bits == 8) for (u32 i = 0; i < w * h; i++) {             // the palette comes last
        u32 v = read_be16(t + n - 512 + s[i] * 2), r, g, b, a = 255; if (!kind) { r = (v >> 11) * 255 / 31; g = (v >> 5 & 63) * 255 / 63; b = (v & 31) * 255 / 31; }
        else if (v & 0x8000) { r = (v >> 10 & 31) * 255 / 31; g = (v >> 5 & 31) * 255 / 31; b = (v & 31) * 255 / 31; } else { a = (v >> 12 & 7) * 255 / 7; r = (v >> 8 & 15) * 17; g = (v >> 4 & 15) * 17; b = (v & 15) * 17; }
        lv[0][i] = r | g << 8 | b << 16 | a << 24;
    }
    if (bits == 4) for (u32 y = 0; y < h; y += 4) for (u32 x = 0; x < w; x += 4, s += 8) {
        u32 a = s[0] | s[1] << 8, b = s[2] | s[3] << 8, bits = le32(s + 4), c[4][3];
        for (int i = 0; i < 3; i++) { static const int sh[3] = {11, 5, 0}, mk[3] = {31, 63, 31}; c[0][i] = (a >> sh[i] & mk[i]) * 255 / mk[i]; c[1][i] = (b >> sh[i] & mk[i]) * 255 / mk[i]; if (a > b) { c[2][i] = (2 * c[0][i] + c[1][i]) / 3; c[3][i] = (c[0][i] + 2 * c[1][i]) / 3; } else { c[2][i] = (c[0][i] + c[1][i]) / 2; c[3][i] = kind == 1 ? c[2][i] : 0; } }
        for (int k = 0; k < 16; k++) { u32 e = bits >> k * 2 & 3, * q = c[e]; lv[0][(y + k / 4) * w + x + k % 4] = q[0] | q[1] << 8 | q[2] << 16 | (kind && e == 3 && a <= b ? 0 : 0xFF000000u); }
    }
    int W = w, H = h; for (nl = 1; nl < 12 && (W > 1 || H > 1); nl++) {
        int w2 = W > 1 ? W / 2 : 1, h2 = H > 1 ? H / 2 : 1; lv[nl] = malloc(w2 * h2 * 4);
        for (int y = 0; y < h2; y++) for (int x = 0; x < w2; x++) { u32 o = 0; for (int ch = 0; ch < 32; ch += 8) { u32 q = 0; for (int k = 0; k < 4; k++) { int X = x * 2 + (k & 1), Y = y * 2 + (k >> 1); if (X >= W) X = W - 1; if (Y >= H) Y = H - 1; q += lv[nl - 1][Y * W + X] >> ch & 255; } o |= (q + 2) / 4 << ch; } lv[nl][y * w2 + x] = o; }
        W = w2; H = h2;
    }
    int id = r_tex_create(w, h, nl, (const u32* const*)lv); for (int i = 0; i < nl; i++) free(lv[i]); return id;
}
void jimmy_init(void) {
    s_quiet = getenv("JN_NOMOUTH") != NULL;
    const char* pak = getenv("JN_JIMMY"); if (!pak || !*pak || getenv("JN_JIMMYOFF")) return; u32 n = 0, tn = 0; u8 *b = NULL, *t = NULL; FILE* h = fopen(pak, "rb");
    if (h) { b = tw_file(h, "chr_0000_jimmy_bindpose.rws", &n); t = tw_file(h, "tex_0000_jimmy", &tn); fclose(h); }
    if (getenv("JN_JIMMYHIDE")) s_hide = strtoul(getenv("JN_JIMMYHIDE"), NULL, 0);
    s_mv = calloc(8192, sizeof *s_mv); s_mi = malloc(60000 * 2); int ok = b && t && s_mv && s_mi;
    if (ok) {
        walk(b, 0, n, NULL); ok = s_ngeo > 0 && s_nhid == NB && s_nfr == NB + 1; float w[80][12];
        for (u32 i = 0; ok && i < s_nfr; i++) {
            int p = s_fr[i].par; if (p >= (int)i) { ok = 0; break; } const float* a = s_fr[i].r; if (p < 0) { memcpy(w[i], a, 48); continue; }
            for (int r = 0; r < 4; r++) for (int c = 0; c < 3; c++) w[i][r * 3 + c] = a[r * 3] * w[p][c] + a[r * 3 + 1] * w[p][3 + c] + a[r * 3 + 2] * w[p][6 + c] + (r == 3 ? w[p][9 + c] : 0);
        }
        for (int i = 0; ok && i < NB; i++) { if (s_hid[i] < 0 || s_hid[i] >= NB) ok = 0; else { int b = s_order[i] = s_hid[i], p = s_fr[i + 1].par; memcpy(s_bp0[b], &w[i + 1][9], 12); s_par[b] = p > 0 ? s_hid[p - 1] : 0; } }
        for (int i = 0; ok && i < s_ngeo; i++) ok = add_geo(&s_geo[i]);
    }
    if (ok) ok = (s_tex = tw_texture(t, tn, "tex")) >= 0; if (ok) r_tex_set_sharp(s_tex);
    free(b); free(t); s_on = ok; rt_log(ok ? "jimmy: newer model loaded, %u vertices, %u triangles" : "jimmy: the newer model could not be loaded from the given file (%u, %u)", s_nmv, s_nmi / 3);
}
