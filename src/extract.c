// --extract-textures: writes every texture in the game's own data files as <id>.tex (see gx_texture.c), for upscaling.
// Kalisto's .DGC/.DPC files are lists of records: size, class, name, contents. A bitmap's contents are its name again,
// width, height, two words of format, then pixels as the GameCube wants them and 512 bytes of palette (in 1024).
#include "runtime.h"
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <direct.h>
#include <string.h>
#define BITMAP 0x1895992Au
void tex_export(const char* dir, const u8* raw, int w, int h, int f, const u8* tl, int tf);
u32 tex_size(int w, int h, int f);
static int s_found, s_other;

static void bitmap(const char* out, const u8* p, const u8* end) {
    u32 w = read_be32(p + 12), h = read_be32(p + 16), n = w * h; const u8* d = p + 30; int kind = p[24] << 8 | p[25], third = p[26];
    if (!w || !h || w > 1024 || h > 1024) { s_other++; return; }
    u32 need = kind == 0x0C00 ? n * 4 : kind == 0x0807 ? n * 2 : kind == 0x0101 ? n / 2 + 32 : n + 512;
    if (kind == 0x0D00) need = 0;
    if (d + need > end) { s_other++; return; }
    s_found++;
    if (kind == 0x0C00) tex_export(out, d, w, h, 6, NULL, 0);
    else if (kind == 0x0807) tex_export(out, d, w, h, 4, NULL, 0);
    else if (kind == 0x0101) tex_export(out, d, w, h, 8, d + n / 2, third == 1 ? 2 : 1);
    else if ((kind == 0x0202 || kind == 0x0200) && third != 3) tex_export(out, d, w, h, 9, d + n, third == 1 ? 2 : 1);
    else { s_found--; s_other++; }     // whole-screen pictures, and a few small ones stored in another order
}
static void file(const char* out, const char* path) {
    FILE* f = fopen(path, "rb"); if (!f) return;
    fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f); u8* b = malloc(n > 0 ? n : 1);
    if (b && fread(b, 1, n, f) == (size_t)n) for (long i = 4; i + 34 < n; i++) if (b[i] == 0x18 && read_be32(b + i) == BITMAP && read_be32(b + i + 4) == read_be32(b + i + 8)) bitmap(out, b + i, b + n);
    free(b); fclose(f);
}
// Attack of the Twonkies keeps its files in .pak archives: a header, a list of (name, offset, size), the names. Textures are
// .dds files with the bytes of each number the GameCube's way round, and a palette of 256 at the very end.
static u32 le32(const u8* p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static u32 x5(u32 v) { return v << 3 | v >> 2; }
static u32 x6(u32 v) { return v << 2 | v >> 4; }
static u32 from565(u32 v) { return x5(v >> 11) | x6(v >> 5 & 63) << 8 | x5(v & 31) << 16 | 0xFF000000u; }
static u32 from5a3(u32 v) {
    if (v & 0x8000) return x5(v >> 10 & 31) | x5(v >> 5 & 31) << 8 | x5(v & 31) << 16 | 0xFF000000u;
    u32 a = v >> 12 & 7; return (v >> 8 & 15) * 17 | (v >> 4 & 15) * 17 << 8 | (v & 15) * 17 << 16 | (a << 5 | a << 2 | a >> 1) << 24;
}
static void dxt1(const u8* s, int w, int h, u32* o) {
    for (int y = 0; y < h; y += 4) for (int x = 0; x < w; x += 4, s += 8) {
        u32 a = s[0] | s[1] << 8, b = s[2] | s[3] << 8, c[4] = {from565(a), from565(b), 0, 0}, bits = le32(s + 4);
        for (int i = 0; i < 24; i += 8) {      // as the console mixes them
            u32 p = c[0] >> i & 255, q = c[1] >> i & 255;
            c[2] |= (a > b ? (p * 5 + q * 3) >> 3 : (p + q) >> 1) << i; c[3] |= (a > b ? (p * 3 + q * 5) >> 3 : (p + q) >> 1) << i;
        }
        c[2] |= 0xFF000000u; if (a > b) c[3] |= 0xFF000000u;
        for (int i = 0; i < 16; i++) if (y + i / 4 < h && x + i % 4 < w) o[(y + i / 4) * w + x + i % 4] = c[bits >> (i * 2) & 3];
    }
}
u32* dds_pixels(const u8* d, u32 size, u32* pw, u32* ph) {      // as the console sees them; to be freed. NULL: not a kind that is known
    u32 h = le32(d + 12), w = le32(d + 16), kind = le32(d + 80), bits = le32(d + 88), n = w * h; const u8* s = d + 128; const u8* pal = d + size - 512;
    if (size < 129 || !w || !h || w > 1024 || h > 1024) return NULL;
    int packed = !memcmp(d + 84, "DXT1", 4); u32 need = packed ? n / 2 : n * bits / 8 + (kind == 0x60 || kind == 0x61 ? 512 : 0);
    if ((!packed && !bits) || size < 128 + need) return NULL;
    u32* o = malloc((size_t)n * 4 + 256); if (!o) return NULL;
    if (packed) dxt1(s, w, h, o);
    else for (u32 i = 0; i < n; i++) switch (kind << 8 | bits) {
        case 0x4120: o[i] = s[i * 4 + 1] | s[i * 4 + 2] << 8 | s[i * 4 + 3] << 16 | (u32)s[i * 4] << 24; break;
        case 0x4110: o[i] = from5a3(read_be16(s + i * 2)); break;
        case 0x4010: o[i] = from565(read_be16(s + i * 2)); break;
        case 0x6108: o[i] = from5a3(read_be16(pal + s[i] * 2)); break;
        case 0x6008: o[i] = from565(read_be16(pal + s[i] * 2)); break;
        case 0x2000110: o[i] = s[i * 2 + 1] * 0x010101u | (u32)s[i * 2] << 24; break;
        case 0x2000008: o[i] = s[i] * 0x01010101u; break;
        default: free(o); return NULL;
    }
    *pw = w; *ph = h; return o;
}
static void dds(const char* out, const u8* d, u32 size) {
    u32 w, h, *o = dds_pixels(d, size, &w, &h); if (!o) { s_other++; return; } s_found++; tex_export(out, (const u8*)o, w, h, -1, NULL, 0); free(o);
}
static void pak(const char* out, const char* path) {
    FILE* f = fopen(path, "rb"); if (!f) return; u8 hd[24], e[12]; u32 n = fread(hd, 1, 24, f) == 24 ? read_be32(hd + 20) : 0;
    for (u32 i = 0; i < n && i < 100000; i++) {
        if (fseek(f, 24 + i * 12, SEEK_SET) || fread(e, 1, 12, f) != 12) break;
        u32 at = read_be32(e + 4), size = read_be32(e + 8); u8 m[4]; if (size < 129 || size > 0x1000000) continue;
        if (fseek(f, at, SEEK_SET) || fread(m, 1, 4, f) != 4 || memcmp(m, "DDS ", 4)) continue;
        u8* b = malloc(size); if (b && !fseek(f, at, SEEK_SET) && fread(b, 1, size, f) == size) dds(out, b, size); free(b);
    }
    fclose(f);
}
static void walk(const char* out, const char* dir) {
    char p[600]; snprintf(p, sizeof p, "%s/*", dir); WIN32_FIND_DATAA d; HANDLE h = FindFirstFileA(p, &d); if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (d.cFileName[0] == '.') continue;
        snprintf(p, sizeof p, "%s/%s", dir, d.cFileName); const char* e = strrchr(d.cFileName, '.');
        if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) walk(out, p); else if (e && (!_stricmp(e, ".DGC") || !_stricmp(e, ".DPC"))) file(out, p); else if (e && !_stricmp(e, ".pak")) pak(out, p);
    } while (FindNextFileA(h, &d));
    FindClose(h);
}
int extract_textures(const char* disc, const char* out) {
    char p[600]; snprintf(p, sizeof p, "%s/files", disc); _mkdir(out); walk(out, p);
    rt_log("textures: %d read, %d skipped", s_found, s_other); return s_found ? 0 : 1;
}
