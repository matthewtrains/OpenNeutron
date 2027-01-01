// AX mixer: performs the work of the SDK's audio DSP program on the host.
#include "runtime.h"
#include <string.h>

#define N 160                       // samples per 5 ms frame at 32 kHz
enum { ML, MR, MS, AL, AR, AS, BL, BR, BS, NBUF };
static s32 s_b[NBUF][N];
static u32 s_pb;

static u16 rd(u32 a) { return ram_ok(a, 2) ? read_be16(ram_ptr(a)) : 0; }
static u32 rd32(u32 a) { return ram_ok(a, 4) ? read_be32(ram_ptr(a)) : 0; }
static void wr32(u32 a, u32 v) { if (ram_ok(a, 4)) write_be32(ram_ptr(a), v); }
static s16 clamp16(s32 v) { return (s16)(v < -32768 ? -32768 : v > 32767 ? 32767 : v); }

// Parameter block layout, in 16-bit words
enum {
    P_NEXT = 0, P_SRCTYPE = 4, P_MIXCTRL = 6, P_STATE = 7, P_TYPE = 8, P_MIX = 9, P_ITD = 27, P_UPD = 34, P_DPOP = 41, P_VE = 50,
    P_ADDR = 55, P_ADPCM = 63, P_SRC = 83, P_LOOP = 90, P_WORDS = 96
};

typedef struct { u16* p; u32 cur, end, loop; int fmt, looping; s32 y1, y2; } Voice;
static u8 aram(u32 a) { return g_aram[a & (ARAM_SIZE - 1)]; }

static s16 next_sample(Voice* v) {
    u16* p = v->p; s32 s;
    if (!p[P_STATE]) return 0;
    if (v->fmt == 0) {              // ADPCM, nibble addressed, 16-nibble frames
        if ((v->cur & 15) == 0) { p[P_ADPCM + 17] = aram(v->cur >> 1); v->cur += 2; }
        u8 b = aram(v->cur >> 1); int n = (v->cur & 1) ? b & 15 : b >> 4; if (n > 7) n -= 16;
        int ps = p[P_ADPCM + 17], ci = ps >> 4 & 7; s16 c1 = (s16)p[P_ADPCM + ci * 2], c2 = (s16)p[P_ADPCM + ci * 2 + 1];
        s = clamp16((((n << (ps & 15)) << 11) + 1024 + c1 * v->y1 + c2 * v->y2) >> 11);
    } else if (v->fmt == 0x0A) s = (s16)(aram(v->cur * 2) << 8 | aram(v->cur * 2 + 1));
    else s = (s16)(aram(v->cur) << 8);
    v->y2 = v->y1; v->y1 = s;
    if (v->cur == v->end) {
        if (v->looping) {
            v->cur = v->loop;
            if (v->fmt == 0) {
                p[P_ADPCM + 17] = p[P_LOOP];
                if (p[P_TYPE] == 0) { v->y1 = (s16)p[P_LOOP + 1]; v->y2 = (s16)p[P_LOOP + 2]; }
            }
        } else { p[P_STATE] = 0; }
    } else v->cur++;
    return (s16)s;
}

