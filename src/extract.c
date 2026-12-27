// --extract-textures: writes every texture in the game's own data files as <id>.tex (see gx_texture.c), for upscaling.
// Kalisto's .DGC/.DPC files are lists of records: size, class, name, contents. A bitmap's contents are its name again,
// width, height, two words of format, then pixels as the GameCube wants them and 512 bytes of palette (in 1024).
#include "runtime.h"
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <direct.h>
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
static void walk(const char* out, const char* dir) {
    char p[600]; snprintf(p, sizeof p, "%s/*", dir); WIN32_FIND_DATAA d; HANDLE h = FindFirstFileA(p, &d); if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (d.cFileName[0] == '.') continue;
        snprintf(p, sizeof p, "%s/%s", dir, d.cFileName); const char* e = strrchr(d.cFileName, '.');
        if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) walk(out, p); else if (e && (!_stricmp(e, ".DGC") || !_stricmp(e, ".DPC"))) file(out, p);
    } while (FindNextFileA(h, &d));
    FindClose(h);
}
int extract_textures(const char* disc, const char* out) {
    char p[600]; snprintf(p, sizeof p, "%s/files", disc); _mkdir(out); walk(out, p);
    rt_log("textures: %d read, %d skipped", s_found, s_other); return s_found ? 0 : 1;
}
