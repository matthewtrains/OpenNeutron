// GX command processor: parses the command stream, runs vertex transform and lighting
// on the CPU, and hands triangles plus TEV state to the renderer.
#include "gx_internal.h"
#include <math.h>
#include <intrin.h>
#include <stdio.h>
#include <stdlib.h>

static u32 s_bp[256], s_bpmask = 0xFFFFFF;
static u32 s_vcd[2], s_vat[8][3], s_abase[16], s_astride[16], s_midx[2];
static u32 s_xf[0x1060];
static float* const XFF = (float*)s_xf;
static u32 s_tev_color[4][2], s_tev_konst[4][2];
#define MAXV 60000
static GxVertex* s_v; static u16* s_i; static u32 s_nv, s_ni;
static u64 s_prims, s_verts, s_draws;
static u32 s_copies; static const char* s_cullmap; static int s_noacmp;
u64 g_t_gx; u32 g_frames;

static int s11(u32 v) { return (int)(v << 21) >> 21; }
static float bits_f(u32 v) { float f; memcpy(&f, &v, 4); return f; }

// ---- pixel state ---------------------------------------------------------------
static void build_pixel(GxPixelConst* p) {
    memset(p, 0, sizeof *p);
    u32 gm = s_bp[0]; int nst = (gm >> 10 & 15) + 1, nind = gm >> 16 & 7;
    u32 used_maps = 0;
    for (int i = 0; i < nst; i++) {
        p->stage[i][0] = s_bp[0xC0 + i * 2]; p->stage[i][1] = s_bp[0xC1 + i * 2];
        u32 o = s_bp[0x28 + i / 2] >> ((i & 1) * 12);
        u32 map = o & 7, coord = o >> 3 & 7, en = o >> 6 & 1, ch = o >> 7 & 7;
        if (coord >= (gm & 15)) coord = 0;
        p->stage[i][2] = map | coord << 4 | en << 8 | ch << 12;
        p->stage[i][3] = s_bp[0x10 + i];
        if (en) used_maps |= 1u << map;
        u32 k = s_bp[0xF6 + i / 2] >> ((i & 1) ? 14 : 4);
        p->ksel[i][0] = k & 31; p->ksel[i][1] = k >> 5 & 31;
        u32 rs = s_bp[0xC1 + i * 2] & 3, ts = s_bp[0xC1 + i * 2] >> 2 & 3;
        p->ksel[i][2] = (s_bp[0xF6 + rs * 2] & 15) | (s_bp[0xF7 + rs * 2] & 15) << 4;
        p->ksel[i][3] = (s_bp[0xF6 + ts * 2] & 15) | (s_bp[0xF7 + ts * 2] & 15) << 4;
    }
    for (int i = 0; i < 4; i++) {
        p->reg[i][0] = s11(s_tev_color[i][0]); p->reg[i][3] = s11(s_tev_color[i][0] >> 12);
        p->reg[i][2] = s11(s_tev_color[i][1]); p->reg[i][1] = s11(s_tev_color[i][1] >> 12);
        p->konst[i][0] = s_tev_konst[i][0] & 255; p->konst[i][3] = s_tev_konst[i][0] >> 12 & 255;
        p->konst[i][2] = s_tev_konst[i][1] & 255; p->konst[i][1] = s_tev_konst[i][1] >> 12 & 255;
    }
    for (int i = 0; i < nind; i++) {
        u32 r = s_bp[0x27] >> (i * 6), sc = s_bp[0x25 + i / 2] >> ((i & 1) * 8);
        p->indref[i][0] = r & 7; p->indref[i][1] = r >> 3 & 7; p->indref[i][2] = sc & 15; p->indref[i][3] = sc >> 4 & 15;
        used_maps |= 1u << (r & 7);
    }
    for (int i = 0; i < 3; i++) {
        u32 a = s_bp[6 + i * 3], b = s_bp[7 + i * 3], c = s_bp[8 + i * 3];
        p->indmtx[i][0] = s11(a); p->indmtx[i][1] = s11(b); p->indmtx[i][2] = s11(c);
        p->indmtx2[i][0] = s11(a >> 11); p->indmtx2[i][1] = s11(b >> 11); p->indmtx2[i][2] = s11(c >> 11);
        p->indmtx[i][3] = 17 - (int)((a >> 22 & 3) | (b >> 22 & 3) << 2 | (c >> 22 & 3) << 4);
    }
    for (int i = 0; i < 8; i++) {
        p->scale[i][0] = (float)((s_bp[0x30 + i * 2] & 0xFFFF) + 1);
        p->scale[i][1] = (float)((s_bp[0x31 + i * 2] & 0xFFFF) + 1);
        p->tex[i][2] = p->tex[i][3] = 1;
        if (!(used_maps >> i & 1)) continue;
        int b = (i < 4 ? 0x80 : 0xA0) + (i & 3);
        u32 m0 = s_bp[b], m1 = s_bp[b + 4], i0 = s_bp[b + 8], i3 = s_bp[b + 0x14], tl = s_bp[b + 0x18];
        int w = (i0 & 1023) + 1, h = (i0 >> 10 & 1023) + 1, minf = m0 >> 5 & 7, lv = 1;
        if (minf & 3) { lv = (int)((m1 >> 8 & 255) + 15) / 16 + 1; int mx = 1; while ((w >> mx) || (h >> mx)) mx++; if (lv > mx) lv = mx; }
        p->tex[i][0] = tex_bind((i3 & 0xFFFFFF) << 5, w, h, i0 >> 20 & 15, (tl & 1023) << 9, tl >> 10 & 3, lv);
        p->tex[i][1] = r_sampler(m0, m1, r_tex_sharp(p->tex[i][0]) ? 2 : lv > 1);
        p->tex[i][2] = w; p->tex[i][3] = h;
    }
    p->misc[0] = nst; p->misc[1] = nind; p->misc[2] = s_noacmp ? 0x3F0000 : s_bp[0xF3]; p->misc[3] = s_bp[0x42];
    u32 f1 = s_bp[0xF1], f0 = s_bp[0xEE];
    p->fogc[0] = s_bp[0xF2] >> 16 & 255; p->fogc[1] = s_bp[0xF2] >> 8 & 255; p->fogc[2] = s_bp[0xF2] & 255;
    p->fogc[3] = (f1 >> 21 & 7) | (f1 >> 20 & 1) << 3;
    p->fog[0] = bits_f((f0 >> 19 & 1) << 31 | (f0 >> 11 & 255) << 23 | (f0 & 0x7FF) << 12);
    p->fog[1] = (float)(s_bp[0xEF] & 0xFFFFFF); p->fog[2] = (float)(1u << (s_bp[0xF0] & 31));
    p->fog[3] = bits_f((f1 >> 19 & 1) << 31 | (f1 >> 11 & 255) << 23 | (f1 & 0x7FF) << 12);
    p->ztex[0] = s_bp[0xF5] >> 2 & 3; p->ztex[1] = s_bp[0xF5] & 3; p->ztex[2] = s_bp[0xF4] & 0xFFFFFF;
}