static void voice(u16* p, u32 addr) {
    (void)addr;
    static const u8 dest[9] = {ML, MR, AL, AR, BL, BR, BS, MS, AS};
    static const u8 dpop[9] = {0, 3, 1, 4, 2, 5, 8, 6, 7};
    u32 upd = (u32)p[P_UPD + 5] << 16 | p[P_UPD + 6];
    for (int ms = 0; ms < 5; ms++) {
        for (int k = 0; k < p[P_UPD + ms]; k++, upd += 4) { u16 off = rd(upd); if (off < P_WORDS) p[off] = rd(upd + 2); }
        if (!p[P_STATE]) continue;
        Voice v = {p, (u32)p[P_ADDR + 6] << 16 | p[P_ADDR + 7], (u32)p[P_ADDR + 4] << 16 | p[P_ADDR + 5], (u32)p[P_ADDR + 2] << 16 | p[P_ADDR + 3],
                   p[P_ADDR + 1], p[P_ADDR], (s16)p[P_ADPCM + 18], (s16)p[P_ADPCM + 19]};
        u32 ratio = (u32)p[P_SRC] << 16 | p[P_SRC + 1], frac = p[P_SRC + 2]; s16 h[4];
        if (p[P_SRCTYPE] == 2) ratio = 0x10000;
        for (int i = 0; i < 4; i++) h[i] = (s16)p[P_SRC + 3 + i];
        u16 ctrl = p[P_MIXCTRL]; u32 on = 0x3;      // main left and right are always mixed
        if (ctrl & 1) on |= 0x0C; if (ctrl & 2) on |= 0x30;
        if (ctrl & 4) on |= 0x80 | ((ctrl & 1) ? 0x100 : 0) | ((ctrl & 2) ? 0x40 : 0);
        int say = v.fmt == 0 && speech_voice(&p[P_ADPCM]); s16 said[32];
        u16 ve = p[P_VE]; s16 vd = (s16)p[P_VE + 1]; s32 last[9] = {0};
        for (int i = 0; i < 32; i++) {
            frac += ratio;
            while (frac >= 0x10000) { h[0] = h[1]; h[1] = h[2]; h[2] = h[3]; h[3] = next_sample(&v); frac -= 0x10000; }
            s32 s;
            if (p[P_SRCTYPE] == 2) s = h[3];
            else {                  // 4-point interpolation in place of the DSP ROM filter
                float t = frac / 65536.0f, a = h[0], b = h[1], c = h[2], d = h[3];
                s = clamp16((s32)(b + 0.5f * t * (c - a + t * (2 * a - 5 * b + 4 * c - d + t * (3 * (b - c) + d - a)))));
            }
            s = (s * (s32)ve) >> 15; ve = (u16)(ve + vd); said[i] = (s16)s;
            for (int m = 0; m < 9; m++) if (on >> m & 1) {
                u16* mx = &p[P_MIX + m * 2]; s32 o = (s * (s32)mx[0]) >> 15;
                if (ctrl & 8) mx[0] = (u16)(mx[0] + mx[1]);
                s_b[dest[m]][ms * 32 + i] += o; last[m] = o;
            }
        }
        if (say) speech_sound(said, 32);
        for (int m = 0; m < 9; m++) p[P_DPOP + dpop[m]] = (u16)clamp16(last[m]);
        p[P_VE] = ve; p[P_ADDR + 6] = (u16)(v.cur >> 16); p[P_ADDR + 7] = (u16)v.cur;
        p[P_ADPCM + 18] = (u16)v.y1; p[P_ADPCM + 19] = (u16)v.y2; p[P_SRC + 2] = (u16)frac;
        for (int i = 0; i < 4; i++) p[P_SRC + 3 + i] = (u16)h[i];
    }
}
static void process(void) {
    u32 a = s_pb; u16 w[P_WORDS];
    for (int guard = 0; a && guard < 256 && ram_ok(a, P_WORDS * 2); guard++) {
        u8* r = ram_ptr(a); for (int i = 0; i < P_WORDS; i++) w[i] = read_be16(r + i * 2);
        u32 next = (u32)w[P_NEXT] << 16 | w[P_NEXT + 1];
        voice(w, a);
        for (int i = 4; i < P_WORDS; i++) write_be16(r + i * 2, w[i]);
        a = next;
    }
}
static void upload(u32 a, int first, int n) { for (int b = 0; b < n; b++) for (int i = 0; i < N; i++) wr32(a + (b * N + i) * 4, (u32)s_b[first + b][i]); }
static void addin(u32 a, int dst) { for (int i = 0; i < N; i++) s_b[dst][i] += (s32)rd32(a + i * 4); }

