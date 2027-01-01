// GameCube hardware registers as seen by the SDK code: PI, VI, CP, PE, DSP/AR/AI, DI, SI, EXI.
#include "runtime.h"
#include <stdio.h>

static u32 s_pi_sr, s_pi_mask, s_pi_base, s_pi_end, s_pi_wptr;
void pi_set(int line, int on) {
    if (on) s_pi_sr |= 1u << line; else s_pi_sr &= ~(1u << line);
}
int pi_pending(void) { return (s_pi_sr & s_pi_mask) != 0; }

// ---- Video interface -------------------------------------------------------
static u16 s_vi[0x40];
static u32 s_line;                  // 0..524 across both fields
static u64 s_line_start;
u32 g_vi_fields;
#define LINES 525
#define TOP_BLANK 10
#define LINE_CYCLES (CPU_HZ * 1001 / 30000 / LINES)
void host_field(void); void host_picture(u32 xfb, int w, int h); extern u32 g_copy_n, g_copy_to;

static void vi_update_int(void) {
    int on = 0;
    for (int i = 0; i < 4; i++) { u16 hi = s_vi[(0x30 + i * 4) / 2]; if ((hi & 0x8000) && (hi & 0x1000)) on = 1; }
    pi_set(INT_VI, on);
}
static u32 vi_fb(int r) {
    u32 v = (u32)s_vi[r / 2] << 16 | s_vi[r / 2 + 1], a = v & 0xFFFFFF;
    return (v & 0x10000000) ? a << 5 : a;
}
// The console shows a finished picture from the next field on. That is a whole field after it could be seen, so it is shown at
// once here, and kept until the game has switched to it too.
static u32 newest(u32 fb) {
    static u32 seen, early; static int left;
    if (g_copy_n != seen) { seen = g_copy_n; early = g_copy_to; left = 6; }
    if (early && (fb == early || !left--)) early = 0;
    return early ? early : fb;
}
static void vi_line(void) {
    s_line = (s_line + 1) % LINES;
    s_line_start += LINE_CYCLES;
    ev_at(EV_VI_LINE, s_line_start + LINE_CYCLES);
    for (int i = 0; i < 4; i++) {
        u16* hi = &s_vi[(0x30 + i * 4) / 2];
        if ((*hi & 0x1000) && (*hi & 0x7FF) == s_line + 1) *hi |= 0x8000;
    }
    vi_update_int();
    if (s_line == TOP_BLANK || s_line == 263 + TOP_BLANK) { g_vi_fields++; host_field(); }
    // The picture goes out, and real time is waited for, right before the controllers are read (line 246) and the game takes
    // that up for its next picture. Anywhere else, what the player does would lie around for up to a field.
    if (s_line == 243 || s_line == 263 + 243) {
        int lines = (s_vi[0] >> 4) & 0x3FF, prog = (s_vi[1] >> 2) & 1;
        host_picture((s_vi[1] & 1) ? newest(vi_fb(0x1C)) : 0, (s_vi[0x48 / 2] >> 8 & 0x7F) * 16, prog ? lines : lines * 2);
    }
}

// ---- Command processor and pixel engine -------------------------------------
static u16 s_cp[0x40]; static u16 s_pe[8];
u8 g_gather[64]; int g_gather_n;
static u32 cp32(int r) { return (u32)s_cp[r / 2 + 1] << 16 | s_cp[r / 2]; }
static void cp32w(int r, u32 v) { s_cp[r / 2] = (u16)v; s_cp[r / 2 + 1] = (u16)(v >> 16); }
static u8 s_linear[0x800000];      // one shape can have 65535 corners
static u32 s_linear_n;
static int s_in_cp;