// Diagnostics: which render modes and vertex layouts were used
static struct { u32 z, blend, gen, acmp, vlo, vhi; u32 draws, idx; } s_mode[128]; static int s_nmode;
static void note_mode(void) {
    u32 k[6] = {s_bp[0x40] & 31, s_bp[0x41], s_bp[0] >> 14 & 3, s_bp[0xF3], s_vcd[0], s_vcd[1]}; int i = 0;
    while (i < s_nmode && memcmp(&s_mode[i], k, 24)) i++;
    if (i == s_nmode) { if (i == 128) return; s_nmode++; memcpy(&s_mode[i], k, 24); }
    if (!s_mode[i].draws) {
        rt_log("  new mode vcd=%05X/%04X at field %u: gen=%06X nch=%u color=%05X %05X alpha=%05X %05X amb=%08X mat=%08X", k[4], k[5], g_vi_fields, s_bp[0], s_xf[0x1009], s_xf[0x100E], s_xf[0x100F], s_xf[0x1010], s_xf[0x1011], s_xf[0x100A], s_xf[0x100C]);
        for (u32 t = 0; t <= (s_bp[0] >> 10 & 15); t++) rt_log("    stage %u: order=%06X color=%06X alpha=%06X", t, s_bp[0x28 + t / 2] >> (t & 1) * 12 & 0xFFF, s_bp[0xC0 + t * 2], s_bp[0xC1 + t * 2]);
        const GxVertex* v = &s_v[s_i[0]]; rt_log("    v0 col=%08X pos=%g %g %g %g", v->col[0], v->pos[0], v->pos[1], v->pos[2], v->pos[3]);
    }
    s_mode[i].draws++; s_mode[i].idx += s_ni / 3;
}
static void flush(void) {
    if (!s_ni) { s_nv = 0; return; }
    GxPixelConst pc; GxDrawState st;
    build_pixel(&pc);
    st.blend = s_bp[0x41]; st.zmode = s_bp[0x40]; st.cull = s_bp[0] >> 14 & 3; if (s_cullmap) st.cull = s_cullmap[st.cull] - 48;
    if (g_verbose) note_mode();
    static u32 dump_at = 1; if (dump_at == 1) { const char* e = getenv("JN_DRAWDUMP"); dump_at = e ? strtoul(e, NULL, 0) : 0; }
    if (dump_at && g_vi_fields == dump_at) {        // JN_DRAWDUMP=<field>: list every draw of that field (debugging)
        float b[4] = {9999, 9999, -9999, -9999}; float zmin = 1e9f; for (u32 i = 0; i < s_nv; i++) { float w = s_v[i].pos[3]; if (w <= 0) continue; float X = (s_v[i].pos[0] / w + 1) * 320, Y = (1 - s_v[i].pos[1] / w) * EFB_H / 2; if (X < b[0]) b[0] = X; if (Y < b[1]) b[1] = Y; if (X > b[2]) b[2] = X; if (Y > b[3]) b[3] = Y; if (s_v[i].pos[2] / w < zmin) zmin = s_v[i].pos[2] / w; }
        char t[300]; int n = 0; t[0] = 0; for (int i = 0; i < (int)(s_bp[0] >> 10 & 15) + 1; i++) { u32 o = s_bp[0x28 + i / 2] >> ((i & 1) * 12); int m = o & 7, q = (m & 4 ? 0xA0 : 0x80) + (m & 3); if (o >> 6 & 1) n += snprintf(t + n, sizeof t - n, " tex%d=%07X %ux%u f%u", m, (s_bp[q + 0x14] & 0xFFFFFF) << 5, (s_bp[q + 8] & 1023) + 1, (s_bp[q + 8] >> 10 & 1023) + 1, s_bp[q + 8] >> 20 & 15); n += snprintf(t + n, sizeof t - n, " [%06X %06X]", s_bp[0xC0 + i * 2] & 0xFFFFFF, s_bp[0xC1 + i * 2] & 0xFFFFFF); }
        rt_log("draw %.0f,%.0f-%.0f,%.0f z%.4f tri %u col %08X %08X uv %.2f,%.2f chan %X/%X mat %08X amb %08X blend %X z %X acmp %X fog %X c0 %X%06X c1 %X%06X%s", b[0], b[1], b[2], b[3], zmin, s_ni / 3, s_v[0].col[0], s_v[0].col[1], s_v[0].tex[0][0], s_v[0].tex[0][1], s_xf[0x100E], s_xf[0x1010], s_xf[0x100C], s_xf[0x100A], s_bp[0x41], s_bp[0x40], s_bp[0xF3] & 0xFFFFFF, s_bp[0xF1] >> 21 & 7, s_tev_color[1][0], s_tev_color[1][1], s_tev_color[2][0], s_tev_color[2][1], t);
    }
    st.has_alpha = (s_bp[0x43] & 7) == 1; st.dst_alpha = s_bp[0x42] >> 8 & 1;
    int ox = (int)(s_bp[0x59] & 0x3FF) * 2, oy = (int)(s_bp[0x59] >> 10 & 0x3FF) * 2;
    st.scissor[0] = (int)(s_bp[0x20] >> 12 & 0x7FF) - ox; st.scissor[1] = (int)(s_bp[0x20] & 0x7FF) - oy;
    st.scissor[2] = (int)(s_bp[0x21] >> 12 & 0x7FF) - ox + 1; st.scissor[3] = (int)(s_bp[0x21] & 0x7FF) - oy + 1;
    for (int i = 0; i < 4; i++) { int m = (i & 1) ? EFB_H : EFB_W; if (st.scissor[i] < 0) st.scissor[i] = 0; if (st.scissor[i] > m) st.scissor[i] = m; }
    if (st.cull != 3 && st.scissor[0] < st.scissor[2] && st.scissor[1] < st.scissor[3]) { r_draw(s_v, s_nv, s_i, s_ni, &st, &pc); s_draws++; }
    s_nv = s_ni = 0;
}

