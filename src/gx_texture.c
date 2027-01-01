// Texture decoding and caching. Copies made from the framebuffer stay on the GPU and are
// matched by address while the guest memory underneath them is unchanged.
#include "gx_internal.h"
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct { u32 addr, bytes, key; u64 hash, tlhash; int id, w, h, levels, icons; u32 frame, gen; } Tex;     // icons: 1 + the device its button pictures are for
typedef struct { u32 addr, bytes; u64 hash; int id; u32 frame, gen; } Copy;
#define NTEX 2048
#define NCOPY 96
static Tex s_tex[NTEX]; static Copy s_copy[NCOPY]; static int s_ncopy;
static u8 s_tmem[0x100000]; static u32 s_frame = 1, s_gen = 1;
static const u8 BW[16] = {8, 8, 8, 4, 4, 4, 4, 8, 8, 8, 4, 8, 8, 8, 8, 8}, BH[16] = {8, 4, 4, 4, 4, 4, 4, 4, 8, 4, 4, 4, 4, 4, 8, 4};
static const u8 BB[16] = {32, 32, 32, 32, 32, 32, 64, 32, 32, 32, 32, 32, 32, 32, 32, 32};

u32 tex_size(int w, int h, int f) { return (u32)((w + BW[f] - 1) / BW[f]) * ((h + BH[f] - 1) / BH[f]) * BB[f]; }
static u64 hash(const u8* p, u32 n) {
    u64 h = 0x9E3779B97F4A7C15ull ^ n; u32 i = 0;
    for (; i + 8 <= n; i += 8) { u64 v; memcpy(&v, p + i, 8); h = (h ^ v) * 0xFF51AFD7ED558CCDull; h ^= h >> 32; }
    return h;
}
void tex_new_frame(void) {
    s_frame++; s_gen++;
    if (s_frame % 64 == 0) for (int i = 0; i < NTEX; i++) if (s_tex[i].bytes && s_frame - s_tex[i].frame > 1800 && r_tex_sharp(s_tex[i].id)) { r_tex_free(s_tex[i].id); s_tex[i] = (Tex){0}; }
}
void tex_invalidate(void) { s_gen++; }
void tex_load_tlut(u32 a, u32 t, u32 n) { t += 0x80000; if (ram_ok(a, n) && t + n <= sizeof s_tmem) memcpy(s_tmem + t, ram_ptr(a), n); s_gen++; }

