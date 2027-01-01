#ifndef JN_GX_INTERNAL_H
#define JN_GX_INTERNAL_H
#include "runtime.h"
#include <stdio.h>
#include <string.h>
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

void r_set_scale(int n); void sm_reset(void); void tex_forget(void);
int menu_wants_draw(void); void menu_draw(int w, int h);        // menu.cpp
int r_fine(void);               // more than one drawn pixel for each of the console's
int r_init(void* hwnd);
void r_shutdown(void);
void r_resize(void);
void r_draw(const GxVertex* v, u32 nv, const u16* idx, u32 ni, const GxDrawState* st, const GxPixelConst* pc);
int r_tex_create(int w, int h, int levels, const u32* const* px);
int r_tex_plane(int w, int h, const u8* px, int each, int which);     // one value of each pixel, as grey
void r_tex_free(int id);
void movie_init(void); void movie_shutdown(void); int movie_texture(const u8* tiled, int w, int h); int movie_frame(const u8* yuyv, int w, int h, int* tex);
// The boot animation (boot.cpp)
void boot_begin(int yes); int boot_active(void); void boot_sees(const u8* px, int pitch); void boot_draw(int w, int h);
void r_quad(float x0, float y0, float x1, float y1, u32 abgr, int id, int mode);    // on the target being shown, in pixels; mode: 0 plain, 1 id is a mask, 2 soft at both ends
void r_boot_look(int id);       // hands this picture to boot_sees(), a little later
void r_tex_set_sharp(int id);   // a replacement: it has smaller levels of its own
int r_tex_sharp(int id);
void tex_init(void);
int r_sampler(u32 mode0, u32 mode1, int mips);     // mips: 0 none, 1 as the game says, 2 all of a replacement's
int r_efb_copy(int x, int y, int w, int h, int half, int mode, int reuse);
void r_blit(int id, int x, int y, int w, int h);     // copy a texture into the frame buffer
void r_clear(int x, int y, int w, int h, int color, int alpha, int depth, const float rgba[4], float z);
void r_present(int id, float aspect, int interval);   // interval: refreshes to stay up, 0 = do not wait
void r_second(int on);          // draw into the second frame buffer (pictures between the game's own)
void r_wait(void);              // until the display can take another picture
int r_refresh(void);            // refresh rate of the window's display, 0 = no window
void r_capture(int id, const char* path);
int r_tex_w(int id);
int r_vsync_interval(void);
extern int g_fast, g_occluded;

// Extra pictures between the game's own (gx_smooth.c)
extern int g_smooth; extern u32 g_smooth_keep;
u32 sm_recording(void);
void sm_prim(u64 key, u64 list, u32 first, u32 count);
void sm_drop(void);
u32 sm_take(void** seg, u32* cap); void sm_give(const void* seg, u32 n);        // sets aside what sm_prim told, for a draw that is done later
void sm_draw(const GxVertex* v, u32 nv, const u16* idx, u32 ni, const GxDrawState* st, const GxPixelConst* pc);
void sm_clear(int x, int y, int w, int h, int color, int alpha, int depth, const float rgba[4], float z);
void sm_copy(int x, int y, int w, int h, int half, int mode, int id);
void sm_blit(int id, int x, int y, int w, int h);
void sm_frame(int id);
void sm_show(int id);
int sm_between(float p);
void sm_stats(void);

// The newer Jimmy (jimmy.c)
int jimmy_mesh(u32 buf, u32 list, u32 fmt, int* which);
int jimmy_texture(void);
u32 jimmy_indices(const u16** i);
u32 jimmy_vertices(int which, float (*pos)[3], float (*nrm)[3], float (*uv)[2]);
void jimmy_stats(void);
void motion_smooth(u32 who, u32 t, float (*m)[12], int n, float k); void motion_stats(void);
void jimmy_init(void);

// Files of Attack of the Twonkies (jimmy.c)
u8* tw_file(FILE* pak, const char* name, u32* size);       // to be freed
int tw_texture(const u8* t, u32 n, const char* name);
static inline int tw_kind(const char* name) { return !strncmp(name, "tx1", 3) ? 1 : !strncmp(name, "tx8", 3) ? 2 : 0; }

// The neighborhood outside the windows (outside.c)
typedef struct { float p[3], uv[2]; u32 col, tex; float n[3]; u32 fine; } OutVertex; // tex: texture | what it is << 24, as in outside_shader.h; fine: the sharper texture
typedef struct { float p[3]; u8 r[4]; } OutBlade;                         // turn, height, bend, shade
typedef struct { float p[3], n[3], uv[2]; u32 tex; u8 r[4]; float size; } OutLeaf;
typedef struct { float m[4][4], sky[4][4], eye[4], turn[4]; } OutConst;            // place on screen = m[0] x + m[1] y + m[2] z + m[3]
enum { OUT_SKY, OUT_CLOUDS, OUT_SOLID, OUT_HOLES, OUT_SOFT, OUT_EDGES, OUT_FENCES, OUT_RISE, OUT_PARTS };        // the last three: only in the enhanced look
void outside_init(void); int outside_on(void); void outside_stats(void);
int outside_view(const float rot[12], const float clip[3][4], OutConst* c);
int r_outside_load(const OutVertex* v, u32 nv, const u32* ix, const u32 parts[OUT_PARTS]);
int r_outside_more(const OutBlade* b, u32 nb, const OutLeaf* l, u32 nl, const float sun[4][4], const float to_sun[3], int sign, int grass, int fence);
void r_outside(const OutConst* c); void sm_outside(const OutConst* c);
// Soft shadows in the rooms (room_shader.h)
typedef struct { float a[4], d[4], up[4]; } RoomConst;
extern int g_shadows; void r_room(const RoomConst* c); void sm_room(const RoomConst* c);
u64 tex_picture(int id);        // what a texture of the game's shows, however it is drawn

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