// The queue warns the game when it is nearly full (it then stops the thread that draws) and when it has room again.
// That matters while drawing is held at a breakpoint: without the warning, unread commands are written over.
static int cp_status(void) {
    u32 dist = cp32(0x30);
    return (s_cp[0] & 0x10) | (dist > cp32(0x28) ? 1 : 0) | (dist < cp32(0x2C) ? 2 : 0) | (dist < 32 ? 0x0C : 0);
}
static void cp_update_int(void) {
    int sr = cp_status(), cr = s_cp[1], was = pi_pending();
    pi_set(INT_CP, ((sr & 0x10) && (cr & 0x20)) || ((sr & 1) && (cr & 4)) || ((sr & 2) && (cr & 8)));
    if ((sr & 1) && !was && pi_pending()) cpu_interrupt_soon();
}
static void cp_run(void) {
    if (s_in_cp) return;
    s_in_cp = 1;
    while (s_cp[1] & 1) {
        u32 dist = cp32(0x30); if (dist < 32) break;
        u32 rp = cp32(0x38);
        if ((s_cp[1] & 2) && rp == cp32(0x3C)) {
            s_cp[0] |= 0x10;
            break;
        }
        if (s_linear_n + 32 > sizeof s_linear) { rt_log("gx: command stream stuck, dropping %u bytes", s_linear_n); s_linear_n = 0; }
        memcpy(s_linear + s_linear_n, ram_ptr(rp), 32); s_linear_n += 32;
        cp32w(0x38, rp == cp32(0x24) ? cp32(0x20) : rp + 32);
        cp32w(0x30, dist - 32);
        u32 used = gx_run(s_linear, s_linear_n);
        if (used) { memmove(s_linear, s_linear + used, s_linear_n - used); s_linear_n -= used; }
    }
    s_in_cp = 0; cp_update_int();
}

static void gather_burst(void) {
    if (ram_ok(s_pi_wptr, 32)) memcpy(ram_ptr(s_pi_wptr), g_gather, 32);
    s_pi_wptr = (s_pi_wptr == s_pi_end) ? s_pi_base : s_pi_wptr + 32;
    if (s_cp[1] & 0x10) {
        cp32w(0x34, s_pi_wptr);
        cp32w(0x30, cp32(0x30) + 32);
        cp_run();
    }
}
void hw_gather_flush(void) {
    while (g_gather_n >= 32) { gather_burst(); g_gather_n -= 32; memmove(g_gather, g_gather + 32, g_gather_n); }
}
void hw_gather_reset(void) { g_gather_n = 0; }
void hw_gather_write(u64 v, int size) {
    for (int i = size - 1; i >= 0; i--) g_gather[g_gather_n++] = (u8)(v >> (i * 8));
    if (g_gather_n >= 32) {
        gather_burst();
        g_gather_n -= 32; memmove(g_gather, g_gather + 32, g_gather_n);
    }
}

static void pe_update(void) {
    pi_set(INT_PE_TOKEN, (s_pe[5] & 5) == 5);
    pi_set(INT_PE_FINISH, (s_pe[5] & 10) == 10);
}
void pe_signal_finish(void) { s_pe[5] |= 8; pe_update(); }
void pe_signal_token(u16 t, int irq) { s_pe[7] = t; if (irq) { s_pe[5] |= 4; pe_update(); } }

// ---- DSP interface, audio RAM and AI ----------------------------------------
static u16 s_dsp[0x20]; static u16 s_dcsr; static u16 s_mbox_hi;
static u32 s_ai_cr, s_ai_vr, s_ai_it; static u64 s_ai_base; static u32 s_ai_cnt;
static u32 s_dma_addr, s_dma_left;
u8* g_aram;