static u32 c565(u32 v) { u32 r = v >> 11, g = v >> 5 & 63, b = v & 31; return (r << 3 | r >> 2) | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2) << 16 | 0xFF000000u; }
static u32 c5a3(u32 v) {
    if (v & 0x8000) { u32 r = v >> 10 & 31, g = v >> 5 & 31, b = v & 31; return (r << 3 | r >> 2) | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2) << 16 | 0xFF000000u; }
    u32 a = v >> 12 & 7; return (v >> 8 & 15) * 17 | (v >> 4 & 15) * 17 << 8 | (v & 15) * 17 << 16 | (a << 5 | a << 2 | a >> 1) << 24;
}
static u32 pal(const u8* tl, u32 i, int f) {
    u32 v = read_be16(tl + i * 2);
    return f == 0 ? (v & 255) * 0x010101u | (v >> 8) << 24 : f == 1 ? c565(v) : c5a3(v);
}
static void cmpr(const u8* s, u32 o[16]) {
    u32 a = read_be16(s), b = read_be16(s + 2), c[4], bits = read_be32(s + 4); c[0] = c565(a); c[1] = c565(b); c[2] = c[3] = 0;
    for (int i = 0; i < 3; i++) {
        u32 x = c[0] >> (i * 8) & 255, y = c[1] >> (i * 8) & 255;
        if (a > b) { c[2] |= ((x * 5 + y * 3) >> 3) << (i * 8); c[3] |= ((x * 3 + y * 5) >> 3) << (i * 8); }
        else { c[2] |= ((x + y) >> 1) << (i * 8); c[3] |= ((x + y) >> 1) << (i * 8); }
    }
    c[2] |= 0xFF000000u; if (a > b) c[3] |= 0xFF000000u;
    for (int i = 0; i < 16; i++) o[i] = c[bits >> (30 - i * 2) & 3];
}
static void decode(const u8* s, int w, int h, int f, const u8* tl, int tf, u32* o) {
    int bw = BW[f], bh = BH[f];
    for (int by = 0; by < h; by += bh) for (int bx = 0; bx < w; bx += bw, s += BB[f]) {
        u32 blk[64];
        switch (f) {
        case 0: for (int i = 0; i < 64; i++) blk[i] = (s[i >> 1] >> ((i & 1) ? 0 : 4) & 15) * 0x11111111u; break;
        case 1: for (int i = 0; i < 32; i++) blk[i] = s[i] * 0x01010101u; break;
        case 2: for (int i = 0; i < 32; i++) blk[i] = (s[i] & 15) * 0x111111u | (u32)(s[i] >> 4) * 17 << 24; break;
        case 3: for (int i = 0; i < 16; i++) blk[i] = s[i * 2 + 1] * 0x010101u | (u32)s[i * 2] << 24; break;
        case 4: for (int i = 0; i < 16; i++) blk[i] = c565(read_be16(s + i * 2)); break;
        case 5: for (int i = 0; i < 16; i++) blk[i] = c5a3(read_be16(s + i * 2)); break;
        case 6: for (int i = 0; i < 16; i++) blk[i] = s[i * 2 + 1] | s[32 + i * 2] << 8 | s[33 + i * 2] << 16 | (u32)s[i * 2] << 24; break;
        case 8: for (int i = 0; i < 64; i++) blk[i] = pal(tl, s[i >> 1] >> ((i & 1) ? 0 : 4) & 15, tf); break;
        case 9: for (int i = 0; i < 32; i++) blk[i] = pal(tl, s[i], tf); break;
        case 10: for (int i = 0; i < 16; i++) blk[i] = pal(tl, read_be16(s + i * 2) & 0x3FFF, tf); break;
        case 14: for (int q = 0; q < 4; q++) { u32 t[16]; cmpr(s + q * 8, t); for (int i = 0; i < 16; i++) blk[((q >> 1) * 4 + (i >> 2)) * 8 + (q & 1) * 4 + (i & 3)] = t[i]; } break;
        default: memset(blk, 0xFF, sizeof blk);
        }
        for (int y = 0; y < bh && by + y < h; y++) for (int x = 0; x < bw && bx + x < w; x++) o[(by + y) * w + bx + x] = blk[y * bw + x];
    }
}

void tex_register_copy(u32 addr, u32 bytes, int id) {
    int k = -1; u32 oldest = ~0u; int ok = 0;
    addr &= 0x01FFFFFF;
    for (int i = 0; i < s_ncopy; i++) if (s_copy[i].addr == addr) k = i;
    if (k < 0 && s_ncopy < NCOPY) k = s_ncopy++;
    if (k < 0) for (int i = 0; i < NCOPY; i++) if (s_copy[i].frame < oldest) { oldest = s_copy[i].frame; k = i; }
    Copy* c = &s_copy[k];
    if (c->bytes && c->id != id) r_tex_free(c->id);
    ok = ram_ok(addr, bytes);
    *c = (Copy){addr, bytes, ok ? hash(ram_ptr(addr), bytes) : 0, id, s_frame, ++s_gen};
}
int tex_find_copy(u32 addr) {
    addr &= 0x01FFFFFF;
    for (int i = 0; i < s_ncopy; i++) if (s_copy[i].addr == addr) return s_copy[i].id;
    return -1;
}

