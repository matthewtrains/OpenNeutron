// The neighborhood outside the windows of Jimmy's house. Boy Genius shows painted boards and a painted box of sky there;
// Attack of the Twonkies has the whole street as a place. Its ground, houses, trees and sky are read from the player's own copy
// of that disc, lined up with the house, and drawn where the game draws its box of sky. Everything here stands still, so
// it is handed to the graphics card once and only the camera changes.
#include "gx_internal.h"
#include "game.h"
#include <windows.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

int g_outside = 1;                          // the switch in the menu: 0 the painted pictures, 1 the neighborhood enhanced, 2 as it was
static int s_loaded, s_house, s_zone; static u64 s_n, s_off;
#ifdef GAME_CAMERA
static OutVertex* s_v; static u32* s_i[OUT_PARTS]; static u32 s_nv, s_cv, s_ni[OUT_PARTS], s_ci[OUT_PARTS];

// Where Jimmy's house stands in the street, and how it fits around the rooms: the street was made for characters half as tall
#define SCALE 1.95f
static const float FROM[3] = {-15.05f, 20.8f, 12.3f}, TO[3] = {0, 0, 8.3f};
// Left out: the house itself as seen from the street. Its middle, the wing at the back, the porch and the garage; the patio behind the kitchen stays
static const float HOUSE[4][4] = {{-21.2f, -9.6f, 2.7f, 12.36f}, {-21.2f, -14.65f, -0.9f, 2.8f}, {-16.9f, -13.4f, 12.3f, 14.4f}, {-9.7f, -5.9f, 5.8f, 10.9f}};     // x from, to, z from, to

static u32 le32(const u8* p) { u32 v; memcpy(&v, p, 4); return v; }
static float bef(const u8* p) { u32 v = read_be32(p); float f; memcpy(&f, &v, 4); return f; }
static float lef(const u8* p) { float f; memcpy(&f, p, 4); return f; }

// ---- textures, by name ----
static struct { char name[33]; int id, fine; } s_tx[512]; static int s_ntx; static FILE* s_pak;
static const char* s_fine; static int s_nfine;       // where the sharper textures of that game are
u32* dds_pixels(const u8* d, u32 size, u32* w, u32* h); int tex_from_folder(const char* dir, const u32* px, int w, int h);
static int texture(const char* name) {      // place in s_tx
    for (int i = 0; i < s_ntx; i++) if (!strcmp(s_tx[i].name, name)) return i;
    if (s_ntx == 512) return 0; int i = s_ntx++; u32 n = 0; snprintf(s_tx[i].name, 33, "%s", name); s_tx[i].id = 0; if (!*name) return i;
    u8* b = tw_file(s_pak, name, &n); if (b) { int id = tw_texture(b, n, name); if (id > 0) s_tx[i].id = id; if (s_fine) { u32 w, h, *px = dds_pixels(b, n, &w, &h); if (px) { s_tx[i].fine = tex_from_folder(s_fine, px, w, h); if (s_tx[i].fine) s_nfine++; free(px); } } free(b); } if (!s_tx[i].fine) s_tx[i].fine = s_tx[i].id; return i;
}

// What a surface is, for the enhanced look (outside_shader.h)
enum { ROAD = 3, PATH, KERB, SKIRT, SIDE16, SIDE8, PANES, TINY, DOOR, GARAGE, GRASS, TREE, BUSH, HEDGE, FENCE, SIGN, WOODS, BLOB, STEP, BARK, BRICK, TILES, TILES2, SHINGLE, STONES, GRAVEL, PLANK };
static u32 what(const char* n) {
    static const struct { const char* n; int k; } L[] = {{"tx8_0302_road", ROAD}, {"tile_footpath", PATH}, {"tile_kerb", KERB}, {"house_woodpanels2", SIDE8}, {"house_woodpanels", SIDE16}, {"window_tile", PANES}, {"window_tiny", TINY},
        {"jhouse_frontdoor", DOOR}, {"garagedoor", GARAGE}, {"tile_grass", GRASS}, {"_0402_leaves", TREE}, {"0302_rails2", HEDGE}, {"0302_rails", FENCE}, {"0302_fence", FENCE}, {"street_signs", SIGN}, {"edge_trees", WOODS}, {"trees_faceme", WOODS}, {"blobshadow", BLOB}, {"tree_wood", BARK}, {"tree2_bark", BARK}, {"tile_chimney", BRICK}, {"tile_shingles", SHINGLE}, {"clubhouse_path", STONES}, {"0302_dirt", GRAVEL}, {"chouse_wall", PLANK}};
    if (strstr(n, "kerbed")) return STEP; for (int i = 0; i < (int)(sizeof L / sizeof *L); i++) if (strstr(n, L[i].n)) return L[i].k; return 0;
}

// ---- models: RenderWare, GameCube flavour ----
typedef struct { char tex[33]; u32 col; } Mat;
typedef struct { const u8* nat; u32 n; Mat* mat; int nmat; u32 use[64][2]; int nuse; } Geo;
typedef struct { Geo g[512]; int ng, nfr; float fr[64][12]; int cur; } Clump;
static int room(void** p, u32* cap, u32 need, size_t sz) { if (need <= *cap) return 1; u32 c = *cap ? *cap * 2 : 65536; while (c < need) c *= 2; void* n = realloc(*p, c * sz); if (!n) return 0; *p = n; *cap = c; return 1; }