static void dsp_update(void) { pi_set(INT_DSP, (s_dcsr & (s_dcsr >> 1) & 0xA8) != 0); }
void dsp_raise(void) { s_dcsr |= 0x80; dsp_update(); }
static u32 ai_dma_rate(void) { return (s_ai_cr & 0x40) ? 32000 : 48000; }
static u32 ai_count(void) {
    if (!(s_ai_cr & 1)) return s_ai_cnt;
    u32 rate = (s_ai_cr & 2) ? 48000 : 32000;
    return s_ai_cnt + (u32)((rt_cycles() - s_ai_base) / (CPU_HZ / rate));
}
static void aidma_event(void) {
    if (!(s_dsp[0x36 / 2] & 0x8000)) return;
    if (ram_ok(s_dma_addr, 32)) audio_push(ram_ptr(s_dma_addr), 8, ai_dma_rate());
    s_dma_addr += 32;
    if (--s_dma_left == 0) {
        s_dma_addr = (u32)s_dsp[0x30 / 2] << 16 | s_dsp[0x32 / 2];
        s_dma_left = s_dsp[0x36 / 2] & 0x7FFF;
        s_dcsr |= 0x08; dsp_update();
    }
    if (s_dma_left) ev_in(EV_AIDMA, CPU_HZ * 8 / ai_dma_rate());
}
static void ardma_event(void) { s_dcsr &= ~0x200; s_dcsr |= 0x20; dsp_update(); }
static void ar_dma(void) {
    u32 mm = ((u32)s_dsp[0x10] << 16 | s_dsp[0x11]) & 0x03FFFFE0, ar = ((u32)s_dsp[0x12] << 16 | s_dsp[0x13]) & 0x03FFFFE0;
    u32 cnt = (u32)s_dsp[0x14] << 16 | s_dsp[0x15], n = cnt & 0x7FFFFFFF;
    if (ram_ok(mm, n)) for (u32 i = 0; i < n; i += 32) {
        u8* m = ram_ptr(mm + i); u32 a = ar + i;
        if (cnt >> 31) { if (a < ARAM_SIZE) memcpy(m, g_aram + a, 32); else memset(m, 0, 32); }
        else if (a < ARAM_SIZE) memcpy(g_aram + a, m, 32);
    } else rt_log("ardma out of range %08X +%X", mm, n);
    s_dsp[0x14] &= 0x8000; s_dsp[0x15] = 0;
    s_dcsr |= 0x200;
    ev_in(EV_ARDMA, 200 + n * 4);
}

// ---- Disc interface ----------------------------------------------------------
static u32 s_di[10]; static u32 s_di_result;
static void di_update(void) { u32 s = s_di[0]; pi_set(INT_DI, ((s >> 1) & (s >> 2) & 1) || ((s >> 3) & (s >> 4) & 1) || ((s >> 5) & (s >> 6) & 1) || ((s_di[1] >> 1) & (s_di[1] >> 2) & 1)); }
static void di_event(void) {
    s_di[7] &= ~1u; s_di[6] = 0;
    s_di[0] |= s_di_result; di_update();
}
static void di_start(void) {
    u32 cmd = s_di[2], len = s_di[6], mar = s_di[5] & 0x03FFFFE0; u64 delay = 60000;
    s_di_result = 0x10;
    switch (cmd >> 24) {
    case 0x12:
        if (ram_ok(mar, 32)) { memset(ram_ptr(mar), 0, 32); write_be32(ram_ptr(mar + 4), 0x20010608); write_be32(ram_ptr(mar + 8), 0x61000000); }
        break;
    case 0xA8: {
        u32 off = (cmd & 0xFF) == 0x40 ? 0 : s_di[3] << 2;
        if (!ram_ok(mar, len) || !disc_read(off, ram_ptr(mar), len)) { rt_log("di: read failed off=%X len=%X", off, len); s_di_result = 4; }
        delay = 150000 + (u64)len * 16;
        break; }
    case 0xAB: delay = 100000; break;
    case 0xE0: s_di[8] = 0; break;
    case 0xE1: case 0xE2: case 0xE3: case 0xE4: s_di[8] = 0; break;
    default: rt_log("di: unknown command %08X", cmd); s_di[8] = 0;
    }
    ev_in(EV_DI, delay);
}

