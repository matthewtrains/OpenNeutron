#include "runtime.h"
int gx_init(void* h) { (void)h; return 1; }
void gx_shutdown(void) {}
u32 gx_peek(u32 a) { (void)a; return 0; }
void gx_capture(const char* p) { (void)p; }
void gx_resize(void) {}
void gx_present(u32 a, int w, int h) { (void)a; (void)w; (void)h; }
static u64 s_prims, s_verts; static u32 s_vcd[2], s_vat[8][3];
// Minimal stream walker: enough to keep in sync and answer draw-done.
static int comp(int f) { static const int s[8] = {1, 1, 2, 2, 4, 4, 4, 4}; return s[f]; }
static int vsize(int a) {
    u32 lo = s_vcd[0], hi = s_vcd[1], A = s_vat[a][0], B = s_vat[a][1], C = s_vat[a][2]; int n = 0;
    for (int i = 0; i < 9; i++) n += lo >> i & 1;
    int m = lo >> 9 & 3; if (m == 1) n += comp(A >> 1 & 7) * ((A & 1) ? 3 : 2); else if (m) n += m - 1;
    m = lo >> 11 & 3; if (m == 1) n += comp(A >> 10 & 7) * ((A >> 9 & 1) ? 9 : 3); else if (m) n += (m - 1) * ((A >> 9 & 1) && (A >> 31) ? 3 : 1);
    static const int cs[8] = {2, 3, 4, 2, 3, 4, 4, 4};
    for (int i = 0; i < 2; i++) { m = lo >> (13 + 2 * i) & 3; if (m == 1) n += cs[A >> (14 + 4 * i) & 7]; else if (m) n += m - 1; }
    for (int i = 0; i < 8; i++) {
        m = hi >> (2 * i) & 3; if (!m) continue;
        u32 cnt, fmt;
        if (i == 0) { cnt = A >> 21 & 1; fmt = A >> 22 & 7; }
        else if (i < 4) { cnt = B >> ((i - 1) * 9) & 1; fmt = B >> ((i - 1) * 9 + 1) & 7; }
        else if (i == 4) { cnt = B >> 27 & 1; fmt = B >> 28 & 7; }
        else { cnt = C >> (5 + (i - 5) * 9) & 1; fmt = C >> (6 + (i - 5) * 9) & 7; }
        n += m == 1 ? comp(fmt) * (cnt ? 2 : 1) : m - 1;
    }
    return n;
}
u32 gx_run(const u8* d, u32 len) {
    u32 p = 0;
    while (p < len) {
        u8 op = d[p]; u32 l = len - p;
        if (op == 0 || op == 0x48) { p++; continue; }
        if (op == 0x08) {
            if (l < 6) break; u8 r = d[p + 1]; u32 v = read_be32(d + p + 2);
            if (r == 0x50) s_vcd[0] = v; else if (r == 0x60) s_vcd[1] = v;
            else if (r >= 0x70 && r < 0xA0) s_vat[r & 7][(r >> 4) - 7] = v;
            p += 6;
        } else if (op == 0x10) { if (l < 5) break; u32 n = (read_be16(d + p + 1) & 15) + 1; if (l < 5 + n * 4) break; p += 5 + n * 4; }
        else if (op >= 0x20 && op < 0x40) { if (l < 5) break; p += 5; }
        else if (op == 0x40) { if (l < 9) break; u32 a = read_be32(d + p + 1), n = read_be32(d + p + 5); if (ram_ok(a, n)) gx_run(ram_ptr(a), n); p += 9; }
        else if (op == 0x61) {
            if (l < 5) break; u32 v = read_be32(d + p + 1);
            if (v >> 24 == 0x45 && (v & 2)) pe_signal_finish();
            if (v >> 24 == 0x47) pe_signal_token((u16)v, 0);
            if (v >> 24 == 0x48) pe_signal_token((u16)v, 1);
            p += 5;
        } else if (op >= 0x80 && op < 0xC0) {
            if (l < 3) break; u32 n = read_be16(d + p + 1), s = vsize(op & 7); if (l < 3 + n * s) break;
            s_prims++; s_verts += n; p += 3 + n * s;
        } else { static int w; if (w++ < 10) rt_log("gx: bad opcode %02X", op); p++; }
    }
    return p;
}
void gx_stats(void) { rt_log("gx: %llu primitives, %llu vertices", s_prims, s_verts); }
void gx_poke(u32 a, u32 v) { (void)a; (void)v; }