// ---- vertex decode ----------------------------------------------------------------
typedef struct { float pos[3], nrm[9]; u32 col[2]; float tc[8][2]; u8 pm, tm[8]; } RawVertex;

static float comp(const u8* p, int fmt, float scale) {
    switch (fmt) {
    case 0: return p[0] * scale;
    case 1: return (s8)p[0] * scale;
    case 2: return read_be16(p) * scale;
    case 3: return (s16)read_be16(p) * scale;
    default: return bits_f(read_be32(p));
    }
}
static const int CSZ[8] = {1, 1, 2, 2, 4, 4, 4, 4};
static u32 color(const u8* p, int fmt) {       // returns ABGR
    u32 r, g, b, a = 255, v;
    switch (fmt) {
    case 0: v = read_be16(p); r = v >> 11; g = v >> 5 & 63; b = v & 31; r = r << 3 | r >> 2; g = g << 2 | g >> 4; b = b << 3 | b >> 2; break;
    case 3: v = read_be16(p); r = (v >> 12) * 17; g = (v >> 8 & 15) * 17; b = (v >> 4 & 15) * 17; a = (v & 15) * 17; break;
    case 4: v = p[0] << 16 | p[1] << 8 | p[2]; r = v >> 18; g = v >> 12 & 63; b = v >> 6 & 63; a = v & 63;
        r = r << 2 | r >> 4; g = g << 2 | g >> 4; b = b << 2 | b >> 4; a = a << 2 | a >> 4; break;
    case 5: r = p[0]; g = p[1]; b = p[2]; a = p[3]; break;
    default: r = p[0]; g = p[1]; b = p[2]; break;
    }
    return r | g << 8 | b << 16 | a << 24;
}
static const int COLSZ[8] = {2, 3, 4, 2, 3, 4, 4, 4};

typedef struct { u8 mode, fmt, n, arr; float scale; } Attr;
typedef struct { Attr pos, nrm, col[2], tc[8]; int nbt3, size; } Layout;

