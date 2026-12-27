// High-level replacement for the DSP: boot ROM protocol plus the AX mixer program.
#include "runtime.h"
#include <stdio.h>

static u32 s_q[64]; static u32 s_qr, s_qw;
static int s_boot_pending, s_mode;  // 0 = boot ROM, 1 = AX
static u32 s_param, s_expect, s_cmd_addr;
static struct { u32 mail; int irq; } s_later[8]; static int s_nlater;
void ax_run(u32 addr);

int dsp_mail_peek(u32* m) { if (s_qr == s_qw) return 0; *m = s_q[s_qr & 63]; return 1; }
void dsp_mail_pop(void) { if (s_qr != s_qw) s_qr++; }
static void push(u32 m) { if (s_qw - s_qr < 64) s_q[s_qw++ & 63] = m; }

static void later(u32 mail, u64 delay) {
    if (s_nlater < 8) { s_later[s_nlater].mail = mail; s_later[s_nlater++].irq = 1; }
    ev_in(EV_DSP, delay);
}
static void dsp_event(void) {
    if (s_cmd_addr) { u32 a = s_cmd_addr; s_cmd_addr = 0; ax_run(a); }
    for (int i = 0; i < s_nlater; i++) push(s_later[i].mail);
    if (s_nlater) dsp_raise();
    s_nlater = 0;
}
void dsp_init(void) { ev_register(EV_DSP, dsp_event); }
void dsp_reset(void) { s_qr = s_qw = 0; s_mode = 0; s_expect = 0; s_nlater = 0; s_cmd_addr = 0; s_boot_pending = 1; }
void dsp_unhalt(void) { if (s_boot_pending) { s_boot_pending = 0; push(0x8071FEEDu); } }

void dsp_mail_in(u32 m) {
    if (g_verbose > 1) rt_log("dsp mail %08X (mode %d)", m, s_mode);
    if (s_mode == 0) {              // boot ROM: parameter pairs, then the entry point
        if (!s_param) { if ((m & 0xFFFF0000u) == 0x80F30000u) s_param = m; return; }
        if (s_param == 0x80F3D001u) { rt_log("dsp: program started at %04X", m & 0xFFFF); s_mode = 1; later(0xDCD10000u, 5000); }
        s_param = 0; return;
    }
    if (s_expect) { s_expect = 0; s_cmd_addr = m; later(0xDCD10002u, 400000); return; }
    if ((m & 0xFFFF0000u) == 0xBABE0000u) { s_expect = m & 0xFFFF; return; }
    switch (m) {
    case 0xCDD10000u: later(0xDCD10001u, 1000); return;
    case 0xCDD10001u: s_mode = 0; s_param = 0; return;
    case 0xCDD10002u: s_mode = 0; s_param = 0; push(0x8071FEEDu); return;
    case 0xCDD10003u: return;
    }
    rt_log("dsp: unexpected mail %08X", m);
}
