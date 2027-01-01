// Runs the recompiled code: dispatch loop, exceptions, timing and special registers.
#define DOLRECOMP_CPU_HEADER "recomp_cpu.h"
#include "runtime.h"
#include <math.h>
#include "generated.h"
#include "game.h"
#include <stdio.h>
#include <intrin.h>
#include <stdlib.h>

CPUState g_cpu;
static u32 s_spr[1024];
static u64 s_now, s_slice_end;      // guest cycles
static s64 s_slice;
static u64 s_ev[EV_COUNT];
static EventFn s_evfn[EV_COUNT];
static s64 s_tb_offset;

#define MSR_EE 0x8000u

u64 rt_cycles(void) { return s_now + (u64)(s_slice - g_cpu.downcount); }
// For an interrupt that cannot wait: loops leave once they are this far over their time. The clock does not move.
void cpu_interrupt_soon(void) { s64 t = s_slice - g_cpu.downcount; g_cpu.downcount = -(1 << 24); s_slice = t + g_cpu.downcount; }

void rt_request_resched(void) {
    s_now = rt_cycles();
    s_slice = 0;
    g_cpu.downcount = 0;
}

void ev_register(int id, EventFn fn) { s_evfn[id] = fn; s_ev[id] = ~0ull; }
void ev_at(int id, u64 c) { s_ev[id] = c; if (c < s_slice_end) rt_request_resched(); }
void ev_in(int id, u64 d) { ev_at(id, rt_cycles() + d); }
void ev_cancel(int id) { s_ev[id] = ~0ull; }

static u64 timebase(void) { return rt_cycles() / TB_DIV + s_tb_offset; }
void cpu_set_clock(u32 seconds) { s_tb_offset = (s64)seconds * 40500000 - (s64)(rt_cycles() / TB_DIV); }    // the console's start-up program does this

u32 rt_mftb(CPUState* cpu, u16 tbr, u32 cia) {
    (void)cpu; (void)cia;
    u64 tb = timebase();
    return tbr == 269 ? (u32)(tb >> 32) : (u32)tb;
}

static int s_dec_pending;
static u64 s_dec_zero;              // timebase value at which DEC crosses zero
static void dec_event(void) { s_dec_pending = 1; }
static void dec_write(u32 v) {
    s_dec_zero = timebase() + v;
    if ((s32)v < 0) { ev_cancel(EV_DEC); return; }
    s_dec_pending = 0;
    ev_in(EV_DEC, (u64)v * TB_DIV + TB_DIV);
}

static u32 spr_read(CPUState* c, u16 spr, u32 cia) {
    (void)c; (void)cia;
    switch (spr) {
    case 22: return (u32)(s_dec_zero - timebase());
    case 268: case 284: return (u32)timebase();
    case 269: case 285: return (u32)(timebase() >> 32);
    case 287: return PPC_GEKKO_PVR;
    case 1009: return 0x80000000u;  // HID1 PLL
    }
    return s_spr[spr & 1023];
}

static void spr_write(CPUState* c, u16 spr, u32 v, u32 cia) {
    (void)cia;
    switch (spr) {
    case 22: dec_write(v); return;
    case 284: s_tb_offset += (s64)((timebase() & ~0xFFFFFFFFull) | v) - (s64)timebase(); return;
    case 285: s_tb_offset += (s64)(((u64)v << 32) | (u32)timebase()) - (s64)timebase(); return;
    case 1017: v &= ~2u; break;     // L2CR: invalidate completes at once
    case 921: hw_gather_reset(); break;     // WPAR: empties the write-gather buffer
    case 923:                       // DMA_L: locked-cache DMA trigger
        if (v & 2) {
            u32 len = ((s_spr[922] & 31) << 2 | ((v >> 2) & 3)) * 32;
            u32 mem = s_spr[922] & ~31u, lc = v & ~31u;
            if (!len) len = 4096;
            for (u32 i = 0; i < len; i += 4) {
                if (v & 0x10) mem_write32(c, lc + i, mem_read32(c, mem + i));
                else mem_write32(c, mem + i, mem_read32(c, lc + i));
            }
            v &= ~2u;
        }
        break;
    }
    s_spr[spr & 1023] = v;
}