static int copy_valid(Copy* c) {
    if (c->gen != s_gen) { if (!ram_ok(c->addr, c->bytes) || hash(ram_ptr(c->addr), c->bytes) != c->hash) return 0; c->gen = s_gen; }
    c->frame = s_frame; return 1;
}
int tex_find_valid_copy(u32 addr) {
    addr &= 0x01FFFFFF;
    for (int i = 0; i < s_ncopy; i++) if (s_copy[i].addr == addr && copy_valid(&s_copy[i])) return s_copy[i].id;
    return -1;
}

// Sharper copies of the game's textures, made from the player's disc. A texture is known by its size and decoded
// pixels: <16 hex digits>.tex holds "ONTX", width, height, level count, then every level as RGBA.
// JN_TEXDUMP=dir writes the game's own textures in the same format.
static const char *s_pack, *s_dump; static u64* s_have; static int s_nhave;
static int by_value(const void* a, const void* b) { u64 x = *(const u64*)a, y = *(const u64*)b; return x < y ? -1 : x > y; }
static void list_pack(void) {      // what there is, so that nothing is looked up on disk in vain
    char p[600]; snprintf(p, sizeof p, "%s/*.tex", s_pack); WIN32_FIND_DATAA d; HANDLE h = FindFirstFileA(p, &d); int cap = 0;
    if (h == INVALID_HANDLE_VALUE) { rt_log("textures: none in %s", s_pack); s_pack = NULL; return; }
    do {
        if (s_nhave == cap) { u64* n = realloc(s_have, (size_t)(cap = cap ? cap * 2 : 1024) * 8); if (!n) break; s_have = n; }
        s_have[s_nhave++] = strtoull(d.cFileName, NULL, 16);
    } while (FindNextFileA(h, &d));
    FindClose(h); qsort(s_have, s_nhave, 8, by_value); rt_log("textures: %d sharper ones", s_nhave);
}
void tex_init(void) { s_pack = getenv("JN_TEXTURES"); s_dump = getenv("JN_TEXDUMP"); if (s_pack && !*s_pack) s_pack = NULL; if (s_dump && !*s_dump) s_dump = NULL; if (s_pack) list_pack(); movie_init(); }
static u64 picture_hash(const u32* px, int w, int h) { return hash((const u8*)px, (u32)w * h * 4) ^ ((u64)w << 16 | (u64)h); }
static void dump_picture(u64 id, const u32* px, int w, int h) {
    char p[600]; snprintf(p, sizeof p, "%s/%016llx.tex", s_dump, (unsigned long long)id);
    FILE* f = fopen(p, "rb"); if (f) { fclose(f); return; }
    if (!(f = fopen(p, "wb"))) return;
    u32 hd[4] = {0x58544E4F, (u32)w, (u32)h, 1}; fwrite(hd, 4, 4, f); fwrite(px, 4, (size_t)w * h, f); fclose(f);
}
u32* buttons_replace(const u32* px, int w, int h, u64 id, const u32* sharp, int sw, int sh, int* ow, int* oh);
static int with_buttons(u32* d, int w, int h) {    // -> texture, with smaller levels made here
    const u32* lv[4] = {d}; int n = 1;
    for (int a = w, b = h; n < 4 && a > 8 && b > 8; n++) {
        const u32* s = lv[n - 1]; int A = a / 2, B = b / 2; u32* t = malloc((size_t)A * B * 4); if (!t) break;
        for (int y = 0; y < B; y++) for (int x = 0; x < A; x++) {
            u32 p[4] = {s[y * 2 * a + x * 2], s[y * 2 * a + x * 2 + 1], s[(y * 2 + 1) * a + x * 2], s[(y * 2 + 1) * a + x * 2 + 1]}, c[3] = {0}, m = 0, o = 0;
            for (int i = 0; i < 4; i++) { u32 k = p[i] >> 24; o += k; k = k * 64 + 1; m += k; for (int q = 0; q < 3; q++) c[q] += k * (p[i] >> (q * 8) & 255); }
            t[y * A + x] = c[0] / m | c[1] / m << 8 | c[2] / m << 16 | (o + 2) / 4 << 24;
        }
        lv[n] = t; a = A; b = B;
    }
    int r = r_tex_create(w, h, n, lv); if (r) r_tex_set_sharp(r); for (int i = 1; i < n; i++) free((void*)lv[i]); return r;
}
static int load_sharper(u64 id, int w, int h, const u32* px, int* icons) {   // -> texture, or 0 when there is no usable copy
    if (!bsearch(&id, s_have, s_nhave, 8, by_value)) return 0;
    char p[600]; snprintf(p, sizeof p, "%s/%016llx.tex", s_pack, (unsigned long long)id);
    FILE* f = fopen(p, "rb"); if (!f) return 0;
    u32 hd[4]; int r = 0;
    if (fread(hd, 4, 4, f) == 4 && hd[0] == 0x58544E4F && hd[1] >= (u32)w && hd[1] <= 8192 && hd[2] >= (u32)h && hd[2] <= 8192 && hd[3] >= 1 && hd[3] <= 14) {
        size_t n = 0; for (u32 i = 0; i < hd[3]; i++) n += (size_t)(hd[1] >> i ? hd[1] >> i : 1) * (hd[2] >> i ? hd[2] >> i : 1);
        u32* d = malloc(n * 4); const u32* lv[14];
        if (d && fread(d, 4, n, f) == n) {
            n = 0; for (u32 i = 0; i < hd[3]; i++) { lv[i] = d + n; n += (size_t)(hd[1] >> i ? hd[1] >> i : 1) * (hd[2] >> i ? hd[2] >> i : 1); }
            int bw, bh; u32* b = buttons_replace(px, w, h, id, d, (int)hd[1], (int)hd[2], &bw, &bh);
            if (b) { r = with_buttons(b, bw, bh); free(b); *icons = 1; }
            else { r = r_tex_create((int)hd[1], (int)hd[2], (int)hd[3], lv); if (r) r_tex_set_sharp(r); }
        }
        free(d);
    }
    fclose(f); return r;
}

