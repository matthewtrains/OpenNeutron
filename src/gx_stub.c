// Stands in for the renderer in a build without graphics
#include "runtime.h"
int gx_init(void* h) { (void)h; return 1; }
void gx_shutdown(void) {}
void gx_sync(void) {}
u32 gx_peek(u32 a) { (void)a; return 0; }
void gx_capture(const char* p, const char* between) { (void)p; (void)between; }
void gx_resize(void) {}
void gx_present(u32 a, int w, int h) { (void)a; (void)w; (void)h; }
u32 gx_run(const u8* d, u32 len) {
    u32 p = 0, sig[16]; int n;
    do { n = 0; p += gx_scan(d + p, len - p, sig, &n, 16); for (int i = 0; i < n; i++) gx_signal(sig[i]); } while (n);
    return p;
}
void gx_stats(void) { gx_scan_stats(); }
void gx_rest(void) {}
void gx_rested(double ms) { (void)ms; }
void gx_poke(u32 a, u32 v) { (void)a; (void)v; }
u32 jimmy_hook(CPUState* c) { return c->pc; }
int jimmy_pc(u32 pc) { (void)pc; return 0; }
void jimmy_field(void) {}
u64 g_t_gx; u32 g_frames;
int gx_paced(void) { return 0; }
int r_vsync_interval(void) { return 0; }
int extract_textures(const char* disc, const char* out) { (void)disc; (void)out; return 1; }
int movies_make(const char* disc, const char* out, const char* tool, u32 limit) { (void)disc; (void)out; (void)tool; (void)limit; return 1; }
void movie_opened(const char* path, u32 off) { (void)path; (void)off; }
void boot_status(const char* text) { (void)text; }
void boot_file(const char* path) { (void)path; }
void outside_file(const char* path) { (void)path; }
int g_outside, g_textures_on, g_movies_on, g_want_scale, g_want_fps, g_want_textures;
void menu_init(const char* d) { (void)d; }
int menu_key(int k) { (void)k; return 0; }
int menu_is_open(void) { return 0; }
int menu_paused(void) { return 0; }
int menu_step(void) { return 0; }
void menu_mouse(int x, int y, int c) { (void)x; (void)y; (void)c; }