// ---- Serial interface (controllers) -------------------------------------------
static u32 s_si[0x40];              // indexed by offset/4; 0x20.. is the transfer buffer
static void si_update(void) {
    u32 c = s_si[13], rd = s_si[14] & 0x20202020u;
    if (rd) c |= 1u << 28; else c &= ~(1u << 28);
    s_si[13] = c;
    pi_set(INT_SI, ((c >> 27) & (c >> 28) & 1) || ((c >> 30) & (c >> 31) & 1));
}
static void si_poll(void) {
    for (int ch = 0; ch < 4; ch++) {
        PadState p; memset(&p, 0, sizeof p); input_poll(ch, &p);
        if (!(s_si[12] >> (7 - ch) & 1)) continue;
        u32 sh = 24 - ch * 8;
        if (!p.connected) { s_si[ch * 3 + 1] = 0x80000000u; s_si[14] |= 8u << sh; continue; }
        s_si[ch * 3 + 1] = (u32)(p.buttons | 0x0080) << 16 | (u32)p.sx << 8 | p.sy;
        s_si[ch * 3 + 2] = (u32)p.cx << 24 | (u32)p.cy << 16 | (u32)p.lt << 8 | p.rt;
        s_si[14] |= 0x20u << sh;
    }
    si_update();
}
static void si_event(void) {
    u32 c = s_si[13]; int ch = (c >> 1) & 3; u32 in = (c >> 8) & 0x7F; if (!in) in = 128;
    u8 buf[128] = {0}; PadState p; memset(&p, 0, sizeof p); input_poll(ch, &p);
    u8 cmd = (u8)(s_si[0x20] >> 24); int err = !p.connected;
    if (!err) switch (cmd) {
    case 0x00: case 0xFF: buf[0] = 9; break;
    case 0x41: case 0x42: {
        buf[1] = 0x80; buf[2] = buf[3] = buf[4] = buf[5] = 0x80; break; }
    default: rt_log("si: unknown command %02X", cmd);
    }
    if (!err) for (u32 i = 0; i < in; i++) { u32* w = &s_si[0x20 + i / 4]; int sh = 24 - (i & 3) * 8; *w = (*w & ~(0xFFu << sh)) | (u32)buf[i] << sh; }
    u32 sh = 24 - ch * 8;
    c &= ~(1u | 1u << 29);
    if (err) { s_si[14] |= 8u << sh; c |= 1u << 29; }
    s_si[13] = c | 1u << 31; si_update();
}

// ---- EXI ------------------------------------------------------------------------
static u32 s_exi[3][5];
static void exi_update(void) {
    int on = 0;
    for (int i = 0; i < 3; i++) { u32 c = s_exi[i][0]; if ((c & c >> 1 & 1) || (c >> 2 & c >> 3 & 1) || (c >> 10 & c >> 11 & 1)) on = 1; }
    pi_set(INT_EXI, on);
}
static int s_exi_irq;
static void exi_event(void) { s_exi[s_exi_irq][0] |= 2; exi_update(); }
void exi_raise(int ch, u32 delay) { s_exi_irq = ch; ev_in(EV_EXI, delay); }
static void exi_go(int ch) {
    u32* e = s_exi[ch]; u32 cr = e[3]; int rw = (cr >> 2) & 3, cs = (e[0] >> 7) & 7;
    if (cr & 2) { u32 a = e[1] & 0x03FFFFE0; if (ram_ok(a, e[2])) exi_dma(ch, cs, ram_ptr(a), e[2], rw == 1); }
    else e[4] = exi_imm(ch, cs, e[4], ((cr >> 4) & 3) + 1, rw);
    e[3] &= ~1u; e[0] |= 8; exi_update();
}