static void layout(int f, Layout* L) {
    u32 lo = s_vcd[0], hi = s_vcd[1], A = s_vat[f][0], B = s_vat[f][1], C = s_vat[f][2];
    int n = 0; memset(L, 0, sizeof *L);
    for (int i = 0; i < 9; i++) n += lo >> i & 1;
    #define FR(s) (1.0f / (float)(1u << (s)))
    L->pos = (Attr){lo >> 9 & 3, A >> 1 & 7, (A & 1) ? 3 : 2, 0, FR(A >> 4 & 31)};
    int nf = A >> 10 & 7;
    L->nrm = (Attr){lo >> 11 & 3, nf, (A >> 9 & 1) ? 9 : 3, 1, nf <= 1 ? 1 / 64.0f : 1 / 16384.0f};
    L->nbt3 = (A >> 9 & 1) && (A >> 31);
    for (int i = 0; i < 2; i++) L->col[i] = (Attr){lo >> (13 + 2 * i) & 3, A >> (14 + 4 * i) & 7, 1, 2 + i, 0};
    L->tc[0] = (Attr){hi & 3, A >> 22 & 7, (A >> 21 & 1) + 1, 4, FR(A >> 25 & 31)};
    for (int i = 1; i < 4; i++) { u32 s = B >> ((i - 1) * 9); L->tc[i] = (Attr){hi >> (2 * i) & 3, s >> 1 & 7, (s & 1) + 1, 4 + i, FR(s >> 4 & 31)}; }
    L->tc[4] = (Attr){hi >> 8 & 3, B >> 28 & 7, (B >> 27 & 1) + 1, 8, FR(C & 31)};
    for (int i = 5; i < 8; i++) { u32 s = C >> (5 + (i - 5) * 9); L->tc[i] = (Attr){hi >> (2 * i) & 3, s >> 1 & 7, (s & 1) + 1, 4 + i, FR(s >> 4 & 31)}; }
    #define SZ(a, direct) ((a).mode == 0 ? 0 : (a).mode == 1 ? (direct) : (a).mode - 1)
    n += SZ(L->pos, CSZ[L->pos.fmt] * L->pos.n);
    n += L->nrm.mode > 1 && L->nbt3 ? 3 * (L->nrm.mode - 1) : SZ(L->nrm, CSZ[L->nrm.fmt] * L->nrm.n);
    for (int i = 0; i < 2; i++) n += SZ(L->col[i], COLSZ[L->col[i].fmt]);
    for (int i = 0; i < 8; i++) n += SZ(L->tc[i], CSZ[L->tc[i].fmt] * L->tc[i].n);
    L->size = n;
}
static u32 read_index(const Attr* a, const u8** p) {
    if (a->mode == 2) return *(*p)++;
    u32 i = read_be16(*p); *p += 2; return i;
}
static const u8* fetch(const Attr* a, const u8** p, int direct_size) {
    static const u8 zero[64];
    if (a->mode == 1) { const u8* q = *p; *p += direct_size; return q; }
    u32 i = read_index(a, p);
    u32 addr = s_abase[a->arr] + i * s_astride[a->arr];
    return ram_ok(addr, 64) ? ram_ptr(addr) : zero;
}
static void decode(const Layout* L, const u8* p, RawVertex* v) {
    v->pm = s_midx[0] & 63;
    for (int i = 0; i < 4; i++) { v->tm[i] = s_midx[0] >> (6 + 6 * i) & 63; v->tm[4 + i] = s_midx[1] >> (6 * i) & 63; }
    if (s_vcd[0] & 1) v->pm = *p++ & 63;
    for (int i = 0; i < 8; i++) if (s_vcd[0] >> (1 + i) & 1) v->tm[i] = *p++ & 63;
    int cs = CSZ[L->pos.fmt]; const u8* q = fetch(&L->pos, &p, cs * L->pos.n);
    v->pos[2] = 0; for (int i = 0; i < L->pos.n; i++) v->pos[i] = comp(q + i * cs, L->pos.fmt, L->pos.scale);
    memset(v->nrm, 0, sizeof v->nrm);
    if (L->nrm.mode) {
        cs = CSZ[L->nrm.fmt];
        if (L->nrm.mode > 1 && L->nbt3) for (int k = 0; k < 3; k++) { q = fetch(&L->nrm, &p, 0) + k * 3 * cs; for (int i = 0; i < 3; i++) v->nrm[k * 3 + i] = comp(q + i * cs, L->nrm.fmt, L->nrm.scale); }
        else { q = fetch(&L->nrm, &p, cs * L->nrm.n); for (int i = 0; i < L->nrm.n; i++) v->nrm[i] = comp(q + i * cs, L->nrm.fmt, L->nrm.scale); }
    }
    for (int i = 0; i < 2; i++) v->col[i] = L->col[i].mode ? color(fetch(&L->col[i], &p, COLSZ[L->col[i].fmt]), L->col[i].fmt) : 0xFFFFFFFFu;
    for (int i = 0; i < 8; i++) {
        const Attr* a = &L->tc[i]; v->tc[i][0] = v->tc[i][1] = 0; if (!a->mode) continue;
        cs = CSZ[a->fmt]; q = fetch(a, &p, cs * a->n);
        for (int k = 0; k < a->n; k++) v->tc[i][k] = comp(q + k * cs, a->fmt, a->scale);
    }
}