static u8 s_locked[0x4000];

static u64 ext_read(CPUState* c, u32 ea, u8 size) {
    u32 hi = ea >> 28;
    if (hi == 0xE && (ea & 0x0FFFFFFF) < sizeof s_locked - 7) {
        const u8* p = s_locked + (ea & 0x3FFF);
        return size == 1 ? p[0] : size == 2 ? read_be16(p) : size == 4 ? read_be32(p) : read_be64(p);
    }
    if ((ea >> 24) == 0xCC) {
        if (size == 8) { u64 a = hw_read(ea, 4); return a << 32 | hw_read(ea + 4, 4); }
        return hw_read(ea, size);
    }
    if ((ea >> 24) == 0xC8) return gx_peek(ea);
    if (ea < GC_MAIN_RAM_SIZE - 8) {    // real-mode access from exception code
        const u8* p = c->ram + ea;
        return size == 1 ? p[0] : size == 2 ? read_be16(p) : size == 4 ? read_be32(p) : read_be64(p);
    }
    static int warned;
    if (warned++ < 40) rt_log("warn: read%u of unmapped %08X at pc=%08X lr=%08X", size * 8, ea, c->pc, c->lr);
    return 0;
}

static void ext_write(CPUState* c, u32 ea, u64 v, u8 size) {
    if ((ea >> 24) == 0xCC) {
        if ((ea & 0xFFFFE0) == 0x8000) { hw_gather_write(v, size); return; }
        if (size == 8) { hw_write(ea, (u32)(v >> 32), 4); hw_write(ea + 4, (u32)v, 4); }
        else hw_write(ea, (u32)v, size);
        return;
    }
    u8* p = NULL;
    if ((ea >> 28) == 0xE && (ea & 0x0FFFFFFF) < sizeof s_locked - 7) p = s_locked + (ea & 0x3FFF);
    else if (ea < GC_MAIN_RAM_SIZE - 8) p = c->ram + ea;
    else if ((ea >> 24) == 0xC8) { if (size == 4) gx_poke(ea, (u32)v); return; }
    if (!p) {
        static int warned;
        if (warned++ < 40) rt_log("warn: write%u of unmapped %08X=%llX at pc=%08X lr=%08X", size * 8, ea, v, c->pc, c->lr);
        return;
    }
    if (size == 1) *p = (u8)v; else if (size == 2) write_be16(p, (u16)v);
    else if (size == 4) write_be32(p, (u32)v); else write_be64(p, v);
}

// Instructions DolRecomp leaves to the host: SPR moves it does not model and cache ops.
static void fallback(CPUState* c, u32 raw, u32 cia) {
    u32 op = raw >> 26, xo = (raw >> 1) & 0x3FF, d = (raw >> 21) & 31, a = (raw >> 16) & 31, b = (raw >> 11) & 31;
    u16 spr = (u16)(((raw >> 16) & 31) | ((raw >> 6) & 0x3E0));
    c->pc = cia + 4;
    if (op == 31) switch (xo) {
    case 339:
        c->gpr[d] = spr_read(c, spr, cia); return;
    case 467:
        spr_write(c, spr, c->gpr[d], cia); return;
    case 595: c->gpr[d] = c->sr[a & 15]; return;
    case 210: c->sr[a & 15] = c->gpr[d]; return;
    case 1014: {
        u32 ea = ((a ? c->gpr[a] : 0) + c->gpr[b]) & ~31u;
        for (int i = 0; i < 32; i += 4) mem_write32(c, ea + i, 0);
        return; }
    case 54: case 86: case 470: case 982: case 278: case 246: case 598: case 854: case 566:
        return;                     // cache maintenance and sync have no effect here
    }
    rt_log("fatal: unhandled instruction %08X at %08X", raw, cia);
    g_quit = 2;
}

