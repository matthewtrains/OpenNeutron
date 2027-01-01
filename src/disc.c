// Serves the extracted disc (sys/ and files/) as if it were the original image.
#include "runtime.h"
#include "game.h"
#include <stdio.h>
#include <stdlib.h>

typedef struct { u32 off, len; char path[260]; FILE* f; } Entry;
static Entry* s_ent; static u32 s_count;
static char s_root[512];
static u8* s_fst; static u32 s_fst_len, s_fst_off;
static u8 s_boot[0x440], s_bi2[0x2000];

static u8* slurp(const char* rel, u32* len) {
    char p[800]; snprintf(p, sizeof p, "%s/%s", s_root, rel);
    FILE* f = fopen(p, "rb");
    if (!f) { rt_log("error: missing %s", p); return NULL; }
    fseek(f, 0, SEEK_END); *len = (u32)ftell(f); fseek(f, 0, SEEK_SET);
    u8* d = malloc(*len + 1); fread(d, 1, *len, f); fclose(f); return d;
}

static int by_off(const void* a, const void* b) {
    u32 x = ((const Entry*)a)->off, y = ((const Entry*)b)->off; return x < y ? -1 : x > y;
}

int disc_open(const char* root) {
    u32 n; snprintf(s_root, sizeof s_root, "%s", root);
    u8* d = slurp("sys/boot.bin", &n); if (!d) return 0;
    memcpy(s_boot, d, n < sizeof s_boot ? n : sizeof s_boot); free(d);
    d = slurp("sys/bi2.bin", &n); if (!d) return 0;
    memcpy(s_bi2, d, n < sizeof s_bi2 ? n : sizeof s_bi2); free(d);
    if (memcmp(s_boot, GAME_ID, 6)) { rt_log("error: this build is for %s, the disc is %.6s", GAME_ID, s_boot); return 0; }
    s_fst = slurp("sys/fst.bin", &s_fst_len); if (!s_fst) return 0;
    s_fst_off = read_be32(s_boot + 0x424);
    u32 total = read_be32(s_fst + 8);
    const char* names = (const char*)s_fst + total * 12;
    s_ent = calloc(total, sizeof *s_ent);
    u32 dir_end[32]; char dir[32][260]; int depth = 0;
    dir_end[0] = total; dir[0][0] = 0;
    for (u32 i = 1; i < total; i++) {
        while (depth && i >= dir_end[depth]) depth--;
        const u8* e = s_fst + i * 12;
        const char* nm = names + (read_be32(e) & 0xFFFFFF);
        if (e[0]) {
            if (depth >= 31) return 0;
            snprintf(dir[depth + 1], 260, "%s%s/", dir[depth], nm);
            dir_end[++depth] = read_be32(e + 8);
        } else {
            Entry* o = &s_ent[s_count++];
            o->off = read_be32(e + 4); o->len = read_be32(e + 8);
            snprintf(o->path, sizeof o->path, "%s%s", dir[depth], nm);
        }
    }
    qsort(s_ent, s_count, sizeof *s_ent, by_off);
    rt_log("disc: %u files", s_count);
    return 1;
}

static void overlay(u32 off, u8* dst, u32 len, const u8* src, u32 soff, u32 slen) {
    u32 a = off > soff ? off : soff, b = off + len < soff + slen ? off + len : soff + slen;
    if (a < b) memcpy(dst + (a - off), src + (a - soff), b - a);
}

const char* disc_root(void) { return s_root; }
int disc_find(const char* path, u32* off, u32* len) {
    for (u32 i = 0; i < s_count; i++) if (!_stricmp(s_ent[i].path, path)) { *off = s_ent[i].off; *len = s_ent[i].len; return 1; }
    return 0;
}

int disc_read(u32 off, u8* dst, u32 len) {
    memset(dst, 0, len);
    overlay(off, dst, len, s_boot, 0, sizeof s_boot);
    overlay(off, dst, len, s_bi2, 0x440, sizeof s_bi2);
    overlay(off, dst, len, s_fst, s_fst_off, s_fst_len);
    u32 lo = 0, hi = s_count;
    while (lo < hi) { u32 m = (lo + hi) / 2; if (s_ent[m].off + s_ent[m].len <= off) lo = m + 1; else hi = m; }
    for (; lo < s_count && s_ent[lo].off < off + len; lo++) {
        Entry* e = &s_ent[lo];
        u32 a = off > e->off ? off : e->off, b = off + len < e->off + e->len ? off + len : e->off + e->len;
        if (a >= b) continue;
        if (!e->f) {
            char p[800]; snprintf(p, sizeof p, "%s/files/%s", s_root, e->path);
            e->f = fopen(p, "rb");
            if (!e->f) { rt_log("error: cannot open %s", p); return 0; }
            if (g_verbose) rt_log("disc: open %s", e->path);
        }
        boot_file(e->path); outside_file(e->path);
        movie_opened(e->path, a - e->off);
        _fseeki64(e->f, a - e->off, SEEK_SET);
        if (fread(dst + (a - off), 1, b - a, e->f) != b - a) return 0;
        hints_read(e->path, a - e->off, dst + (a - off), b - a);
    }
    return 1;
}

// Does the apploader's job: loads the DOL, FST and boot info. Returns the entry point.
u32 disc_boot(void) {
    u32 n; u8* d = slurp("sys/main.dol", &n); if (!d) return 0;
    for (int i = 0; i < 18; i++) {
        u32 o = read_be32(d + i * 4), a = read_be32(d + 0x48 + i * 4), s = read_be32(d + 0x90 + i * 4);
        if (!s) continue;
        if (o + s > n || !ram_ok(a, s)) { rt_log("error: bad DOL section"); return 0; }
        memcpy(ram_ptr(a), d + o, s);
    }
    u32 entry = read_be32(d + 0xE0); free(d);
    u32 fst = (0x81800000u - s_fst_len) & ~31u, bi2 = fst - 0x2000;
    memcpy(ram_ptr(fst), s_fst, s_fst_len);
    memcpy(ram_ptr(bi2), s_bi2, 0x2000);
    memcpy(ram_ptr(0), s_boot, 0x20);
    struct { u32 a, v; } low[] = {
        {0x20, 0x0D15EA5E}, {0x24, 1}, {0x28, GC_MAIN_RAM_SIZE}, {0x2C, 3}, {0x34, bi2},
        {0x38, fst}, {0x3C, s_fst_len}, {0xCC, 0}, {0xD0, ARAM_SIZE}, {0xEC, bi2}, {0xF0, GC_MAIN_RAM_SIZE},
        {0xF4, bi2}, {0xF8, 162000000}, {0xFC, 486000000},
    };
    for (int i = 0; i < (int)(sizeof low / sizeof *low); i++) write_be32(ram_ptr(low[i].a), low[i].v);
    return entry;
}
