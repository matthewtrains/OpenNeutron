#include "runtime.h"
void ax_run(u32 addr) {
    static int n;
    if (n++ < 3 || (n % 400) == 0) {
        char line[600]; int k = 0; const u8* p = ram_ptr(addr);
        for (int i = 0; i < 64; i++) k += sprintf_s(line + k, sizeof line - k, "%04X ", read_be16(p + i * 2));
        rt_log("ax list %d @%08X: %s", n, addr, line);
    }
}
int audio_init(int silent) { (void)silent; return 1; }
void audio_push(const u8* s, u32 f, u32 r) { (void)s; (void)f; (void)r; }
void audio_shutdown(void) {}
int audio_queued_ms(void) { return 0; }
void input_poll(int c, PadState* o) { o->connected = c == 0; o->sx = o->sy = o->cx = o->cy = 128; }
int input_script(const char* p) { (void)p; return 1; }
void input_rumble(int chan, int on) { (void)chan; (void)on; }
void input_shutdown(void) {}
int input_show_buttons(const char* which) { (void)which; return 1; }
int g_mute, g_no_rumble;

int g_volume, g_paused, g_invert_x, g_invert_y, g_mouse_speed; int input_device(void) { return 0; } const char* input_shown(void) { return "auto"; } u32 input_menu(void) { return 0; } void input_wait_release(void) {}