// The SDK copies its exception stub to each low-memory vector and patches in the
// exception number. RAM code is not recompiled, so this is that stub, natively.
static void run_vector(u32 vec) {
    static const u8 index[0x18] = {0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 0, 0, 9, 10, 0, 11, 0, 0, 0, 12, 13, 0, 0, 14};
    CPUState* c = &g_cpu;
    u32 slot = vec >> 8;
    if (slot == 0xC) { ppc_rfi(c, vec); return; }   // syscall: only used as a barrier
    u32 exc = slot < 0x18 ? index[slot] : 0;
    u8* ctx = ram_ptr(read_be32(ram_ptr(0xC0)));
    write_be32(ctx + 12, c->gpr[3]); write_be32(ctx + 16, c->gpr[4]); write_be32(ctx + 20, c->gpr[5]);
    write_be16(ctx + 418, read_be16(ctx + 418) | 2);
    write_be32(ctx + 128, c->cr); write_be32(ctx + 132, c->lr); write_be32(ctx + 136, c->ctr);
    write_be32(ctx + 140, c->xer); write_be32(ctx + 408, c->srr0); write_be32(ctx + 412, c->srr1);
    s_spr[272] = c->gpr[4];
    if (exc != 4 && exc != 8 && exc != 7) {
        rt_log("guest exception %u: srr0=%08X srr1=%08X lr=%08X dar=%08X", exc, c->srr0, c->srr1, c->lr, c->dar);
    }
    c->gpr[5] = c->srr1;
    c->gpr[3] = exc;
    c->gpr[4] = read_be32(ram_ptr(0xD4));
    u32 recoverable = c->srr1 & 2;
    c->msr |= 0x30;
    c->srr1 = c->msr;
    c->gpr[5] = recoverable ? read_be32(ram_ptr(0x3000 + exc * 4)) : GAME_DEFAULT_EXC_HANDLER;
    c->pc = c->gpr[5];
}

static void trace_dump(void);
static u32 s_trace[64]; static u32 s_tracei;

void cpu_start(u32 entry);
float g_extra = 1.35f;
#ifdef GAME_VIEW_WINDOW
// RwCameraSetViewWindow(camera, {half width, half height}): a scene that is seen in 4:3 is seen in 16:9, so that everything
// in the wider picture is also drawn. The new numbers go below the stack, as the game may use its own again.
int g_wide;
static void widen_view(CPUState* c) {
    u32 v = c->gpr[4], t = c->gpr[1] - 64; if (!ram_ok(v, 8) || !ram_ok(t, 8)) return;
    u32 a = read_be32(ram_ptr(v)), b = read_be32(ram_ptr(v + 4)); float x, y; memcpy(&x, &a, 4); memcpy(&y, &b, 4);
    if (!(y > 0.01f && y < 8 && x > y * 1.2f && x < y * 1.5f)) return;
    x *= 4 / 3.0f * g_extra; memcpy(&a, &x, 4); write_be32(ram_ptr(t), a); write_be32(ram_ptr(t + 4), b); c->gpr[4] = t;
}
#else
int g_wide;
#endif
static void enter_exception(u32 vector) {
    ppc_take_exception(&g_cpu, 0, vector, g_cpu.pc, 0);
}

static void run_events(void) {
    for (;;) {
        int best = -1;
        for (int i = 0; i < EV_COUNT; i++) if (s_ev[i] <= s_now && (best < 0 || s_ev[i] < s_ev[best])) best = i;
        if (best < 0) return;
        s_ev[best] = ~0ull;
        s_evfn[best]();
    }
}

static u64 next_event(void) {
    u64 n = s_now + 1000000;
    for (int i = 0; i < EV_COUNT; i++) if (s_ev[i] < n) n = s_ev[i];
    return n;
}

u32 g_idle_pc = GAME_IDLE_PC;     // skipping the OS idle loop jumps to the next event

