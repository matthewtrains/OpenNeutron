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
u64 rt_cycles(void);            // guest cycles since boot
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
u32 disc_boot(void);

// EXI devices
void exi_init(const char* save_dir);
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

// Graphics
int gx_init(void* hwnd);
void gx_shutdown(void);
u32 gx_run(const u8* data, u32 len);   // returns bytes consumed
void gx_present(u32 xfb_addr, int width, int height);
void gx_capture(const char* path);
void gx_poke(u32 a, u32 v);
u32 gx_peek(u32 addr);
void gx_resize(void);

// Window
void* window_create(int w, int h, const char* save_dir);
void window_pump(void);
int window_focused(void);
#ifdef __cplusplus
}
#endif
#endif