// ---- transform and lighting -----------------------------------------------------------
static void mul34(const float* m, const float* v, float w, float* o) {
    for (int i = 0; i < 3; i++) o[i] = m[i * 4] * v[0] + m[i * 4 + 1] * v[1] + m[i * 4 + 2] * v[2] + m[i * 4 + 3] * w;
}
static float dot3(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static float norm3(float* v) { float l = sqrtf(dot3(v, v)); if (l > 0) { v[0] /= l; v[1] /= l; v[2] /= l; } return l; }

static void light_channel(u32 ctrl, u32 mat, u32 amb, u32 vcol, const float* pos, const float* nrm, int first, int count, float* out) {
    // colors here are 0..255 floats in RGBA order
    u32 m = (ctrl & 1) ? vcol : mat;
    if (!(ctrl & 2)) { for (int i = first; i < first + count; i++) out[i] = (float)(m >> (i * 8) & 255); return; }
    u32 a = (ctrl >> 6 & 1) ? vcol : amb; float acc[4];
    for (int i = 0; i < 4; i++) acc[i] = (float)(a >> (i * 8) & 255);
    u32 mask = (ctrl >> 2 & 15) | (ctrl >> 11 & 15) << 4; int diff = ctrl >> 7 & 3, attn = ctrl >> 9 & 3;
    for (int l = 0; l < 8; l++) {
        if (!(mask >> l & 1)) continue;
        const u32* L = &s_xf[0x600 + l * 16]; const float* F = &XFF[0x600 + l * 16];
        float ld[3], at = 1;
        if (attn == 3 || attn == 0 || attn == 2) {
            for (int i = 0; i < 3; i++) ld[i] = F[10 + i] - pos[i];
            float d2 = dot3(ld, ld), d = sqrtf(d2);
            if (d > 0) for (int i = 0; i < 3; i++) ld[i] /= d;
            if (attn == 3) {
                float c = dot3(ld, F + 13); if (c < 0) c = 0;
                float ca = F[4] + F[5] * c + F[6] * c * c, da = F[7] + F[8] * d + F[9] * d2;
                at = ca <= 0 ? 0 : da != 0 ? ca / da : 0; if (at < 0) at = 0;
            }
        } else {                    // specular: position holds the light direction
            for (int i = 0; i < 3; i++) ld[i] = F[10 + i];
            norm3(ld);
            float c = dot3(nrm, ld) >= 0 ? dot3(nrm, F + 13) : 0; if (c < 0) c = 0;
            float ca = F[4] + F[5] * c + F[6] * c * c, da = F[7] + F[8] * c + F[9] * c * c;
            at = ca <= 0 ? 0 : da != 0 ? ca / da : 0; if (at < 0) at = 0;
        }
        float df = 1;
        if (diff) { df = dot3(ld, nrm); if (diff == 2 && df < 0) df = 0; }
        u32 lc = L[3];              // RGBA, red in the top byte
        for (int i = first; i < first + count; i++) acc[i] += at * df * (float)(lc >> (24 - i * 8) & 255);
    }
    for (int i = first; i < first + count; i++) {
        float v = acc[i] < 0 ? 0 : acc[i] > 255 ? 255 : acc[i];
        out[i] = v * (float)(m >> (i * 8) & 255) / 255.0f;
    }
}
static u32 swap_rgba(u32 v) { return __builtin_bswap32(v); }

static void transform(const RawVertex* r, GxVertex* o) {
    float p[3], n[9]; const float* pm = &XFF[(r->pm & 63) * 4]; const float* nm = &XFF[0x400 + (r->pm & 31) * 3];
    mul34(pm, r->pos, 1, p);
    for (int k = 0; k < 3; k++) for (int i = 0; i < 3; i++) n[k * 3 + i] = nm[i * 3] * r->nrm[k * 3] + nm[i * 3 + 1] * r->nrm[k * 3 + 1] + nm[i * 3 + 2] * r->nrm[k * 3 + 2];
    norm3(n);
    const float* pr = &XFF[0x1020]; float cx, cy, cz, cw;
    if (s_xf[0x1026] & 1) { cx = pr[0] * p[0] + pr[1]; cy = pr[2] * p[1] + pr[3]; cz = pr[4] * p[2] + pr[5]; cw = 1; }
    else { cx = pr[0] * p[0] + pr[1] * p[2]; cy = pr[2] * p[1] + pr[3] * p[2]; cz = pr[4] * p[2] + pr[5]; cw = -p[2]; }
    const float* vp = &XFF[0x101A];
    float ox = (float)((s_bp[0x59] & 0x3FF) * 2), oy = (float)((s_bp[0x59] >> 10 & 0x3FF) * 2);
    // pixel centres are at 7/12 on the original hardware
    float sx = cx * vp[0] + cw * (vp[3] - ox - 1 / 12.0f), sy = cy * vp[1] + cw * (vp[4] - oy - 1 / 12.0f);
    o->pos[0] = sx * (2.0f / EFB_W) - cw; o->pos[1] = cw - sy * (2.0f / EFB_H);
    o->pos[2] = (cz * vp[2] + cw * vp[5]) / 16777216.0f; o->pos[3] = cw;
    if (s_xf[0x1005] & 1) o->clip[0] = o->clip[1] = 1; else { o->clip[0] = cz + cw; o->clip[1] = -cz; }

    int nch = s_xf[0x1009] & 3; u32 out[2] = {0xFFFFFFFFu, 0xFFFFFFFFu};
    for (int c = 0; c < nch && c < 2; c++) {
        float f[4]; u32 mat = swap_rgba(s_xf[0x100C + c]), amb = swap_rgba(s_xf[0x100A + c]);
        if (s_xf[0x100E + c] == s_xf[0x1010 + c]) light_channel(s_xf[0x100E + c], mat, amb, r->col[c], p, n, 0, 4, f);
        else {
            light_channel(s_xf[0x100E + c], mat, amb, r->col[c], p, n, 0, 3, f);
            light_channel(s_xf[0x1010 + c], mat, amb, r->col[c], p, n, 3, 1, f);
        }
        out[c] = (u32)f[0] | (u32)f[1] << 8 | (u32)f[2] << 16 | (u32)f[3] << 24;
    }
    o->col[0] = nch > 0 ? out[0] : 0; o->col[1] = nch > 1 ? out[1] : 0;

    int nt = s_xf[0x103F] & 15; if (nt > 8) nt = 8;
    memset(o->tex, 0, sizeof o->tex);
    for (int t = 0; t < nt; t++) {
        u32 g = s_xf[0x1040 + t]; int type = g >> 4 & 7, row = g >> 7 & 31; float in[4] = {0, 0, 1, 1}, q[3];
        if (type >= 2) { u32 c = out[type - 2]; o->tex[t][0] = (c & 255) / 255.0f; o->tex[t][1] = (c >> 8 & 255) / 255.0f; o->tex[t][2] = 1; continue; }
        if (type == 1) {
            int src = g >> 12 & 7, li = g >> 15 & 7; const float* F = &XFF[0x600 + li * 16]; float ld[3];
            for (int i = 0; i < 3; i++) ld[i] = F[10 + i] - p[i]; norm3(ld);
            o->tex[t][0] = o->tex[src][0] + dot3(ld, n + 3); o->tex[t][1] = o->tex[src][1] + dot3(ld, n + 6); o->tex[t][2] = o->tex[src][2]; continue;
        }
        if (row == 0) memcpy(in, r->pos, 12);
        else if (row == 1) memcpy(in, r->nrm, 12);
        else if (row == 3) memcpy(in, r->nrm + 3, 12);
        else if (row == 4) memcpy(in, r->nrm + 6, 12);
        else if (row >= 5 && row < 13) { in[0] = r->tc[row - 5][0]; in[1] = r->tc[row - 5][1]; in[2] = 1; }
        if (!(g >> 2 & 1)) in[2] = 1;
        const float* m = &XFF[(r->tm[t] & 63) * 4];
        for (int i = 0; i < 2; i++) q[i] = m[i * 4] * in[0] + m[i * 4 + 1] * in[1] + m[i * 4 + 2] * in[2] + m[i * 4 + 3];
        q[2] = (g >> 1 & 1) ? m[8] * in[0] + m[9] * in[1] + m[10] * in[2] + m[11] : 1;
        if (s_xf[0x1012] & 1) {
            u32 d = s_xf[0x1050 + t]; const float* pmx = &XFF[0x500 + (d & 63) * 4]; float w[3];
            if (d >> 8 & 1) norm3(q);
            mul34(pmx, q, 1, w); memcpy(q, w, 12);
        }
        memcpy(o->tex[t], q, 12);
    }
}

// ---- primitives ------------------------------------------------------------------------------
static void tri(u32 a, u32 b, u32 c) { s_i[s_ni++] = (u16)a; s_i[s_ni++] = (u16)b; s_i[s_ni++] = (u16)c; }
static void wide(GxVertex* a, GxVertex* b, float px, float py, float toff, u32 texmask) {
    u32 base = s_nv; GxVertex* src[4] = {a, a, b, b}; float sg[4] = {-1, 1, 1, -1};
    for (int i = 0; i < 4; i++) {
        GxVertex v = *src[i];
        v.pos[0] += sg[i] * px * v.pos[3] * 2 / EFB_W; v.pos[1] -= sg[i] * py * v.pos[3] * 2 / EFB_H;
        for (int t = 0; t < 8; t++) if (texmask >> t & 1 && sg[i] > 0) v.tex[t][0] += toff;
        s_v[s_nv++] = v;
    }
    tri(base, base + 1, base + 2); tri(base, base + 2, base + 3);
}
static void draw(int prim, int fmt, const u8* d, u32 n, const Layout* L) {
    s_prims++; s_verts += n;
    if (s_nv + n * 4 > MAXV || s_ni + n * 6 > MAXV * 3) flush();
    if (n * 4 > MAXV) { rt_log("gx: primitive too large (%u)", n); return; }
    u32 b = s_nv; RawVertex r;
    if (prim >= 5) {                // lines and points become screen-space quads
        static GxVertex tmp[2]; float lw = (s_bp[0x22] & 255) / 12.0f, ps = (s_bp[0x22] >> 8 & 255) / 12.0f;
        for (u32 i = 0; i < n; i++) {
            decode(L, d + i * L->size, &r); GxVertex v; transform(&r, &v);
            if (prim == 7) {
                GxVertex e = v; e.pos[1] -= ps * v.pos[3] * 2 / EFB_H; v.pos[1] += ps * v.pos[3] * 2 / EFB_H;
                wide(&v, &e, ps, 0, 0, 0); continue;
            }
            int join = prim == 6 ? i > 0 : (i & 1);
            if (join) {
                float ax = tmp[0].pos[0] / tmp[0].pos[3], ay = tmp[0].pos[1] / tmp[0].pos[3], bx = v.pos[0] / v.pos[3], by = v.pos[1] / v.pos[3];
                int steep = fabsf(by - ay) * EFB_H > fabsf(bx - ax) * EFB_W;
                wide(&tmp[0], &v, steep ? lw : 0, steep ? 0 : lw, 0, 0);
            }
            tmp[0] = v;
        }
        return;
    }
    for (u32 i = 0; i < n; i++) { decode(L, d + i * L->size, &r); transform(&r, &s_v[s_nv++]); }
    switch (prim) {
    case 0: case 1: for (u32 i = 0; i + 3 < n; i += 4) { tri(b + i, b + i + 1, b + i + 2); tri(b + i, b + i + 2, b + i + 3); }
        if (n % 4 == 3) tri(b + n - 3, b + n - 2, b + n - 1); break;
    case 2: for (u32 i = 0; i + 2 < n; i += 3) tri(b + i, b + i + 1, b + i + 2); break;
    case 3: for (u32 i = 0; i + 2 < n; i++) if (i & 1) tri(b + i + 1, b + i, b + i + 2); else tri(b + i, b + i + 1, b + i + 2); break;
    case 4: for (u32 i = 1; i + 1 < n; i++) tri(b, b + i, b + i + 1); break;
    }
}

// ---- register writes ---------------------------------------------------------------------------
static void efb_copy(u32 v) {
    flush();
    int x = s_bp[0x49] & 1023, y = s_bp[0x49] >> 10 & 1023, w = (s_bp[0x4A] & 1023) + 1, h = (s_bp[0x4A] >> 10 & 1023) + 1;
    u32 addr = (s_bp[0x4B] & 0xFFFFFF) << 5;
    s_copies++;
    if (x < EFB_W && y < EFB_H) {
        if (v >> 14 & 1) {          // to the display buffer
            u32 stride = (s_bp[0x4D] & 1023) << 5;
            int old = tex_find_copy(addr);
            tex_register_copy(addr, stride * h, r_efb_copy(x, y, w, h, 0, 0, old)); g_frames++;
        } else {
            int half = v >> 9 & 1, intensity = v >> 15 & 1, fmt = (v >> 4 & 7) | (v >> 3 & 1) << 3, depth = (s_bp[0x43] & 7) == 3, mode, tf;
            // modes: 0 rgb1, 1 rgba, 2 I(4/8), 3 IA, 4 A, 5 R, 6 G, 7 B, 8 RA, 9 RG, 10 GB, 11 depth24, 12 depth16, 13 depth8
            static const u8 cm[16] = {5, 5, 8, 8, 0, 1, 1, 4, 5, 6, 7, 9, 10, 0, 0, 0}, ct[16] = {0, 1, 2, 3, 4, 5, 6, 1, 1, 1, 1, 3, 3, 1, 1, 1};
            mode = cm[fmt]; tf = ct[fmt];
            if (intensity && fmt < 4) mode = fmt < 2 ? 2 : 3;
            if (depth) mode = fmt == 6 ? 11 : fmt == 3 || fmt >= 11 ? 12 : 13;
            else if ((s_bp[0x43] & 7) != 1 && (mode == 1)) mode = 0;
            int dw = half ? w / 2 : w, dh = half ? h / 2 : h; int old = tex_find_copy(addr);
            tex_register_copy(addr, tex_size(dw, dh, tf), r_efb_copy(x, y, w, h, half, mode, old));
        }
    }
    if (v >> 11 & 1) {
        float c[4] = {(s_bp[0x4F] & 255) / 255.0f, (s_bp[0x50] >> 8 & 255) / 255.0f, (s_bp[0x50] & 255) / 255.0f, (s_bp[0x4F] >> 8 & 255) / 255.0f};
        r_clear(x, y, w, h, s_bp[0x41] >> 3 & 1, s_bp[0x41] >> 4 & 1, s_bp[0x40] >> 4 & 1, c, (s_bp[0x51] & 0xFFFFFF) / 16777215.0f);
    }
}
static void bp_write(u32 v) {
    u32 r = v >> 24, val = (s_bp[r] & ~s_bpmask) | (v & s_bpmask);
    if (r == 0xFE) { s_bpmask = v & 0xFFFFFF; return; }
    s_bpmask = 0xFFFFFF;
    switch (r) {
    case 0x45: flush(); if (val & 2) pe_signal_finish(); return;
    case 0x47: flush(); pe_signal_token((u16)val, 0); return;
    case 0x48: flush(); pe_signal_token((u16)val, 1); return;
    case 0x52: s_bp[r] = val; efb_copy(val); return;
    case 0x65: flush(); s_bp[r] = val; tex_load_tlut((s_bp[0x64] & 0xFFFFFF) << 5, (val & 1023) << 9, (val >> 10 & 2047) << 5); return;
    case 0x66: flush(); tex_invalidate(); return;
    }
    if (r >= 0xE0 && r < 0xE8) {
        u32* d = (val >> 23 & 1) ? &s_tev_konst[(r - 0xE0) / 2][r & 1] : &s_tev_color[(r - 0xE0) / 2][r & 1];
        if (*d != val) { flush(); *d = val; }
        s_bp[r] = val; return;
    }
    if (s_bp[r] == val) return;
    if (r < 0x49 || r > 0x58) flush();
    s_bp[r] = val;
}
static void xf_write(u32 a, u32 v) {
    if (a >= 0x1060) return;
    s_xf[a] = v;
    if (a == 0x1018) s_midx[0] = v; else if (a == 0x1019) s_midx[1] = v;
}
static void cp_write(u8 r, u32 v) {
    if (r == 0x30) { s_midx[0] = v; s_xf[0x1018] = v; } else if (r == 0x40) { s_midx[1] = v; s_xf[0x1019] = v; }
    else if (r == 0x50) s_vcd[0] = v; else if (r == 0x60) s_vcd[1] = v;
    else if (r >= 0x70 && r < 0xA0) s_vat[r & 7][(r >> 4) - 7] = v;
    else if ((r & 0xF0) == 0xA0) s_abase[r & 15] = v & 0x03FFFFFF; else if ((r & 0xF0) == 0xB0) s_astride[r & 15] = v & 255;
}

// Pixels the CPU writes directly into the frame buffer (loading pictures) are collected
// here and drawn as one picture before the next graphics command.
static u32* s_poke; static int s_px0 = 9999, s_py0 = 9999, s_px1, s_py1;
void gx_poke(u32 a, u32 v) {
    int x = a >> 2 & 1023, y = a >> 12 & 1023;
    if ((a >> 22 & 1) || x >= EFB_W || y >= EFB_H) return;      // depth writes are not supported
    if (!s_poke && !(s_poke = calloc(EFB_W * EFB_H, 4))) return;
    s_poke[y * EFB_W + x] = (v & 0xFF00FF00u) | (v >> 16 & 255) | (v & 255) << 16;
    if (x < s_px0) s_px0 = x; if (x >= s_px1) s_px1 = x + 1; if (y < s_py0) s_py0 = y; if (y >= s_py1) s_py1 = y + 1;
}
static void poke_flush(void) {
    static u32* tmp; static int tex = -1; int w = s_px1 - s_px0, h = s_py1 - s_py0;
    if (!tmp && !(tmp = malloc(EFB_W * EFB_H * 4))) return;
    for (int y = 0; y < h; y++) memcpy(tmp + y * w, s_poke + (s_py0 + y) * EFB_W + s_px0, w * 4);
    if (tex > 0) r_tex_free(tex);
    const u32* l = tmp; tex = r_tex_create(w, h, 1, &l); r_blit(tex, s_px0, s_py0, w, h);
    s_px0 = s_py0 = 9999; s_px1 = s_py1 = 0;
}

static u32 run(const u8* d, u32 len) {
    u32 p = 0;
    while (p < len) {
        u8 op = d[p]; u32 l = len - p;
        if (op == 0 || op == 0x48 || op == 0x44) { p++; continue; }
        if (op == 0x08) { if (l < 6) break; cp_write(d[p + 1], read_be32(d + p + 2)); p += 6; }
        else if (op == 0x10) {
            if (l < 5) break; u32 n = (read_be16(d + p + 1) & 15) + 1, a = read_be16(d + p + 3);
            if (l < 5 + n * 4) break;
            for (u32 i = 0; i < n; i++) xf_write(a + i, read_be32(d + p + 5 + i * 4));
            p += 5 + n * 4;
        } else if (op >= 0x20 && op < 0x40) {
            if (l < 5) break; int arr = 12 + ((op - 0x20) >> 3); u32 idx = read_be16(d + p + 1), v = read_be16(d + p + 3);
            u32 n = (v >> 12) + 1, src = s_abase[arr] + idx * s_astride[arr];
            if (ram_ok(src, n * 4)) for (u32 i = 0; i < n; i++) xf_write((v & 0xFFF) + i, read_be32(ram_ptr(src + i * 4)));
            p += 5;
        } else if (op == 0x40) {
            if (l < 9) break; u32 a = read_be32(d + p + 1), n = read_be32(d + p + 5);
            if (ram_ok(a, n)) { u32 u = run(ram_ptr(a), n); static int w; if (u < n && w++ < 10) rt_log("gx: display list %08X stopped at %X of %X", a, u, n); } else rt_log("gx: bad display list %08X+%X", a, n);
            p += 9;
        } else if (op == 0x61) { if (l < 5) break; bp_write(read_be32(d + p + 1)); p += 5; }
        else if (op >= 0x80 && op < 0xC0) {
            if (l < 3) break; u32 n = read_be16(d + p + 1); Layout L; layout(op & 7, &L);
            if (l < 3 + n * L.size) break;
            draw(op >> 3 & 7, op & 7, d + p + 3, n, &L); p += 3 + n * L.size;
        } else { static int w; if (w++ < 10) rt_log("gx: bad opcode %02X", op); p++; }
    }
    return p;
}

u32 gx_run(const u8* d, u32 len) { u64 t = __rdtsc(); if (s_px1) poke_flush(); u32 n = run(d, len); g_t_gx += __rdtsc() - t; return n; }

// ---- host interface ------------------------------------------------------------------------------
static int s_shown = -1;
int gx_init(void* hwnd) { tex_init(); s_cullmap = getenv("JN_CULL"); s_noacmp = getenv("JN_NOACMP") != NULL;
    s_v = malloc(MAXV * sizeof *s_v); s_i = malloc(MAXV * 6);
    for (int i = 0; i < 4; i++) { s_bp[0xF6 + i * 2] = 4; s_bp[0xF7 + i * 2] = 14; }
    return r_init(hwnd);
}
void gx_shutdown(void) { r_shutdown(); }
void gx_resize(void) { r_resize(); }
void gx_present(u32 xfb, int w, int h) {
    flush();
    static int cpu_tex = -1; static u32* px;
    s_shown = xfb ? tex_find_valid_copy(xfb) : -1;
    if (xfb && s_shown < 0 && w > 0 && w <= 720 && h > 0 && h <= 576 && ram_ok(xfb, (u32)(w * h * 2))) {
        // Drawn by the CPU (movies): convert the YUV display buffer.
        if (!px) px = malloc(720 * 576 * 4);
        const u8* s = ram_ptr(xfb);
        for (int i = 0; i < w * h; i += 2, s += 4) {
            int cb = s[1] - 128, cr = s[3] - 128;
            for (int k = 0; k < 2; k++) {
                int y = 298 * (s[k * 2] - 16), c[3] = {(y + 409 * cr + 128) >> 8, (y - 100 * cb - 208 * cr + 128) >> 8, (y + 516 * cb + 128) >> 8}; u32 o = 0xFF000000u;
                for (int j = 0; j < 3; j++) o |= (u32)(c[j] < 0 ? 0 : c[j] > 255 ? 255 : c[j]) << (j * 8);
                px[i + k] = o;
            }
        }
        if (cpu_tex > 0) r_tex_free(cpu_tex);
        const u32* l = px; s_shown = cpu_tex = r_tex_create(w, h, 1, &l);
    }
    r_present(s_shown, 4.0f / 3.0f);
    tex_new_frame();
}
void gx_capture(const char* path) { if (s_shown >= 0) r_capture(s_shown, path); }
u32 gx_peek(u32 a) { static int w; if (w++ < 5) rt_log("gx: EFB peek %08X", a); return (a >> 22 & 1) ? 0xFFFFFF : 0; }
void gx_stats(void) {
    if (g_verbose) for (int i = 0; i < s_nmode; i++) rt_log("  mode z=%02X blend=%04X cull=%u acmp=%06X vcd=%05X/%04X: %u draws, %u triangles", s_mode[i].z, s_mode[i].blend, s_mode[i].gen, s_mode[i].acmp, s_mode[i].vlo, s_mode[i].vhi, s_mode[i].draws, s_mode[i].idx);
    rt_log("gx: %llu primitives, %llu vertices, %llu draws, %u copies", s_prims, s_verts, s_draws, s_copies); }