static struct Prof { u32 pc; u64 n, cyc, t; } *s_prof;
static int prof_cmp(const void* a, const void* b) { u64 x = ((const struct Prof*)a)->t, y = ((const struct Prof*)b)->t; return x < y ? 1 : x > y ? -1 : 0; }
static void prof_dump(void) {
    if (!s_prof) return; u64 t = 1, cyc = 1, n = 0;
    for (int i = 0; i < 65536; i++) { t += s_prof[i].t; cyc += s_prof[i].cyc; n += s_prof[i].n; }
    qsort(s_prof, 65536, sizeof *s_prof, prof_cmp); rt_log("profile: %llu dispatches, %llu guest cycles", n, cyc);
    for (int i = 0; i < 40 && s_prof[i].pc; i++) rt_log("  %08X host %4.1f%% guest %4.1f%% calls %llu", s_prof[i].pc, 100.0 * s_prof[i].t / t, 100.0 * s_prof[i].cyc / cyc, s_prof[i].n);
}
// The game's memcpy goes byte by byte. This does the same in one step and takes as long in game time.
static int copy_block(CPUState* c) {
    u32 to = c->gpr[3], from = c->gpr[4], n = c->gpr[5]; if (!n || !ram_ok(to, n) || !ram_ok(from, n)) return 0;
    memmove(ram_ptr(to), ram_ptr(from), n); c->downcount -= 9 + 4 * (s64)n; c->gpr[5] = 0; c->pc = c->lr & ~3u; return 1;
}
#ifdef GAME_HUD_PLACE
// An item of the status display is so far from the left or the right edge (r4: 0 left, 1 middle, 2 right). In 16:9 the edges are
// a sixth of 640 further out. Items are always made for that, and are moved when the picture is 4:3: each part of one has its
// place written down, and thirds tell such places from other numbers.
static struct { u32 at, side, born, moved[32]; int n, narrow; float x; } s_hud[64]; static u32 s_nhud;
static float word_f(u32 a) { u32 v = _byteswap_ulong(*(u32*)ram_ptr(a)); float f; memcpy(&f, &v, 4); return f; }
static void add_f(u32 a, float d) { float f = word_f(a) + d; u32 v; memcpy(&v, &f, 4); *(u32*)ram_ptr(a) = _byteswap_ulong(v); }
static void hud_item(CPUState* c) {
    u32 a = c->gpr[3], i = 0; c->fpr[1] = c->ps1[1] = (float)(c->fpr[1] - 320 / 3.0);
    while (i < s_nhud && i < 64 && s_hud[i].at != a) i++; if (i >= 64 || i == s_nhud) i = s_nhud++ % 64;
    s_hud[i].at = a; s_hud[i].side = c->gpr[4]; s_hud[i].born = g_vi_fields; s_hud[i].n = s_hud[i].narrow = 0; s_hud[i].x = (float)c->fpr[1];
}
void cpu_shape_field(void) {
    for (u32 i = 0; i < s_nhud && i < 64; i++) {
        u32 a = s_hud[i].at; if (s_hud[i].narrow == !g_wide || g_vi_fields < s_hud[i].born + 3) continue; float d = g_wide ? -320 / 3.0f : 320 / 3.0f, by = s_hud[i].side ? -d : d;
        if (!ram_ok(a, 80) || _byteswap_ulong(*(u32*)ram_ptr(a + 56)) != s_hud[i].side || fabsf(word_f(a + 64) - s_hud[i].x) > 0.01f) { s_hud[i].narrow = !g_wide; s_hud[i].x = 1e9f; continue; }      // it is gone
        if (!g_wide) {
            u32 end = a + 0x2A0; for (u32 k = 0; k < s_nhud && k < 64; k++) if (s_hud[k].at > a && s_hud[k].at < end) end = s_hud[k].at;
            float x = word_f(a + 36); s_hud[i].n = 0;
            for (u32 p = a + 36; p < end && ram_ok(p, 4) && s_hud[i].n < 32; p += 4) { float v = word_f(p); if (p != a + 64 && fabsf(v) > 2 && fabsf(v - x) < 200 && fabsf(v - roundf(v)) > 0.3f && fabsf(v * 3 - roundf(v * 3)) < 0.01f) s_hud[i].moved[s_hud[i].n++] = p; }
        }
        for (int k = 0; k < s_hud[i].n; k++) add_f(s_hud[i].moved[k], by);
        add_f(a + 64, d); s_hud[i].x += d; s_hud[i].narrow = !g_wide;
    }
}
#else
void cpu_shape_field(void) {}
#endif
void cpu_run(void) {
    u32 prof_from = getenv("JN_PROF") ? strtoul(getenv("JN_PROF"), NULL, 0) : ~0u;
    CPUState* c = &g_cpu;
    if (getenv("JN_NOIDLE")) g_idle_pc = 0;
    while (!g_quit) {
        if (!s_prof && g_vi_fields >= prof_from) s_prof = calloc(65536, sizeof *s_prof);
        s_now = rt_cycles(); s_slice = 0; c->downcount = 0;
        run_events();
        u64 n = next_event();
        s_slice_end = n;
        s_slice = (s64)(n - s_now);
        c->downcount = s_slice;
        while (c->downcount > 0) {
            if (c->msr & MSR_EE) {
                if (pi_pending()) enter_exception(0x500);
                else if (s_dec_pending) { s_dec_pending = 0; enter_exception(0x900); }
            }
            u32 pc = c->pc;
            s_trace[s_tracei++ & 63] = pc;
            DolRecompFunction fn = dolrecomp_find_original(pc);
            if (fn) {
                if (pc == g_idle_pc) { c->downcount = 0; }
#ifdef GAME_LOADER_WAIT
                // Files are unpacked in turns that end at the next screen refresh, a thirtieth of a second apart. That is
                // just short of two refreshes, so each turn would be over at once; a console is saved by its slower memory.
                if (pc == GAME_LOADER_WAIT) c->fpr[1] = c->ps1[1] = 1e9;
#endif
#ifdef GAME_VIEW_WINDOW
                if (pc == GAME_VIEW_WINDOW && g_wide) widen_view(c);
#endif
#ifdef GAME_HUD_PLACE
                // An item of the status display, so far from the left or the right edge (r4: 0 left, 1 middle, 2 right). In 16:9 the edges are further out.
                if (pc == GAME_HUD_PLACE && c->lr == GAME_HUD_PLACE_LR && c->gpr[4] != 1) hud_item(c);
#endif
#ifdef GAME_CULL_TAN
                // The tangent of half the camera angle, asked for to decide what is in view. 16:9 shows a third more to the sides.
                if (pc == GAME_CULL_TAN && c->lr == GAME_CULL_TAN_LR && g_wide) c->fpr[1] = c->ps1[1] = atan(tan(c->fpr[1]) * 4 / 3 * g_extra);
#endif
#ifdef GAME_HANIM_UPDATE
                if (pc == GAME_HANIM_UPDATE) motion_skeleton(c->gpr[3]);
#endif
                if (pc == GAME_MEMCPY && copy_block(c)) continue;
                if (s_prof) {           // JN_PROF=1: where guest and host time goes
                    s64 d0 = c->downcount; u64 t0 = __rdtsc(); fn(c);
                    u32 h = pc >> 2 & 0xFFFF; while (s_prof[h].pc && s_prof[h].pc != pc) h = (h + 1) & 0xFFFF;
                    s_prof[h].pc = pc; s_prof[h].n++; s_prof[h].t += __rdtsc() - t0; if (d0 > c->downcount) s_prof[h].cyc += d0 - c->downcount;
                } else fn(c);
#ifdef GAME_FIRST_MOVIE
                // The start-up movies are being listed and the first ("Licensed by Nintendo") has just been put in its place.
                // Counting from -1 puts the next one in the same place.
                if (c->pc == GAME_FIRST_MOVIE) { u32 n = c->gpr[31] + GAME_MOVIE_COUNT; if (ram_ok(n, 4) && !*(u32*)ram_ptr(n)) *(u32*)ram_ptr(n) = ~0u; }
#endif
#ifdef GAME_DRAW_POLL
                // Drawing is done at once here, so a "no" stays a "no" until the next hardware event. Where the game asks again
                // and again (cmpwi r3,0; beq back to the question, 4182FFF4), go straight there.
                if (pc == GAME_DRAW_POLL && !c->gpr[3] && ram_ok(c->pc, 8) && *(u32*)ram_ptr(c->pc + 4) == 0xF4FF8241u) c->downcount = 0;
#endif
                c->exception = 0;   // state already points at the vector
            } else if (pc < 0x1800) run_vector(pc);
            else if (pc == 0x81300000u) {   // the game restarts the console: OSResetSystem jumps to the boot loader
                rt_log("game restarted itself");
                u32 e = disc_boot(); if (!e) { g_quit = 2; break; }
                s_dec_pending = 0; ev_cancel(EV_DEC); cpu_start(e);
            }
            else if (jimmy_pc(pc)) c->pc = jimmy_hook(c);
            else if (pc < GC_MAIN_RAM_SIZE) c->pc = pc | 0x80000000u;
            else {
                rt_log("fatal: jump to non-recompiled address %08X (lr=%08X r3=%08X)", pc, c->lr, c->gpr[3]);
                trace_dump(); g_quit = 2; break;
            }
            if (g_quit) break;
        }
    }
}