static void add(const Geo* g, const float* m, int sky) {
    if (!g->nat || g->n < 36) return; const u8* n = g->nat; u32 left = g->n, na = read_be32(n + 20), p = 24; struct { u32 off; int id, st, ty; } A[8];
    int nl = g->nuse ? g->nuse : 1; if (na > 8 || 24 + na * 8 + (u32)nl * 8 > left) return;
    for (u32 i = 0; i < na; i++, p += 8) { A[i].off = read_be32(n + p); A[i].id = n[p + 4]; A[i].st = n[p + 5]; A[i].ty = n[p + 6]; }
    const u8* L = n + p; p += nl * 8; const u8* D = n + p; left -= p;
    for (int l = 0; l < nl; l++) {
        u32 q = read_be32(L + l * 8), end = q + read_be32(L + l * 8 + 4); if (end > left || end < q) return; u32 mi = g->nuse ? g->use[l][1] : 0; if ((int)mi >= g->nmat) continue;
        int t = texture(g->mat[mi].tex), kind = tw_kind(s_tx[t].name); kind = !sky ? OUT_SOLID + kind : kind ? OUT_CLOUDS : OUT_SKY; u32 mc = g->mat[mi].col;
        if ((mc & 0xFFFFFF) == 0xE6E6E6 && strstr(s_tx[t].name, "leaves")) kind = OUT_SOLID;       // a tree is a solid ball inside a shell with holes
        int far18 = s_zone == 18 && strstr(s_tx[t].name, "_trees") != NULL;       // that part's painted woods run through the back yards; the yards have their own
        int stays = sky || strstr(s_tx[t].name, "_0402_") || strstr(s_tx[t].name, "kerb");     // trees, bushes and steps, even against the wall
        while (q < end) {
            int op = D[q] & 0xF8; if (!D[q]) { q++; continue; } if ((op != 0x98 && op != 0x90) || q + 3 > end) return;
            u32 c = read_be16(D + q + 1), base = s_nv; q += 3; if (!room((void**)&s_v, &s_cv, s_nv + c, sizeof *s_v) || !room((void**)&s_i[kind], &s_ci[kind], s_ni[kind] + c * 3, 4)) return;
            for (u32 i = 0; i < c; i++) {
                OutVertex v = {{0}, {0}, 0xFFFFFFFF, (u32)s_tx[t].id | (sky ? kind + 1u : what(s_tx[t].name)) << 24, {0}, (u32)s_tx[t].fine}; float r[3] = {0};
                for (u32 a = 0; a < na; a++) {
                    if (q + 2 > left) return; u32 k = A[a].ty == 2 ? D[q] : read_be16(D + q); q += A[a].ty == 2 ? 1 : 2; const u8* f = D + A[a].off + k * A[a].st; if (f + A[a].st > D + left) return;
                    if (A[a].id == 9 && A[a].st == 12) for (int j = 0; j < 3; j++) r[j] = bef(f + j * 4); else if (A[a].id == 13 && A[a].st == 8) for (int j = 0; j < 2; j++) v.uv[j] = bef(f + j * 4); else if (A[a].id == 11 && A[a].st == 4) v.col = le32(f);
                }
                for (int j = 0; j < 3; j++) v.p[j] = r[0] * m[j] + r[1] * m[3 + j] + r[2] * m[6 + j] + m[9 + j];
                u32 o = 0; for (int s = 0; s < 32; s += 8) o |= ((v.col >> s & 255) * (mc >> s & 255) + 127) / 255 << s; v.col = o; if (v.tex >> 24 == GRAVEL && kind == OUT_SOLID) v.col |= 0xFF000000; s_v[s_nv++] = v;
            }
            for (u32 i = 0; i + 2 < c; i += op == 0x98 ? 1 : 3) {
                int f = op == 0x98 && i & 1, out = 0; u32 a[3] = {base + i + f, base + i + !f, base + i + 2}; float x[3];
                for (int j = 0; j < 3; j++) x[j] = (s_v[a[0]].p[j] + s_v[a[1]].p[j] + s_v[a[2]].p[j]) / 3;
                if (far18 && x[0] > -45 && x[0] < 4 && x[2] > -13) out = 1;
                if (!stays && x[1] > 20.35f) for (int h = 0; h < 4; h++) if (x[0] > HOUSE[h][0] && x[0] < HOUSE[h][1] && x[2] > HOUSE[h][2] && x[2] < HOUSE[h][3]) out = 1;
                if (!out) for (int j = 0; j < 3; j++) s_i[kind][s_ni[kind]++] = a[j];
            }
        }
    }
}
static void walk(const u8* b, u32 o, u32 e, Clump* c, Geo* g, int sky) {
    while (o + 12 <= e) {
        u32 t = le32(b + o), s = le32(b + o + 4), q = o + 12; if (s > e - q) return;
        if (t == 0xE && s >= 16) {
            u32 n = le32(b + q + 12), p = q + 16; if (n > 64 || p + n * 56 > q + s) return; c->nfr = (int)n;
            for (u32 i = 0; i < n; i++, p += 56) {
                float a[12], * w = c->fr[i]; int par = (int)le32(b + p + 48); for (int k = 0; k < 12; k++) a[k] = lef(b + p + k * 4); if (par < 0 || par >= (int)i) { memcpy(w, a, 48); continue; }
                const float* u = c->fr[par]; for (int r = 0; r < 4; r++) for (int k = 0; k < 3; k++) w[r * 3 + k] = a[r * 3] * u[k] + a[r * 3 + 1] * u[3 + k] + a[r * 3 + 2] * u[6 + k] + (r == 3 ? u[9 + k] : 0);
            }
        } else if (t == 0xF && c->ng < 512) { Geo* n = &c->g[c->ng++]; walk(b, q, q + s, c, n, sky); }
        else if (t == 7 && g && s >= 28) { Mat* m = realloc(g->mat, (g->nmat + 1) * sizeof *m); if (!m) return; g->mat = m; m += g->nmat++; memset(m, 0, sizeof *m); m->col = le32(b + q + 16); walk(b, q, q + s, c, g, sky); }
        else if (t == 6 && g && g->nmat) {
            Mat* m = &g->mat[g->nmat - 1]; for (u32 p = q; !m->tex[0] && p + 12 <= q + s;) { u32 T = le32(b + p), S = le32(b + p + 4); if (S > q + s - p - 12) break; if (T == 2) { u32 k = S < 32 ? S : 32; memcpy(m->tex, b + p + 12, k); m->tex[k] = 0; } p += 12 + S; }
        } else if (t == 0x510 && g && s > 12) { g->nat = b + q + 12; g->n = s - 12; }
        else if (t == 0x50E && g && s >= 12) { u32 n = le32(b + q + 4); for (u32 i = 0; i < n && i < 64 && 20 + i * 8 <= s; i++) { memcpy(g->use[i], b + q + 12 + i * 8, 8); g->nuse = (int)i + 1; } }
        else if (t == 0x14 && s >= 28) {     // an atomic: which geometry stands at which frame
            u32 f = le32(b + q + 12), k = le32(b + q + 16); if ((int)f < c->nfr && (int)k < c->ng) add(&c->g[k], c->fr[f], sky);
        } else if (t == 3 || t == 8 || t == 0x1A || t == 0x10) {
            if (t == 0x10) { Clump* n = calloc(1, sizeof *n); if (!n) return; walk(b, q, q + s, n, NULL, sky); for (int i = 0; i < n->ng; i++) free(n->g[i].mat); free(n); }
            else walk(b, q, q + s, c, g, sky);
        }
        o = q + s;
    }
}
// Walls laid with the roof's tiles, as bricks. On some the picture stands on its side
static void bricks(void) {
    u32 id = 0, flat = 0, side = 0; for (int i = 0; i < s_ntx; i++) if (strstr(s_tx[i].name, "tile_shingles")) id = (u32)s_tx[i].id;
    for (int k = OUT_SOLID; id && k <= OUT_SOFT; k++) for (u32 i = 0; i < s_ni[k]; i += 3) {
        u32* t = &s_i[k][i]; if ((s_v[t[0]].tex & 0xFFFFFF) != id) continue; const OutVertex *a = &s_v[t[0]], *b = &s_v[t[1]], *c = &s_v[t[2]]; float p[3], q[3];
        for (int j = 0; j < 3; j++) { p[j] = b->p[j] - a->p[j]; q[j] = c->p[j] - a->p[j]; } float n[3] = {p[1] * q[2] - p[2] * q[1], p[2] * q[0] - p[0] * q[2], p[0] * q[1] - p[1] * q[0]}, l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]); if (l < 1e-6f || fabsf(n[1]) > 0.2f * l) continue;
        float du = b->uv[0] - a->uv[0], dv = b->uv[1] - a->uv[1], eu = c->uv[0] - a->uv[0], ev = c->uv[1] - a->uv[1], d = du * ev - eu * dv; if (fabsf(d) < 1e-6f) continue; int on_side = fabsf(p[1] * ev - q[1] * dv) > fabsf(q[1] * du - p[1] * eu);
        if (!room((void**)&s_v, &s_cv, s_nv + 3, sizeof *s_v)) return; for (int j = 0; j < 3; j++) { s_v[s_nv] = s_v[t[j]]; s_v[s_nv].tex = id | (u32)(on_side ? TILES2 : TILES) << 24; t[j] = s_nv++; } if (on_side) side++; else flat++;
    }
    rt_log("outside: walls laid with tiles: %u, on their side: %u", flat, side);
}
static void lawn(void) {                    // there is no ground under the house
    int t = texture("tex_0302_tile_grass"); if (!room((void**)&s_v, &s_cv, s_nv + 4, sizeof *s_v) || !room((void**)&s_i[OUT_SOLID], &s_ci[OUT_SOLID], s_ni[OUT_SOLID] + 6, 4)) return;
    for (int i = 0; i < 4; i++) { float x = i & 1 ? -5.5f : -21.4f, z = i & 2 ? 12.4f : -1.6f; s_v[s_nv + i] = (OutVertex){{x, 20.25f, z}, {x / 2 + 4.5f, z / 2 - 1.5f}, 0xFFE0E0E0, (u32)s_tx[t].id | GRASS << 24, {0}, (u32)s_tx[t].fine}; }
    static const u8 q[6] = {0, 1, 2, 1, 3, 2}; for (int i = 0; i < 6; i++) s_i[OUT_SOLID][s_ni[OUT_SOLID]++] = s_nv + q[i]; s_nv += 4;
}
// ---- the enhanced look ----
#define HX -15.0f
#define HZ 6.0f
static u32 s_rnd = 2463534242u; static float rnd(void) { s_rnd ^= s_rnd << 13; s_rnd ^= s_rnd >> 17; s_rnd ^= s_rnd << 5; return (s_rnd >> 8) / 16777216.0f; }
static float corner(const u32* t, float n[3]) {     // the direction a triangle faces; returns its area
    const float *a = s_v[t[0]].p, *b = s_v[t[1]].p, *c = s_v[t[2]].p; float u[3], v[3]; for (int j = 0; j < 3; j++) { u[j] = b[j] - a[j]; v[j] = c[j] - a[j]; }
    n[0] = u[1] * v[2] - u[2] * v[1]; n[1] = u[2] * v[0] - u[0] * v[2]; n[2] = u[0] * v[1] - u[1] * v[0]; float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]); for (int j = 0; j < 3; j++) n[j] = l > 0 ? n[j] / l : 0; return l / 2;
}
typedef struct { int k[4]; float n[3]; u32 used, up; float top; } Spot;     // corners at the same place
static Spot* s_spot; static u32 s_mask;
static Spot* spot(const OutVertex* v) {
    int k[4] = {(int)floorf(v->p[0] * 128 + 0.5f), (int)floorf(v->p[1] * 128 + 0.5f), (int)floorf(v->p[2] * 128 + 0.5f), (int)(v->tex >> 24)}; if (k[3] == KERB) k[3] = PATH;
    u32 h = (u32)k[0] * 73856093u ^ (u32)k[1] * 19349663u ^ (u32)k[2] * 83492791u ^ (u32)k[3] * 2654435761u; for (h ^= h >> 15;; h++) { Spot* s = &s_spot[h & s_mask]; if (!s->used) { memcpy(s->k, k, sizeof k); s->used = 1; } if (!memcmp(s->k, k, sizeof k)) return s; }
}
static void normals(void) {
    for (s_mask = 1; s_mask < s_nv * 2; s_mask = s_mask * 2 + 1) {} s_spot = calloc((size_t)s_mask + 1, sizeof *s_spot); if (!s_spot) return; float up = 0, n[3];
    for (int k = OUT_SOLID; k <= OUT_SOFT; k++) for (u32 i = 0; i < s_ni[k]; i += 3) { const u32* t = &s_i[k][i]; float a = corner(t, n); if (s_v[t[0]].tex >> 24 == GRASS) up += n[1] * a; for (int c = 0; c < 3; c++) { Spot* s = spot(&s_v[t[c]]); for (int j = 0; j < 3; j++) s->n[j] += n[j] * a; } }
    for (u32 i = 0; i < s_nv; i++) { Spot* s = spot(&s_v[i]); float l = sqrtf(s->n[0] * s->n[0] + s->n[1] * s->n[1] + s->n[2] * s->n[2]); for (int j = 0; j < 3; j++) s_v[i].n[j] = l > 1e-9f ? s->n[j] / l * (up < 0 ? -1 : 1) : j == 1; }
}
// A crown of leaves that ends lower than a door is a bush, the others are trees
static u32 root(u32 s) { while (s_spot[s].up != s) s = s_spot[s].up = s_spot[s_spot[s].up].up; return s; }
static void bushes(void) {
    if (!s_spot) return; for (u32 i = 0; i <= s_mask; i++) { s_spot[i].up = i; s_spot[i].top = -1e9f; }
    for (int pass = 0; pass < 2; pass++) for (int k = OUT_SOLID; k <= OUT_HOLES; k++) for (u32 i = 0; i < s_ni[k]; i += 3) {
        const u32* t = &s_i[k][i]; if (s_v[t[0]].tex >> 24 != TREE) continue; u32 a = root((u32)(spot(&s_v[t[0]]) - s_spot)); for (int c = 0; c < 3; c++) { u32 b = root((u32)(spot(&s_v[t[c]]) - s_spot)); if (!pass) { s_spot[b].up = a; } else if (s_v[t[c]].p[1] > s_spot[b].top) s_spot[b].top = s_v[t[c]].p[1]; }
    }
    u8* low = calloc(s_nv, 1); if (!low) return; for (u32 i = 0; i < s_nv; i++) if (s_v[i].tex >> 24 == TREE) { float y = s_spot[root((u32)(spot(&s_v[i]) - s_spot))].top; low[i] = y > 0 && y < 23.1f; }
    for (u32 i = 0; i < s_nv; i++) if (low[i]) s_v[i].tex += (u32)(BUSH - TREE) << 24; free(low);
}
// Trunks and crowns are cut into small triangles: that rounds their corners, and gives bark real ridges and grooves
static float cell(int x, int y, int z) { u32 h = (u32)x * 73856093u ^ (u32)y * 19349663u ^ (u32)z * 83492791u; h ^= h >> 13; h *= 0x5BD1E995u; h ^= h >> 15; return (h & 0xFFFF) / 65535.0f; }
static float noise(float x, float y, float z) {
    float fx = floorf(x), fy = floorf(y), fz = floorf(z), u = x - fx, v = y - fy, w = z - fz, o = 0; int X = (int)fx, Y = (int)fy, Z = (int)fz; u = u * u * (3 - 2 * u); v = v * v * (3 - 2 * v); w = w * w * (3 - 2 * w);
    for (int k = 0; k < 8; k++) o += cell(X + (k & 1), Y + (k >> 1 & 1), Z + (k >> 2)) * (k & 1 ? u : 1 - u) * (k & 2 ? v : 1 - v) * (k & 4 ? w : 1 - w); return o;
}
static float bark(const float p[3]) {       // 0 the bottom of a groove, 1 the top of a ridge
    float a = noise(p[0] * 3, p[1] * 2, p[2] * 3) * 0.9f, r = fabsf(noise(p[0] * 7.5f + a, p[1] * 1.5f + a * 2, p[2] * 7.5f + a) - 0.5f) * 2, q = fabsf(noise(p[0] * 15 + 7, p[1] * 3.4f + a * 3, p[2] * 15) - 0.5f) * 2;
    r = r > 0.44f ? 1 : r / 0.44f; q = q > 0.3f ? 1 : q / 0.3f; r = r * (2 - r); return r * 0.72f + r * q * 0.28f;
}
typedef struct { const u32* t; u32 kind; int out; } Fine;
static float fine_length(const float m[3], u32 kind) { float r = hypotf(m[0] - HX, m[2] - HZ); return kind != BARK ? (r < 40 ? 0.35f : r < 75 ? 0.8f : 1e9f) : r < 17 ? 0.030f : r < 30 ? 0.07f : r < 75 ? 0.3f : 1e9f; }
static u32 fine_corner(const Fine* f, const float b[3]) {
    if (!room((void**)&s_v, &s_cv, s_nv + 1, sizeof *s_v)) return f->t[0]; OutVertex o = s_v[f->t[0]]; float P[3] = {0}, n[3] = {0}, q[3] = {0}, col[4] = {0}; o.uv[0] = o.uv[1] = 0;
    for (int i = 0; i < 3; i++) { const OutVertex* v = &s_v[f->t[i]]; for (int j = 0; j < 3; j++) { P[j] += b[i] * v->p[j]; n[j] += b[i] * v->n[j]; } o.uv[0] += b[i] * v->uv[0]; o.uv[1] += b[i] * v->uv[1]; for (int j = 0; j < 4; j++) col[j] += b[i] * (v->col >> j * 8 & 255); }
    for (int i = 0; i < 3; i++) { const OutVertex* v = &s_v[f->t[i]]; float d = 0; for (int j = 0; j < 3; j++) d += (P[j] - v->p[j]) * v->n[j]; for (int j = 0; j < 3; j++) q[j] += b[i] * (P[j] - d * v->n[j]); }
    float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]); if (l < 1e-6f) l = 1; for (int j = 0; j < 3; j++) { n[j] /= l; P[j] += (q[j] - P[j]) * 0.7f; }
    if (f->kind == BARK) {
        const float deep = 0.038f, e = 0.012f; float a[3] = {n[2], 0, -n[0]}, k = hypotf(a[0], a[2]); if (k < 0.05f) { a[0] = 1; a[2] = 0; k = 1; } a[0] /= k; a[2] /= k; float c[3] = {n[1] * a[2], n[2] * a[0] - n[0] * a[2], -n[1] * a[0]}, h = bark(P), s[2], x[3];
        for (int j = 0; j < 3; j++) x[j] = P[j] + a[j] * e; s[0] = (bark(x) - h) * deep / e; for (int j = 0; j < 3; j++) x[j] = P[j] + c[j] * e; s[1] = (bark(x) - h) * deep / e;
        for (int j = 0; j < 3; j++) { P[j] += n[j] * deep * (h - 0.75f); n[j] -= a[j] * s[0] + c[j] * s[1]; } l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]); for (int j = 0; j < 3; j++) n[j] /= l; col[3] = h * 255;
    }
    memcpy(o.p, P, 12); memcpy(o.n, n, 12); o.col = 0; for (int j = 0; j < 4; j++) o.col |= (u32)(col[j] + 0.5f) << j * 8; s_v[s_nv] = o; return s_nv++;
}
static void fine_cut(const Fine* f, const float b[3][3], const u32 at[3], int depth) {
    float p[3][3] = {{0}}, mid[3][3]; int cut = 0, n = 0; for (int i = 0; i < 3; i++) for (int k = 0; k < 3; k++) for (int j = 0; j < 3; j++) p[i][j] += b[i][k] * s_v[f->t[k]].p[j];
    for (int i = 0; i < 3 && depth < 9; i++) { const int k = (i + 1) % 3; float m[3], l = 0; for (int j = 0; j < 3; j++) { m[j] = (p[i][j] + p[k][j]) / 2; l += (p[i][j] - p[k][j]) * (p[i][j] - p[k][j]); mid[i][j] = (b[i][j] + b[k][j]) / 2; } if (sqrtf(l) > fine_length(m, f->kind)) { cut |= 1 << i; n++; } }
    if (!n) { if (room((void**)&s_i[f->out], &s_ci[f->out], s_ni[f->out] + 3, 4)) for (int i = 0; i < 3; i++) s_i[f->out][s_ni[f->out]++] = at[i]; return; }
    u32 m[3] = {0}; for (int i = 0; i < 3; i++) if (cut >> i & 1) m[i] = fine_corner(f, mid[i]);
    const float* B[6] = {b[0], b[1], b[2], mid[0], mid[1], mid[2]}; const u32 A[6] = {at[0], at[1], at[2], m[0], m[1], m[2]}; int T[4][3], nt = 0;      // corners, then the middles of 0-1, 1-2, 2-0
#define T_(a, b, c) (T[nt][0] = a, T[nt][1] = b, T[nt][2] = c, nt++)
    if (n == 3) { T_(0, 3, 5); T_(3, 1, 4); T_(5, 4, 2); T_(3, 4, 5); }
    else if (n == 1) { int i = cut == 1 ? 0 : cut == 2 ? 1 : 2; T_(i, 3 + i, (i + 2) % 3); T_(3 + i, (i + 1) % 3, (i + 2) % 3); }
    else { int i = cut == 6 ? 0 : cut == 5 ? 1 : 2, a = (i + 1) % 3, c = (i + 2) % 3; T_(i, a, 3 + a); T_(i, 3 + a, 3 + c); T_(3 + a, c, 3 + c); }     // i: the edge that stays whole
#undef T_
    for (int k = 0; k < nt; k++) { float q[3][3]; u32 w[3]; for (int j = 0; j < 3; j++) { memcpy(q[j], B[T[k][j]], 12); w[j] = A[T[k][j]]; } fine_cut(f, q, w, depth + 1); }
}
static void trees(void) {
    static const float whole[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (int k = OUT_SOLID; k <= OUT_HOLES; k++) {
        u32 *was = s_i[k], n = s_ni[k]; s_i[k] = NULL; s_ni[k] = s_ci[k] = 0;
        for (u32 i = 0; i < n; i += 3) {
            u32 w = s_v[was[i]].tex >> 24, at[3]; if (!room((void**)&s_i[k], &s_ci[k], s_ni[k] + 3, 4)) break; if (w != BARK && w != TREE && w != BUSH) { for (int c = 0; c < 3; c++) s_i[k][s_ni[k]++] = was[i + c]; continue; }
            Fine f = {&was[i], w, k}; for (int c = 0; c < 3; c++) at[c] = fine_corner(&f, whole[c]); fine_cut(&f, whole, at, 0);
        }
        free(was);
    }
}
// Sidewalks stand a little above the grass: their outer edges get a side. Fences are drawn several times, side by side
static int is_path(const u32* t, float n[3]) { u32 k = s_v[t[0]].tex >> 24; if (k != PATH && k != KERB) return 0; corner(t, n); float y = s_v[t[0]].p[1]; return fabsf(n[1]) > 0.94f && y < 20.6f && y > 19; }
static void edges(void) {
    if (!s_spot) return; u32 n0 = s_ni[OUT_SOLID], cap = 1; while (cap < n0 * 2) cap *= 2; typedef struct { const Spot *a, *b; u32 i, j, n; } Edge; Edge* E = calloc(cap, sizeof *E); if (!E) return; float n[3];
    for (int k = OUT_SOLID; k <= OUT_SOFT; k++) for (u32 i = 0; i < s_ni[k]; i += 3) {
        const u32* t = &s_i[k][i]; u32 w = s_v[t[0]].tex >> 24; if (w == FENCE && room((void**)&s_i[OUT_FENCES], &s_ci[OUT_FENCES], s_ni[OUT_FENCES] + 3, 4)) for (int c = 0; c < 3; c++) s_i[OUT_FENCES][s_ni[OUT_FENCES]++] = t[c];
        if (!is_path(t, n)) { if ((w == PATH || w == KERB) && room((void**)&s_v, &s_cv, s_nv + 3, sizeof *s_v)) for (int c = 0; c < 3; c++) { OutVertex v = s_v[t[c]]; v.tex = (v.tex & 0xFFFFFF) | STEP << 24; s_v[s_nv] = v; s_i[k][i + c] = s_nv++; } continue; }       // steps and the like stay where they are
        for (int c = 0; c < 3; c++) { u32 a = t[c], b = t[(c + 1) % 3]; const Spot *p = spot(&s_v[a]), *q = spot(&s_v[b]); if (p == q) continue; if (p > q) { const Spot* x = p; p = q; q = x; }
            u64 h = ((u64)(p - s_spot) << 24 ^ (u64)(q - s_spot)) * 0x9E3779B97F4A7C15ull; for (h >>= 30;; h++) { Edge* e = &E[h & (cap - 1)]; if (!e->n) { e->a = p; e->b = q; e->i = a; e->j = b; } if (e->a == p && e->b == q) { e->n++; break; } } }
    }
    for (u32 i = 0; i < cap; i++) if (E[i].n == 1) {
        if (!room((void**)&s_v, &s_cv, s_nv + 4, sizeof *s_v) || !room((void**)&s_i[OUT_EDGES], &s_ci[OUT_EDGES], s_ni[OUT_EDGES] + 6, 4)) break;
        for (int c = 0; c < 4; c++) { OutVertex v = s_v[c & 1 ? E[i].j : E[i].i]; v.tex = (v.tex & 0xFFFFFF) | SKIRT << 24; v.uv[1] = c < 2; if (c > 1) v.p[1] -= 0.03f; s_v[s_nv + c] = v; }
        static const u8 q[6] = {0, 1, 2, 1, 3, 2}; for (int c = 0; c < 6; c++) s_i[OUT_EDGES][s_ni[OUT_EDGES]++] = s_nv + q[c]; s_nv += 4;
    }
    free(E);
}
// The surfaces that the card cuts finer and raises (rise_hs, rise_ds): pieces of at most a metre, whose corners know how far the outer edges are
typedef struct { float p[3], uv[2], c[4], e[3]; } Rc;
static void raised_cut(const Rc r[3], const OutVertex* as, int depth) {
    float far_ = hypotf(r[0].p[0] - HX, r[0].p[2] - HZ) * 0.05f, top = far_ > 0.9f ? far_ : 0.9f, best = 0; int k = 0; for (int i = 0; i < 3; i++) { const float *a = r[i].p, *b = r[(i + 1) % 3].p; float l = (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]); if (l > best) { best = l; k = i; } }
    if (best > top * top && depth < 16) { Rc m, x[3]; const Rc *a = &r[k], *b = &r[(k + 1) % 3], *c = &r[(k + 2) % 3]; for (int j = 0; j < (int)(sizeof m / 4); j++) ((float*)&m)[j] = (((const float*)a)[j] + ((const float*)b)[j]) / 2; x[0] = *a; x[1] = m; x[2] = *c; raised_cut(x, as, depth + 1); x[0] = m; x[1] = *b; raised_cut(x, as, depth + 1); return; }
    if (!room((void**)&s_v, &s_cv, s_nv + 3, sizeof *s_v) || !room((void**)&s_i[OUT_RISE], &s_ci[OUT_RISE], s_ni[OUT_RISE] + 3, 4)) return;
    for (int i = 0; i < 3; i++) { OutVertex v = *as; memcpy(v.p, r[i].p, 12); memcpy(v.uv, r[i].uv, 8); memcpy(v.n, r[i].e, 12); v.col = 0; for (int j = 0; j < 4; j++) v.col |= (u32)(r[i].c[j] + 0.5f) << j * 8; s_v[s_nv] = v; s_i[OUT_RISE][s_ni[OUT_RISE]++] = s_nv++; }
}
static int raises(const u32* t) { u32 k = s_v[t[0]].tex >> 24; float n[3]; return k == SIDE16 || k == SIDE8 || (k >= BRICK && k <= PLANK) || (k == PATH && is_path(t, n)); }
static void raised(void) {
    if (!s_spot) return; float n[3], up = 0; u32 cap = 1, all = 0; for (int k = OUT_SOLID; k <= OUT_SOFT; k++) for (u32 i = 0; i < s_ni[k]; i += 3) { const u32* t = &s_i[k][i]; if (s_v[t[0]].tex >> 24 == GRASS) { float a = corner(t, n); up += n[1] * a; } else if (raises(t)) all++; }
    typedef struct { const Spot *a, *b; float n[3]; int inner; } Edge; while (cap < all * 6 + 1) cap *= 2; Edge* E = calloc(cap, sizeof *E); if (!E) return;
    for (int pass = 0; pass < 2; pass++) for (int k = OUT_SOLID; k <= OUT_SOFT; k++) for (u32 i = 0; i < s_ni[k]; i += 3) {
        const u32* t = &s_i[k][i]; if (!raises(t) || corner(t, n) < 1e-5f || hypotf(s_v[t[0]].p[0] - HX, s_v[t[0]].p[2] - HZ) > 70) continue; int open[3] = {0};
        for (int c = 0; c < 3; c++) {
            const Spot *p = spot(&s_v[t[c]]), *q = spot(&s_v[t[(c + 1) % 3]]); if (p > q) { const Spot* x = p; p = q; q = x; } u64 h = ((u64)(p - s_spot) << 24 ^ (u64)(q - s_spot)) * 0x9E3779B97F4A7C15ull; Edge* e;
            for (h >>= 30;; h++) { e = &E[h & (cap - 1)]; if (!e->a) { e->a = p; e->b = q; memcpy(e->n, n, 12); e->inner = -1; } if (e->a == p && e->b == q) break; }
            if (!pass) { if (e->inner < 0) e->inner = 0; else if (e->n[0] * n[0] + e->n[1] * n[1] + e->n[2] * n[2] > 0.97f) e->inner = 1; } open[c] = e->inner != 1;
        }
        if (!pass) continue; const OutVertex as = s_v[t[0]]; Rc r[3]; for (int c = 0; c < 3; c++) {
            const OutVertex *v = &s_v[t[c]], *a = &s_v[t[(c + 1) % 3]], *b = &s_v[t[(c + 2) % 3]]; memcpy(r[c].p, v->p, 12); memcpy(r[c].uv, v->uv, 8); for (int j = 0; j < 4; j++) r[c].c[j] = (float)(v->col >> j * 8 & 255);
            float l = sqrtf((a->p[0] - b->p[0]) * (a->p[0] - b->p[0]) + (a->p[1] - b->p[1]) * (a->p[1] - b->p[1]) + (a->p[2] - b->p[2]) * (a->p[2] - b->p[2])), q[3], high = l > 1e-6f ? corner(t, q) * 2 / l : 0; for (int j = 0; j < 3; j++) r[j].e[(c + 1) % 3] = open[(c + 1) % 3] ? (j == c ? high : 0) : 9; }
        if (up < 0) { Rc x = r[1]; r[1] = r[2]; r[2] = x; } raised_cut(r, &as, 0);
    }
    free(E); rt_log("outside: %u pieces for tessellation", s_ni[OUT_RISE] / 3);
}
static float dense(float x, float z, const float* d) { float r = hypotf(x - HX, z - HZ); return r < 9 ? d[0] : r < 17 ? d[1] + (d[0] - d[1]) * (17 - r) / 8 : r < 34 ? d[2] + (d[1] - d[2]) * (34 - r) / 17 : r < 75 ? d[2] * (75 - r) / 41 : 0; }      // how many on a square metre
static int within(float x, float z) { for (int h = 0; h < 4; h++) if (h != 2 && x > HOUSE[h][0] && x < HOUSE[h][1] && z > HOUSE[h][2] && z < HOUSE[h][3]) return 1; return 0; }
// Paths and gravel lie on the grass: no blades there
static u32 s_np; static u32* s_paths;
static void find_paths(void) {
    size_t all = 4; for (int k = 0; k <= OUT_SOFT; k++) all += (size_t)s_ni[k] * 4;
    s_np = 0; s_paths = malloc(all); if (!s_paths) return; float n[3];
    for (int k = 0; k <= OUT_SOFT; k++) for (u32 i = 0; i < s_ni[k]; i += 3) { const u32* t = &s_i[k][i]; if (k != OUT_SOFT && (s_v[t[0]].tex >> 24 != GRAVEL || s_v[t[0]].p[1] > 20.4f)) continue; if (s_v[t[0]].tex >> 24 == BLOB || s_v[t[0]].tex >> 24 == ROAD) continue; corner(t, n); float r = hypotf(s_v[t[0]].p[0] - HX, s_v[t[0]].p[2] - HZ); if (fabsf(n[1]) > 0.8f && s_v[t[0]].p[1] < 21 && r < 75) { memcpy(s_paths + s_np, t, 12); s_np += 3; } }
}
static int on_path(float x, float z) {
    for (u32 i = 0; i < s_np; i += 3) { const float *a = s_v[s_paths[i]].p, *b = s_v[s_paths[i + 1]].p, *c = s_v[s_paths[i + 2]].p; float d = (b[2] - c[2]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[2] - c[2]), u = ((b[2] - c[2]) * (x - c[0]) + (c[0] - b[0]) * (z - c[2])) / d, v = ((c[2] - a[2]) * (x - c[0]) + (a[0] - c[0]) * (z - c[2])) / d;
        if (u < 0 || v < 0 || u + v > 1) continue; const OutVertex *A = &s_v[s_paths[i]], *B = &s_v[s_paths[i + 1]], *C = &s_v[s_paths[i + 2]]; float w = 1 - u - v; if ((A->col >> 24) * u + (B->col >> 24) * v + (C->col >> 24) * w > 40 + rnd() * 70) return 1; }
    return 0;
}
static u32 pick(float a) { float f = floorf(a); return (u32)f + (rnd() < a - f); }
static int slow_sign(void);
static int more(void) {
    static const float grass[3] = {2600, 800, 170}, leaves[3] = {2600, 2000, 420}, crown[3] = {520, 420, 150}; OutBlade* B = NULL; OutLeaf* L = NULL; find_paths(); u32 nb = 0, cb = 0, nl = 0, cl = 0; float n[3];
    for (int k = OUT_SOLID; k <= OUT_HOLES; k++) for (u32 i = 0; i < s_ni[k]; i += 3) {
        const u32* t = &s_i[k][i]; u32 w = s_v[t[0]].tex >> 24; if (w != GRASS && w != HEDGE && ((w != BUSH && w != TREE) || k != OUT_HOLES)) continue; float area = corner(t, n); if (w == GRASS && fabsf(n[1]) < 0.6f) continue;
        const OutVertex *a = &s_v[t[0]], *b = &s_v[t[1]], *c = &s_v[t[2]]; const float* d = w == GRASS ? grass : w == TREE ? crown : leaves; float near_ = 1e9f; for (int q = 0; q < 3; q++) { float r = hypotf(s_v[t[q]].p[0] - HX, s_v[t[q]].p[2] - HZ); if (r < near_) near_ = r; }
        if (near_ > 75 + 40) continue; for (u32 q = pick(area * d[0]); q; q--) {
            float u = rnd(), v = rnd(), p[3]; if (u + v > 1) { u = 1 - u; v = 1 - v; } for (int j = 0; j < 3; j++) p[j] = a->p[j] + (b->p[j] - a->p[j]) * u + (c->p[j] - a->p[j]) * v; float D = dense(p[0], p[2], d); if (rnd() * d[0] >= D) continue;
            if (w == GRASS) { if (within(p[0], p[2]) || on_path(p[0], p[2])) continue; if (!room((void**)&B, &cb, nb + 1, sizeof *B)) break; OutBlade* o = &B[nb++]; memcpy(o->p, p, 12); for (int j = 0; j < 4; j++) o->r[j] = (u8)(rnd() * 255.9f); }
            else { if (!room((void**)&L, &cl, nl + 1, sizeof *L)) break; OutLeaf* o = &L[nl++]; memcpy(o->p, p, 12); for (int j = 0; j < 3; j++) o->n[j] = a->n[j] + (b->n[j] - a->n[j]) * u + (c->n[j] - a->n[j]) * v; for (int j = 0; j < 2; j++) o->uv[j] = a->uv[j] + (b->uv[j] - a->uv[j]) * u + (c->uv[j] - a->uv[j]) * v; o->tex = (a->tex & 0xFF000000) | a->fine; for (int j = 0; j < 4; j++) o->r[j] = (u8)(rnd() * 255.9f); o->size = 1.9f / sqrtf(D < 90 ? 90 : D) * (w == TREE ? 1.25f : 1); }
        }
    }
    // the sun stands beside the house, a little behind it, so that the fronts across the street are lit
    float s[3] = {0.58f, 0.80f, -0.40f}, l = sqrtf(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]), S[4][4] = {{0}}; for (int j = 0; j < 3; j++) s[j] /= l; float r[3] = {s[2], 0, -s[0]}, h = hypotf(r[0], r[2]); r[0] /= h; r[2] /= h;
    float u[3] = {s[1] * r[2], s[2] * r[0] - s[0] * r[2], -s[1] * r[0]}, mid[3] = {HX, 21, HZ + 6}; const float half = 62, deep = 90;
    for (int j = 0; j < 3; j++) { S[j][0] = r[j] / half; S[j][1] = u[j] / half; S[j][2] = -s[j] / (2 * deep); S[3][0] -= mid[j] * S[j][0]; S[3][1] -= mid[j] * S[j][1]; S[3][2] -= mid[j] * S[j][2]; } S[3][2] += 0.5f; S[3][3] = 1;
    int g = texture("tex_0302_tile_grass"), f = texture("tx1_0302_fence"), ok = r_outside_more(B, nb, L, nl, S, s, slow_sign(), s_tx[g].id, s_tx[f].id); rt_log("outside: %u blades of grass, %u leaves, %u edges", nb, nl, s_ni[OUT_EDGES] / 6); free(B); free(L); free(s_paths); s_paths = NULL; free(s_spot); s_spot = NULL; return ok;
}
// The yellow sign, drawn again from its original: the same diamond, words and running child, at 16 times the size
static int slow_sign(void) {
    enum { N = 1024 }; BITMAPINFO bi = {{sizeof bi.bmiHeader, N, -N, 1, 32, BI_RGB, 0, 0, 0, 0, 0}}; u32* px = NULL; HDC d = CreateCompatibleDC(NULL); HBITMAP bm = CreateDIBSection(d, &bi, DIB_RGB_COLORS, (void**)&px, NULL, 0); if (!bm || !px) { DeleteDC(d); return 0; }
    HGDIOBJ was = SelectObject(d, bm); const float k = N / 190.0f; HBRUSH y = CreateSolidBrush(RGB(255, 222, 0)), b = CreateSolidBrush(RGB(16, 16, 14)), m = CreateSolidBrush(RGB(120, 112, 60)); RECT all = {0, 0, N, N}; FillRect(d, &all, y);
#define P_(x, y) {(LONG)((x) * k), (LONG)((y) * k)}
    HPEN none = CreatePen(PS_NULL, 0, 0), edge = CreatePen(PS_SOLID, (int)(3.2f * k), RGB(16, 16, 14)); SelectObject(d, edge); SelectObject(d, GetStockObject(NULL_BRUSH)); POINT dia[4] = {P_(95, 9), P_(181, 95), P_(95, 181), P_(9, 95)}; Polygon(d, dia, 4);
    SelectObject(d, none); SelectObject(d, m); Ellipse(d, (int)(92 * k), (int)(20 * k), (int)(98 * k), (int)(26 * k)); Ellipse(d, (int)(92 * k), (int)(163 * k), (int)(98 * k), (int)(169 * k));
    SelectObject(d, b); Ellipse(d, (int)(97 * k), (int)(69 * k), (int)(117 * k), (int)(89 * k));
    static const float limb[][5] = {{101, 88, 92, 107, 11}, {99, 91, 113, 98, 5}, {113, 98, 121, 92, 4.5f}, {97, 91, 83, 93, 5}, {83, 93, 77, 101, 4.5f}, {93, 106, 107, 110, 6.5f}, {107, 110, 105, 121, 5.5f}, {105, 121, 111, 122, 4.5f}, {91, 106, 82, 113, 6.5f}, {82, 113, 70, 111, 5.5f}, {70, 111, 68, 106, 4.5f}};
    for (int i = 0; i < (int)(sizeof limb / sizeof *limb); i++) { HPEN p = CreatePen(PS_SOLID, (int)(limb[i][4] * k), RGB(16, 16, 14)); HGDIOBJ o = SelectObject(d, p); MoveToEx(d, (int)(limb[i][0] * k), (int)(limb[i][1] * k), NULL); LineTo(d, (int)(limb[i][2] * k), (int)(limb[i][3] * k)); SelectObject(d, o); DeleteObject(p); }
    static const struct { const wchar_t* t; float y, h, w; } T[3] = {{L"SLOW", 41, 27, 0}, {L"CHILDREN", 126, 14, 0}, {L"PLAYING", 139, 13, 0}}; SetBkMode(d, TRANSPARENT); SetTextColor(d, RGB(16, 16, 14)); SetTextAlign(d, TA_CENTER | TA_TOP);
    for (int i = 0; i < 3; i++) { HFONT f = CreateFontW(-(int)(T[i].h * k * 0.95f), 0, 0, 0, FW_BLACK, 0, 0, 0, ANSI_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Arial"); HGDIOBJ o = SelectObject(d, f); TextOutW(d, N / 2, (int)(T[i].y * k), T[i].t, (int)wcslen(T[i].t)); SelectObject(d, o); DeleteObject(f); }
#undef P_
    GdiFlush(); u32* lv[11]; int nl = 0, id = 0; for (int w = N; w; w /= 2, nl++) {
        lv[nl] = malloc((size_t)w * w * 4); if (!lv[nl]) break; if (!nl) { for (int i = 0; i < N * N; i++) lv[0][i] = 0xFF000000u | (px[i] & 0xFF) << 16 | (px[i] & 0xFF00) | (px[i] >> 16 & 0xFF); continue; }
        for (int q = 0; q < w * w; q++) { const u32* s = lv[nl - 1] + q / w * 2 * (w * 2) + q % w * 2; u32 o = 0; for (int c = 0; c < 32; c += 8) o |= ((s[0] >> c & 255) + (s[1] >> c & 255) + (s[w * 2] >> c & 255) + (s[w * 2 + 1] >> c & 255) + 2) / 4 << c; lv[nl][q] = o; }
    }
    id = nl == 11 ? r_tex_create(N, N, nl, (const u32* const*)lv) : 0; for (int i = 0; i < nl; i++) free(lv[i]); SelectObject(d, was); DeleteObject(bm); DeleteObject(y); DeleteObject(b); DeleteObject(m); DeleteObject(none); DeleteObject(edge); DeleteDC(d); return id;
}
void outside_init(void) {
    const char* dir = getenv("JN_OUTSIDE"); if (!dir || !*dir) return; s_pak = fopen(dir, "rb"); s_fine = getenv("JN_OUTTEX"); if (s_fine && !*s_fine) s_fine = NULL; if (!s_pak) { rt_log("outside: %s is not there", dir); return; }
    u64 t0 = GetTickCount64(); int ok = 1; const int zones[] = {0, 1, 2, 3, 4, 5, 6, 16, 17, 18};      // the others are rooms; 0: the sky
    for (int i = 0; ok && i < (int)(sizeof zones / sizeof *zones); i++) {
        char nm[32]; u32 n = 0; if (zones[i]) snprintf(nm, sizeof nm, "zone%d", zones[i]); else strcpy(nm, "obj_0302_sky_dome.rws");
        s_zone = zones[i]; u8* b = tw_file(s_pak, nm, &n); if (!b) { ok = 0; break; } walk(b, 0, n, NULL, NULL, !zones[i]); free(b);
    }
    if (ok) { lawn(); bricks(); normals(); bushes(); trees(); edges(); raised(); } fclose(s_pak); u32 all = 0; for (int k = 0; k < OUT_PARTS; k++) all += s_ni[k]; u32* ix = malloc((size_t)all * 4 + 4); if (ok && ix && s_ni[OUT_SKY] && s_ni[OUT_SOLID]) {
        u32 o = 0; for (int k = 0; k < OUT_PARTS; k++) { if (s_ni[k]) memcpy(ix + o, s_i[k], (size_t)s_ni[k] * 4); o += s_ni[k]; } ok = r_outside_load(s_v, s_nv, ix, s_ni) && more();
    } else ok = 0;
    free(ix); free(s_v); s_v = NULL; for (int k = 0; k < OUT_PARTS; k++) { free(s_i[k]); s_i[k] = NULL; } s_loaded = ok;
    rt_log(ok ? "outside: %u triangles, %d textures (%d sharper), read in %llu ms" : "outside: could not be read from the given file (%u, %d, %d, %llu)", all / 3, s_ntx, s_nfine, GetTickCount64() - t0);
}
void outside_file(const char* path) {       // which level the game reads
    const char* p = strstr(path, "LEVEL"); for (; p; p = strstr(p + 5, "LEVEL")) if (p[5] >= '0' && p[5] <= '9' && p[6] >= '0' && p[6] <= '9') { s_house = p[5] == '2' && p[6] == '1'; return; }
}
int outside_on(void) { return s_loaded && s_house && g_outside; }
// clip: how the game turns a place, as seen from the camera, into a place on screen (three directions); rot: the turn it has set for its sky
int outside_view(const float rot[12], const float clip[3][4], OutConst* c) {
    float m[8]; for (int i = 0; i < 8; i++) m[i] = bef(ram_ptr((GAME_CAMERA & 0x3FFFFFF) + i * 4));       // where it looks, 0, ?, where it is
    // the places of the rooms' own geometry; upstairs is kept beside the house, one floor too low
    float eye[3] = {m[5] + 5.91f, m[6], m[7] - 8.37f}; if (eye[0] > 15) { eye[0] -= 23.82f; eye[1] += 3.65f; eye[2] += 1.57f; }
    static float last[3]; int same = 1; for (int i = 0; i < 3; i++) if (fabsf(m[i] + rot[8 + i]) > 1e-3f) same = 0;
    if (same) memcpy(last, eye, sizeof last); else { s_off++; memcpy(eye, last, sizeof last); }       // the camera is a picture ahead already
    memset(c, 0, sizeof *c); for (int k = 0; k < 4; k++) {
        float t = 0; for (int j = 0; j < 3; j++) { c->m[j][k] = clip[j][k] * SCALE; t += clip[j][k] * (TO[j] - FROM[j] * SCALE - eye[j]); c->sky[j][k] = clip[j][k] * 100; } c->m[3][k] = t;
    }
    for (int j = 0; j < 3; j++) c->eye[j] = (eye[j] - TO[j]) / SCALE + FROM[j]; c->eye[3] = (float)(g_vi_fields % 216000) / 60; c->turn[1] = (float)(g_outside == 1);
    c->turn[0] = (float)(g_vi_fields % 216000) * (6.2831853f / 216000); s_n++; return 1;
}
void outside_stats(void) { if (s_loaded) rt_log("outside: drawn %llu times, camera ahead %llu times", s_n, s_off); }
#else
void outside_init(void) {}
void outside_file(const char* path) { (void)path; }
int outside_on(void) { return 0; }
int outside_view(const float rot[12], const float clip[3][4], OutConst* c) { (void)rot; (void)clip; (void)c; return 0; }
void outside_stats(void) {}
#endif