// ---- Register access ---------------------------------------------------------------
static u32 rd16(u32 a) {
    switch (a >> 8) {
    case 0x00: {
        u32 r = a & 0x7F;
        if (r == 0) { gx_sync(); return cp_status(); }
        return s_cp[r / 2]; }
    case 0x10: return a == 0x100A || a <= 0x100E ? s_pe[(a & 0xF) / 2] : 0;
    case 0x20: {
        u32 r = a & 0x7F;
        if (r == 0x2C) return s_line + 1;
        if (r == 0x2E) return 1 + (u32)((rt_cycles() - s_line_start) * 857 / LINE_CYCLES);
        if (r == 0x6E) return 0;
        return s_vi[r / 2]; }
    case 0x50: {
        u32 r = a & 0x3F, m;
        if (r == 0) return s_mbox_hi & 0x7FFF;      // mail to the DSP is consumed at once
        if (r == 4) return dsp_mail_peek(&m) ? m >> 16 : 0;
        if (r == 6) { int ok = dsp_mail_peek(&m); if (ok) dsp_mail_pop(); return ok ? m & 0xFFFF : 0; }
        if (r == 0x0A) return s_dcsr;
        if (r == 0x16) return s_dsp[r / 2] | 1;
        if (r == 0x3A) {
            // The movie player spins on this until its sound buffer has played. Let each repeated
            // read take 400 cycles so waiting costs little; the value itself moves far more slowly.
            static u64 last; u64 now = rt_cycles(); if (now - last < 200) g_cpu.downcount -= 400;
            last = rt_cycles();
            return s_dma_left ? s_dma_left - 1 : 0;
        }
        return s_dsp[r / 2]; }
    }
    return 0;
}
static void wr16(u32 a, u16 v) {
    switch (a >> 8) {
    case 0x00: {
        u32 r = a & 0x7F;
        if (r == 0) return;
        if (r == 4) { return; }
        if (r == 2) {
            s_cp[1] = v;
            if (!(v & 0x20) || !(v & 2)) s_cp[0] &= ~0x10;
            cp_run(); return;
        }
        s_cp[r / 2] = (r >= 0x20 && !(r & 2)) ? v & 0xFFE0 : v; if (r >= 0x20) cp_update_int(); return; }
    case 0x10:
        if (a == 0x100A) { u16 k = s_pe[5] & 12 & ~v; s_pe[5] = (v & 3) | k; pe_update(); }
        else if (a < 0x1010) s_pe[(a & 0xF) / 2] = v;
        return;
    case 0x20: {
        u32 r = a & 0x7F;
        if (r >= 0x30 && r < 0x40 && !(r & 2)) { s_vi[r / 2] = (v & 0x7FFF) | (s_vi[r / 2] & v & 0x8000); vi_update_int(); return; }
        s_vi[r / 2] = v; return; }
    case 0x50: {
        u32 r = a & 0x3F;
        if (r == 0) { s_mbox_hi = v; return; }
        if (r == 2) { dsp_mail_in((u32)s_mbox_hi << 16 | v); return; }
        if (r == 0x0A) {
            u16 ack = v & 0xA8, keep = s_dcsr & 0xA8 & ~ack, busy = s_dcsr & 0x200, was = s_dcsr;
            s_dcsr = (v & 0x0956) | keep | busy;    // reset bit reads back as done
            s_dcsr &= ~1u;
            if (v & 1) dsp_reset();
            if (!(v & 4)) dsp_unhalt();
            if ((was & 0x800) && !(v & 0x800)) s_dcsr &= ~0x400;
            dsp_update(); return;
        }
        if (r == 0x36) {
            u16 old = s_dsp[r / 2]; s_dsp[r / 2] = v;
            if ((v & 0x8000) && !(old & 0x8000)) {
                s_dma_addr = (u32)s_dsp[0x30 / 2] << 16 | s_dsp[0x32 / 2]; s_dma_left = v & 0x7FFF;
                if (s_dma_left) ev_in(EV_AIDMA, CPU_HZ * 8 / ai_dma_rate());
                s_dcsr |= 0x08; dsp_update();
            } else if (!(v & 0x8000)) ev_cancel(EV_AIDMA);
            return;
        }
        s_dsp[r / 2] = v;
        if (r == 0x2A) ar_dma();
        return; }
    }
}

u32 hw_read(u32 ea, int size) {
    u32 a = ea & 0xFFFF;
    if (a < 0x3000 || (a >> 8) == 0x50) {
        if (size == 4) { u32 hi = rd16(a); return hi << 16 | rd16(a + 2); }
        if (size == 1) { u32 v = rd16(a & ~1u); return (a & 1) ? v & 0xFF : v >> 8; }
        return rd16(a);
    }
    if (a == 0x3000) return s_pi_sr | 0x10000;
    if (a == 0x3004) return s_pi_mask;
    if (a == 0x300C) return s_pi_base;
    if (a == 0x3010) return s_pi_end;
    if (a == 0x3014) return s_pi_wptr;
    if (a == 0x302C) return 0x246500B0u;
    if (a >= 0x6000 && a < 0x6028) return s_di[(a - 0x6000) / 4];
    if (a >= 0x6400 && a < 0x6500) {
        u32 r = (a - 0x6400) / 4;
        if (r < 12 && r % 3 == 1) { u32 v = s_si[r]; s_si[14] &= ~(0x20u << (24 - r / 3 * 8)); si_update(); return v; }
        return s_si[r];
    }
    if (a >= 0x6800 && a < 0x683C) {
        u32 r = (a - 0x6800) / 4, c = r / 5; r %= 5;
        if (r == 0) return s_exi[c][0] | (exi_present((int)c) ? 0x1000 : 0);
        return s_exi[c][r];
    }
    if (a == 0x6C00) return s_ai_cr;
    if (a == 0x6C04) return s_ai_vr;
    if (a == 0x6C08) return ai_count();
    if (a == 0x6C0C) return s_ai_it;
    return 0;
}