static void trace_dump(void) {
    char line[700]; int n = 0;
    for (u32 i = 0; i < 64; i++) n += snprintf(line + n, sizeof line - n, "%08X%c", s_trace[(s_tracei + i) & 63], i % 8 == 7 ? '\n' : ' ');
    rt_log("recent pcs:\n%s", line);
}
void cpu_dump(void) {
    prof_dump();
    rt_log("pc=%08X lr=%08X msr=%08X r1=%08X r3=%08X cycles=%llu", g_cpu.pc, g_cpu.lr, g_cpu.msr, g_cpu.gpr[1], g_cpu.gpr[3], rt_cycles());
    u32 sp = g_cpu.gpr[1];
    for (int i = 0; i < 12 && ram_ok(sp, 8) && sp >= 0x80000000u; i++) {
        u32 next = read_be32(ram_ptr(sp));
        if (!ram_ok(next, 8) || next < 0x80000000u) break;
        rt_log("  frame %08X ret %08X", next, read_be32(ram_ptr(next + 4)));
        sp = next;
    }
    if (getenv("JN_RAMDUMP")) { FILE* f = fopen(getenv("JN_RAMDUMP"), "wb"); if (f) { fwrite(g_cpu.ram, 1, GC_MAIN_RAM_SIZE, f); fclose(f); } }
    if (getenv("JN_PEEK")) { u32 a = strtoul(getenv("JN_PEEK"), NULL, 16); if (a < 0x10000) a = g_cpu.gpr[13] - a; rt_log("peek %08X = %08X", a, ram_ok(a, 4) ? read_be32(ram_ptr(a)) : 0); }
    trace_dump();
}