// The sharper copy of a picture from a folder that is not the game's own. -> texture, or 0
int tex_from_folder(const char* dir, const u32* px, int w, int h) {
    char p[600]; snprintf(p, sizeof p, "%s/%016llx.tex", dir, (unsigned long long)picture_hash(px, w, h)); FILE* f = fopen(p, "rb"); if (!f) return 0;
    u32 hd[4], *d = NULL; int r = 0; const u32* lv[14]; size_t n = 0;
    if (fread(hd, 4, 4, f) == 4 && hd[0] == 0x58544E4F && hd[1] && hd[1] <= 8192 && hd[2] && hd[2] <= 8192 && hd[3] && hd[3] <= 14) {
        for (u32 i = 0; i < hd[3]; i++) n += (size_t)(hd[1] >> i ? hd[1] >> i : 1) * (hd[2] >> i ? hd[2] >> i : 1); d = malloc(n * 4);
        if (d && fread(d, 4, n, f) == n) { n = 0; for (u32 i = 0; i < hd[3]; i++) { lv[i] = d + n; n += (size_t)(hd[1] >> i ? hd[1] >> i : 1) * (hd[2] >> i ? hd[2] >> i : 1); } r = r_tex_create((int)hd[1], (int)hd[2], (int)hd[3], lv); }
    }
    free(d); fclose(f); return r;
}

// Writes a texture stored in the game's files the way tex_bind would know it
void tex_export(const char* dir, const u8* raw, int w, int h, int f, const u8* tl, int tf) {
    u32* px = malloc((size_t)w * h * 4); if (!px) return;
    if (f < 0) memcpy(px, raw, (size_t)w * h * 4); else decode(raw, w, h, f, tl, tf, px);
    s_dump = dir; dump_picture(picture_hash(px, w, h), px, w, h); s_dump = NULL; free(px);
}

