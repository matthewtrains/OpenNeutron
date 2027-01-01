// Shared declarations for the native runtime.
#ifndef JN_RUNTIME_H
#define JN_RUNTIME_H
#define JN_NO_CPU_MACROS
#include "recomp_cpu.h"
#ifdef __cplusplus
extern "C" {
#endif

#define CPU_HZ 486000000ull
#define TB_DIV 12

extern CPUState g_cpu;
extern int g_verbose;
extern volatile int g_quit;

void rt_log(const char* fmt, ...);
u64 rt_cycles(void);
void cpu_interrupt_soon(void);            // guest cycles since boot
void rt_request_resched(void);  // end the current slice early

static inline u8* ram_ptr(u32 addr) { return g_cpu.ram + (addr & 0x01FFFFFFu); }
static inline int ram_ok(u32 addr, u32 len) {
    u32 a = addr & 0x01FFFFFFu;
    return a < GC_MAIN_RAM_SIZE && len <= GC_MAIN_RAM_SIZE - a;
}

// Scheduler
enum { EV_VI_LINE, EV_DI, EV_AIDMA, EV_ARDMA, EV_DSP, EV_DEC, EV_SI, EV_EXI, EV_COUNT };
typedef void (*EventFn)(void);
void ev_register(int id, EventFn fn);
void ev_at(int id, u64 cycle);
void ev_in(int id, u64 delta);
void ev_cancel(int id);

// Interrupt lines on the processor interface
enum {
    INT_ERR = 0, INT_RSW, INT_DI, INT_SI, INT_EXI, INT_AI, INT_DSP, INT_MEM,
    INT_VI, INT_PE_TOKEN, INT_PE_FINISH, INT_CP
};
void pi_set(int line, int on);
int pi_pending(void);

void hw_init(void);
u32 hw_read(u32 addr, int size);
void hw_write(u32 addr, u32 value, int size);
void hw_gather_write(u64 value, int size);
void hw_gather_reset(void);
void hw_gather_flush_check(void);
void pe_signal_finish(void);
void pe_signal_token(u16 token, int interrupt);
extern u32 g_vi_fields;

// Disc
int disc_open(const char* root);
int disc_read(u32 offset, u8* dst, u32 len);
const char* disc_root(void);
// What the game is doing, for the boot animation (src/boot.cpp). From any thread; the text has to stay, like a literal does.
void boot_status(const char* text);
void boot_file(const char* path);
void outside_file(const char* path);   // outside.c
void movie_opened(const char* path, u32 off);      // the game reads this part of a file (src/movie.cpp)
int disc_find(const char* path, u32* offset, u32* len);
u32 disc_boot(void);

// EXI devices
int exi_init(const char* dir);
void exi_field(void); int exi_card_busy(void);
void exi_select(int chan, int cs);
u32 exi_imm(int chan, int cs, u32 data, int len, int rw);
void exi_dma(int chan, int cs, u8* mem, u32 len, int write);
int exi_present(int chan);
void exi_raise(int chan, u32 delay);

// DSP and audio
extern u8* g_aram;
#define ARAM_SIZE (16u * 1024 * 1024)
void dsp_init(void);
void dsp_reset(void);
void dsp_unhalt(void);
void dsp_mail_in(u32 mail);
int dsp_mail_peek(u32* mail);
void dsp_mail_pop(void);
void dsp_raise(void);           // raise the DSP->CPU interrupt
int audio_init(int silent);
void audio_push(const u8* be_samples, u32 frames, u32 rate);
void audio_shutdown(void);
int audio_queued_ms(void);

// Input
typedef struct { u16 buttons; u8 sx, sy, cx, cy, lt, rt; int connected; } PadState;
int input_script(const char* path);
void input_poll(int chan, PadState* out);
void input_rumble(int chan, int on);
void input_shutdown(void);
int input_device(void);          // whose buttons to show: 0 keyboard, 1 Xbox, 2 PlayStation, -1 the GameCube's own
int input_show_buttons(const char* which); const char* input_shown(void);
u32 input_menu(void); void input_wait_release(void);
extern int g_invert_x, g_invert_y, g_mouse_speed;      // the camera; percent
extern int g_no_hints;          // no tutorial messages (hints.c)
void hints_read(const char* path, u32 at, u8* d, u32 len);
void hints_field(void);
extern int g_volume, g_paused;  // percent; g_paused: no sound comes, and that is fine
extern int g_textures_on, g_movies_on, g_want_scale, g_want_fps, g_want_textures;

// Settings over the game (menu.cpp)
void menu_init(const char* save_dir);
int menu_key(int vk);            // -> 1 when it was for the menu
int menu_is_open(void);
int menu_paused(void);           // open, and the game stands still. It runs for a moment after a change, to show it
void menu_mouse(int x, int y, int click);
int menu_step(void);             // once a field, open or not. -> 1: do not go on with the game yet
int speech_voice(const u16* coef);
void speech_sound(const s16* s, int n);
const char* speech_now(float* open);          // three-letter speaker, or NULL
u32 jimmy_hook(CPUState* c);
int jimmy_pc(u32 pc);
void jimmy_field(void);

// Graphics
int gx_init(void* hwnd);
void gx_shutdown(void);
u32 gx_run(const u8* data, u32 len);   // returns bytes consumed
void gx_sync(void);                    // until everything so far is drawn
void gx_rested(double ms);             // time the game spent waiting for the clock
u32 gx_scan(const u8* d, u32 len, u32* sig, int* nsig, int max); void gx_signal(u32 v); void gx_scan_stats(void);
void gx_present(u32 xfb_addr, int width, int height);
void gx_rest(void);                   // waits until the last picture has had its time on the display
void gx_capture(const char* path, const char* between);
void gx_poke(u32 a, u32 v);
u32 gx_peek(u32 addr);
void gx_resize(void);

// Window
void* window_create(int w, int h, const char* save_dir);
void window_pump(void);
u32 clock_now(void); void cpu_set_clock(u32 seconds);
void motion_skeleton(u32 hierarchy);
u32 cpu_call(u32 fn, const u32* args, int n);
extern int g_shadows;            // soft shadows in the rooms (room_shader.h)
extern int g_outside;            // the real neighborhood outside the windows (outside.c)
extern int g_motion;             // smoother body movement (motion.c)
extern int g_wide;               // 16:9 instead of 4:3
void cpu_shape_field(void);      // once a field: keeps the status display at the edges
extern float g_extra;            // 1.35: the game is told that it sees this much more to the sides still, so that nothing appears late when turning
int window_focused(void); int window_is_full(void); void window_fullscreen(void); void window_toggle_full(void); void window_release_mouse(void); void window_want_mouse(void);
int window_mouse(int* dx, int* dy, int* click);     // how far it moved since the last call; 0 while it is not the game's
#ifdef __cplusplus
}
#endif
#endif