static void compress(u16 thr, u16 frames, u32 table) {
    static u32 pos; int over = 0;
    for (int i = 0; i < N && !over; i++) if (abs(s_b[ML][i]) > thr || abs(s_b[MR][i]) > thr) over = 1;
    if (over) table += pos == 0 ? 0 : N * 2, pos = frames;
    else if (pos) { pos--; table += N * 2 * (frames + 1 - pos); }
    else return;
    for (int i = 0; i < N; i++) { u16 c = rd(table + i * 2); s_b[ML][i] = (s32)(((s64)s_b[ML][i] * c) >> 15); s_b[MR][i] = (s32)(((s64)s_b[MR][i] * c) >> 15); }
}

void ax_run(u32 a) {
    #define W() (a += 2, rd(a - 2))
    #define A() (a += 4, rd32(a - 4))
    for (int guard = 0; guard < 200; guard++) {
        u16 c = W();
        switch (c) {
        case 0x00: {                // initial (pop-removal) levels for each bus
            u32 s = A(); static const u8 o[9] = {ML, MR, MS, AL, AR, AS, BL, BR, BS};
            for (int b = 0; b < 9; b++, s += 6) {
                s32 v = (s32)rd32(s), d = (s16)rd(s + 4);
                for (int i = 0; i < N; i++) { s_b[o[b]][i] = v; v += d; }
            }
            break; }
        case 0x01: { u32 s = A(); u16 vol = W(); W(); W(); for (int i = 0; i < N; i++) { s_b[ML][i] += (s32)(((s64)(s32)rd32(s + i * 4) * vol) >> 15); s_b[MR][i] += (s32)(((s64)(s32)rd32(s + (N + i) * 4) * vol) >> 15); } break; }
        case 0x02: s_pb = A(); break;
        case 0x03: process(); break;
        case 0x04: case 0x05: {     // aux send, then return from the previous frame
            u32 up = A(), dn = A(); upload(up, c == 4 ? AL : BL, 3);
            addin(dn, ML); addin(dn + N * 4, MR); addin(dn + N * 8, MS); break; }
        case 0x06: upload(A(), ML, 3); break;
        case 0x07: { u32 s = A(); for (int i = 0; i < N; i++) { s_b[ML][i] = s_b[MR][i] = (s32)rd32(s + i * 4); s_b[MS][i] = 0; } break; }
        case 0x08: a += 20; break;
        case 0x09: { u32 dn = A(); addin(dn, ML); addin(dn + N * 4, MR); addin(dn + N * 8, MS); break; }
        case 0x0A: A(); break;
        case 0x0B: case 0x0C: break;
        case 0x0D: a = A(); W(); break;
        case 0x0E: {
            u32 sur = A(), lr = A();
            for (int i = 0; i < N; i++) {
                wr32(sur + i * 4, (u32)s_b[MS][i]);
                if (ram_ok(lr + i * 4, 4)) { u8* o = ram_ptr(lr + i * 4); write_be16(o, (u16)clamp16(s_b[MR][i])); write_be16(o + 2, (u16)clamp16(s_b[ML][i])); }
            }
            break; }
        case 0x0F: return;
        case 0x10: { u32 up = A(), dn = A(); upload(up, BL, 2); addin(dn, ML); addin(dn + N * 4, MR); break; }
        case 0x11: { u32 s = A(); for (int i = 0; i < N; i++) { s32 v = (s32)rd32(s + i * 4); s_b[ML][i] = -v; s_b[MR][i] = v; s_b[MS][i] = 0; } break; }
        case 0x12: { u16 t = W(), f = W(); compress(t, f, A()); break; }
        case 0x13: { u32 x[6]; for (int i = 0; i < 6; i++) x[i] = A(); upload(x[0], AL, 3); upload(x[1], BS, 1); addin(x[2], ML); addin(x[3], MR); addin(x[4], BL); addin(x[5], BR); break; }
        default: { static int w; if (w++ < 5) rt_log("ax: unknown command %04X", c); return; }
        }
    }
}
