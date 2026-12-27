#ifndef JN_GX_INTERNAL_H
#define JN_GX_INTERNAL_H
#include "runtime.h"
#ifdef __cplusplus
extern "C" {
#endif
#define EFB_W 640
#define EFB_H 528

typedef struct { float pos[4]; float clip[2]; u32 col[2]; float tex[8][3]; } GxVertex;

// Mirrors the constant buffer in gx_d3d12.cpp (all members 16-byte aligned).
typedef struct {
    s32 stage[16][4];       // color env, alpha env, order (map|coord<<4|enable<<8|chan<<12), indirect cmd
    s32 ksel[16][4];        // konst color, konst alpha, ras swap, tex swap (packed 2 bits each)
    s32 reg[4][4];          // initial prev,c0,c1,c2
    s32 konst[4][4];
    s32 tex[8][4];          // srv index, sampler index, width, height
    float scale[8][4];      // texcoord scale in texels (x,y)
    s32 indmtx[3][4], indmtx2[3][4]; // ma mc me shift / mb md mf
    s32 indref[4][4];       // map, coord, shift s, shift t
    s32 misc[4];            // numstages, numind, alpha test reg, dst alpha reg
    s32 fogc[4];            // color, fsel | proj<<3
    float fog[4];           // a, b_mag, b_shift, c
    s32 ztex[4];            // op, type, bias, unused
} GxPixelConst;

typedef struct {
    u32 blend;              // BP 0x41
    u32 zmode;              // BP 0x40
    u32 cull;               // 0 none, 1 back, 2 front, 3 all
    u32 has_alpha;          // EFB format stores alpha
    u32 dst_alpha;          // constant alpha enabled
    s32 scissor[4];
} GxDrawState;

int r_init(void* hwnd);
void r_shutdown(void);
void r_resize(void);
void r_draw(const GxVertex* v, u32 nv, const u16* idx, u32 ni, const GxDrawState* st, const GxPixelConst* pc);
int r_tex_create(int w, int h, int levels, const u32* const* px);
void r_tex_free(int id);
void r_tex_set_sharp(int id);   // a replacement: it has smaller levels of its own
int r_tex_sharp(int id);
void tex_init(void);
int r_sampler(u32 mode0, u32 mode1, int mips);     // mips: 0 none, 1 as the game says, 2 all of a replacement's
int r_efb_copy(int x, int y, int w, int h, int half, int mode, int reuse);
void r_blit(int id, int x, int y, int w, int h);     // copy a texture into the frame buffer
void r_clear(int x, int y, int w, int h, int color, int alpha, int depth, const float rgba[4], float z);
void r_present(int id, float aspect);
void r_capture(int id, const char* path);
int r_tex_w(int id);
int r_vsync_interval(void);
extern int g_fast, g_occluded;

// Textures
void tex_new_frame(void);
void tex_invalidate(void);
void tex_load_tlut(u32 addr, u32 tmem, u32 bytes);
int tex_bind(u32 addr, int w, int h, int fmt, u32 tlut_off, int tlut_fmt, int levels);
void tex_register_copy(u32 addr, u32 bytes, int id);
int tex_find_copy(u32 addr);
int tex_find_valid_copy(u32 addr);
u32 tex_size(int w, int h, int fmt);
#ifdef __cplusplus
}
#endif
#endif