int cpu_setup(void) {
    if (!cpu_init(&g_cpu)) return 0;
    g_cpu.external_read = ext_read;
    g_cpu.external_write = ext_write;
    g_cpu.instruction_fallback = fallback;
    g_cpu.spr_read = spr_read;
    g_cpu.spr_write = spr_write;
    ev_register(EV_DEC, dec_event);
    return 1;
}

void cpu_start(u32 entry) {
    g_cpu.pc = entry;
    g_cpu.msr = 0x00002032u;        // FP, IR, DR, RI
    g_cpu.hid2 = PPC_HID2_LSQE | PPC_HID2_PSE | PPC_HID2_LCE;
    s_spr[1008] = 0x0011C464u;
}
// Runs one function of the game by itself, with nothing else of the console going (for reading movies, see movie.cpp)
u32 cpu_call(u32 fn, const u32* args, int n) {
    CPUState* c = &g_cpu; const u32 back = 0x00F10000u; cpu_start(fn); c->msr &= ~(u32)MSR_EE; c->lr = back; c->gpr[1] = 0x817F0000u; c->gpr[2] = GAME_R2; c->gpr[13] = GAME_R13;
    for (int i = 0; i < n; i++) c->gpr[3 + i] = args[i];
    while (c->pc != back) {
        c->downcount = 1 << 30; DolRecompFunction f = dolrecomp_find_original(c->pc);
        if (!f) { rt_log("movie decoder: jump to %08X", c->pc); return ~0u; }
        if (c->pc == GAME_MEMCPY && copy_block(c)) continue; f(c); c->exception = 0;
    }
    return c->gpr[3];
}