void hw_write(u32 ea, u32 v, int size) {
    u32 a = ea & 0xFFFF;
    if (a < 0x3000 || (a >> 8) == 0x50) {
        if (size == 4) { wr16(a, (u16)(v >> 16)); wr16(a + 2, (u16)v); }
        else if (size == 2) wr16(a, (u16)v);
        return;
    }
    switch (a) {
    case 0x3000: s_pi_sr &= ~(v & 3); return;
    case 0x3004: s_pi_mask = v; return;
    case 0x300C: s_pi_base = v & 0x03FFFFE0; return;
    case 0x3010: s_pi_end = v & 0x03FFFFE0; return;
    case 0x3014: s_pi_wptr = v & 0x03FFFFE0; return;
    case 0x3024: rt_log("guest requested a reset (%08X)", v); g_quit = 1; return;
    }
    if (a >= 0x6000 && a < 0x6028) {
        u32 r = (a - 0x6000) / 4;
        if (r == 0) { s_di[0] = (v & 0x2A) | (s_di[0] & 0x54 & ~v); di_update(); }
        else if (r == 1) { s_di[1] = (v & 2) | (s_di[1] & 4 & ~v); di_update(); }
        else if (r != 9) { s_di[r] = v; if (r == 7 && (v & 1)) di_start(); }
        return;
    }
    if (a >= 0x6400 && a < 0x6500) {
        u32 r = (a - 0x6400) / 4;
        if (r == 13) {
            u32 old = s_si[13];
            s_si[13] = (v & 0x487F7F06u) | (old & 0x30000000u) | ((old & 0x80000000u) & ~v) | (v & 1);
            if (v & 1) ev_in(EV_SI, 20000);
            si_update();
        } else if (r == 14) { s_si[14] &= ~(v & 0x0F0F0F0Fu); si_update(); }
        else { s_si[r] = v; if (r < 12 && r % 3 == 0 && (v >> 16 & 0xFF) == 0x40) input_rumble((int)r / 3, (v & 3) == 1); }
        return;
    }
    if (a >= 0x6800 && a < 0x683C) {
        u32 r = (a - 0x6800) / 4, c = r / 5; r %= 5;
        if (r == 0) {
            u32 old = s_exi[c][0];
            s_exi[c][0] = (v & 0x27F5) | (old & 0x80A & ~v);
            if ((old ^ v) & 0x380) exi_select((int)c, (v >> 7) & 7);
            exi_update();
        } else { s_exi[c][r] = v; if (r == 3 && (v & 1)) exi_go((int)c); }
        return;
    }
    if (a == 0x6C00) {
        u32 cnt = ai_count();
        if (v & 0x20) cnt = 0;
        s_ai_cnt = cnt; s_ai_base = rt_cycles();
        s_ai_cr = (v & 0x57) | (s_ai_cr & 8 & ~v);
        pi_set(INT_AI, (s_ai_cr & 0xC) == 0xC); return;
    }
    if (a == 0x6C04) { s_ai_vr = v; return; }
    if (a == 0x6C0C) { s_ai_it = v; return; }
}

// The serial interface polls the pads Y times per field, X lines apart (SIPOLL, set by the
// game). Polling less often makes PADRead report "no data", which games treat as neutral.
static void vi_tick(void) {
    vi_line();
    u32 l = s_line >= 263 ? s_line - 263 : s_line, x = s_si[12] >> 16 & 0x3FF, y = s_si[12] >> 8 & 0xFF;
    static u32 last; if (g_verbose && (x << 8 | y) != last) { last = x << 8 | y; rt_log("si: polling %u times per field, %u lines apart", y, x); }
    if (!x || !y) { if (l == 0) si_poll(); } else if (l % x == 0 && l / x < y) si_poll();
}

void hw_init(void) {
    g_aram = calloc(1, ARAM_SIZE);
    ev_register(EV_VI_LINE, vi_tick); ev_register(EV_DI, di_event); ev_register(EV_AIDMA, aidma_event);
    ev_register(EV_ARDMA, ardma_event); ev_register(EV_SI, si_event); ev_register(EV_EXI, exi_event);
    ev_at(EV_VI_LINE, LINE_CYCLES);
}