static u64 s_picture[8192]; u64 tex_picture(int id) { return id > 0 && id < 8192 ? s_picture[id] : 0; }
int g_textures_on = 1; void tex_forget(void) { for (int i = 0; i < NTEX; i++) if (s_tex[i].bytes) { r_tex_free(s_tex[i].id); s_tex[i] = (Tex){0}; } }      // all are made again
int tex_bind(u32 addr, int w, int h, int f, u32 tlo, int tf, int levels) {
    addr &= 0x01FFFFFF;
    for (int i = 0; i < s_ncopy; i++) {
        Copy* c = &s_copy[i]; if (c->addr != addr) continue;
        if (copy_valid(c)) return c->id;
    }
    int isp = f >= 8 && f <= 10; const u8* tl = s_tmem + 0x80000 + (tlo & 0x7FFFF);
    u32 key = (u32)w | (u32)h << 11 | (u32)f << 22 | (u32)(isp ? tf : 0) << 26 | (u32)levels << 28;
    u32 slot = ((addr >> 5) * 2654435761u >> 16 ^ key * 31) % NTEX; Tex* t = NULL; Tex* vic = NULL;
    u32 bytes = 0; for (int i = 0, a = w, b = h; i < levels; i++) { bytes += tex_size(a, b, f); a = a > 1 ? a / 2 : 1; b = b > 1 ? b / 2 : 1; }
    if (!ram_ok(addr, bytes)) return 0;
    u32 pn = f == 8 ? 32 : f == 9 ? 512 : 32768; if (isp && 0x80000 + tlo + pn > sizeof s_tmem) pn = (u32)sizeof s_tmem - 0x80000 - tlo;
    u64 hh = 0, th = 0; int hashed = 0;
    for (int k = 0; k < 16; k++) {
        Tex* e = &s_tex[(slot + k) % NTEX];
        if (e->bytes && e->addr == addr && e->key == key) {
            if (e->icons && e->icons != input_device() + 1) { vic = e; break; }     // now another controller is used
            if (e->gen == s_gen && !isp) { e->frame = s_frame; return e->id; }
            if (!hashed) { hh = hash(ram_ptr(addr), bytes); th = isp ? hash(tl, pn) : 0; hashed = 1; }
            if (e->hash == hh && e->tlhash == th) { e->gen = s_gen; e->frame = s_frame; return e->id; }
        }
        if (!vic || !e->bytes || (vic->bytes && e->frame < vic->frame)) if (!vic || vic->bytes) vic = e;
    }
    if (!hashed) { hh = hash(ram_ptr(addr), bytes); th = isp ? hash(tl, pn) : 0; }
    t = vic; if (t->bytes) r_tex_free(t->id);
    if (f == 1 && levels == 1) { int id = movie_texture(ram_ptr(addr), w, h); if (id) { *t = (Tex){addr, bytes, key, hh, th, id, w, h, 1, 0, s_frame, s_gen}; return id; } }
    u32* px[12]; const u8* s = ram_ptr(addr);
    for (int i = 0, a = w, b = h; i < levels; i++) { px[i] = malloc((size_t)a * b * 4); decode(s, a, b, f, tl, tf, px[i]); s += tex_size(a, b, f); a = a > 1 ? a / 2 : 1; b = b > 1 ? b / 2 : 1; }
    int id = 0, icons = 0; u64 ph = picture_hash(px[0], w, h);
    if (s_dump) dump_picture(ph, px[0], w, h);
    if (s_pack && g_textures_on) id = load_sharper(ph, w, h, px[0], &icons);
    if (!id) { int bw, bh; u32* b = buttons_replace(px[0], w, h, ph, NULL, 0, 0, &bw, &bh); if (b) { id = with_buttons(b, bw, bh); free(b); icons = 1; } }
    if (icons) icons = input_device() + 1;
    if (!id) id = r_tex_create(w, h, levels, (const u32* const*)px);
    *t = (Tex){addr, bytes, key, hh, th, id, w, h, levels, icons, s_frame, s_gen}; if (id > 0 && id < 8192) s_picture[id] = ph;
    for (int i = 0; i < levels; i++) free(px[i]);
    return t->id;
}
