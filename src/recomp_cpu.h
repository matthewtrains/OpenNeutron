// CPU header used by the DolRecomp-generated chunks (see DOLRECOMP_CPU_HEADER).
// It wraps DolRecomp's own cpu.h and swaps the hot memory helpers for inline ones.
#ifndef JN_RECOMP_CPU_H
#define JN_RECOMP_CPU_H
#include <stdlib.h>
#include <string.h>
#include "cpu/cpu.h"

#ifdef __cplusplus
extern "C" {
#endif
u32 rt_mftb(CPUState* cpu, u16 tbr, u32 cia);
#ifdef __cplusplus
}
#endif

// Cached (0x8) and uncached (0xC) mirrors both map onto main RAM.
#define JN_RAM_OFFSET(ea) (((ea) & ~0x40000000u) - 0x80000000u)

// The graphics FIFO port (0xCC008000) is written many thousand times per frame.
extern u8 g_gather[]; extern int g_gather_n;
void hw_gather_flush(void);
static __forceinline void jn_gather(const void* v, int size) {
    memcpy(g_gather + g_gather_n, v, size); g_gather_n += size;
    if (g_gather_n >= 32) hw_gather_flush();
}
#define JN_READ(name, type, swap, slow)                                   \
    static inline type name(CPUState* c, u32 ea) {                        \
        u32 off = JN_RAM_OFFSET(ea);                                      \
        if (off <= GC_MAIN_RAM_SIZE - sizeof(type)) {                     \
            type v; memcpy(&v, c->ram + off, sizeof v); return swap(v);   \
        }                                                                 \
        return slow(c, ea);                                               \
    }
#define JN_WRITE(name, type, swap, slow)                                  \
    static inline void name(CPUState* c, u32 ea, type v) {                \
        u32 off = JN_RAM_OFFSET(ea);                                      \
        if (off <= GC_MAIN_RAM_SIZE - sizeof(type)) {                     \
            v = swap(v); memcpy(c->ram + off, &v, sizeof v); return;      \
        }                                                                 \
        if (ea == 0xCC008000u) { v = swap(v); jn_gather(&v, sizeof v); return; } \
        slow(c, ea, v);                                                   \
    }
#define JN_ID(v) (v)
JN_READ(jn_read8, u8, JN_ID, mem_read8)
JN_READ(jn_read16, u16, __builtin_bswap16, mem_read16)
JN_READ(jn_read32, u32, __builtin_bswap32, mem_read32)
JN_READ(jn_read64, u64, __builtin_bswap64, mem_read64)
JN_WRITE(jn_write8, u8, JN_ID, mem_write8)
JN_WRITE(jn_write16, u16, __builtin_bswap16, mem_write16)
JN_WRITE(jn_write32, u32, __builtin_bswap32, mem_write32)
JN_WRITE(jn_write64, u64, __builtin_bswap64, mem_write64)

// ---- Fast floating point -------------------------------------------------
// Each jn_ function computes the common case in line and hands anything unusual
// (NaN, infinity, denormal results, rounding ties, 53-bit multiplicands) to
// DolRecomp's exact version. Register results are identical (tests/fp_test.c);
// the FPSCR result-class and inexact bits are not maintained, as the game never reads them.
#include <immintrin.h>
static __forceinline u64 jn_bits(f64 v) { return (u64)_mm_cvtsi128_si64(_mm_castpd_si128(_mm_set_sd(v))); }
// normal single-precision magnitude, or zero
static __forceinline bool jn_single_ok(f64 v) { u64 b = jn_bits(v) & 0x7FFFFFFFFFFFFFFFull; return b - 0x3810000000000000ull < 0x47EFFFFFE0000000ull - 0x3810000000000000ull || b == 0; }
static __forceinline bool jn_double_ok(f64 v) { u64 b = jn_bits(v) & 0x7FFFFFFFFFFFFFFFull; return b - 0x0010000000000000ull < 0x7FE0000000000000ull || b == 0; }
static __forceinline bool jn_c_ok(f64 c) { u64 b = jn_bits(c); return (b & 0x0FFFFFFFull) == 0 && ((b & 0x7FF0000000000000ull) || !(b << 1)); }
static __forceinline bool jn_no_tie(f64 v) { return (jn_bits(v) & 0x1FFFFFFFull) != 0x10000000ull; }
static __forceinline f64 jn_fmadd(f64 a, f64 c, f64 b) { return _mm_cvtsd_f64(_mm_fmadd_sd(_mm_set_sd(a), _mm_set_sd(c), _mm_set_sd(b))); }
#define JN_LIKELY(x) __builtin_expect(!!(x), 1)
#define JN_BIN1(name, slow, expr, extra)                                             \
    static __forceinline void name(CPUState* cpu, u8 d, u8 ra, u8 rb) {              \
        f64 a = cpu->fpr[ra], b = cpu->fpr[rb], r = expr;                            \
        if (JN_LIKELY(jn_single_ok(r) && (extra))) cpu->fpr[d] = cpu->ps1[d] = (f64)(f32)r; else slow(cpu, d, ra, rb); }
JN_BIN1(jn_fadds, ppc_fadds, a + b, 1)
JN_BIN1(jn_fsubs, ppc_fsubs, a - b, 1)
JN_BIN1(jn_fmuls, ppc_fmuls, a * b, jn_c_ok(b))
JN_BIN1(jn_fdivs, ppc_fdivs, a / b, jn_bits(b) << 1)
#define JN_BIN2(name, slow, expr, extra)                                             \
    static __forceinline void name(CPUState* cpu, u8 d, u8 ra, u8 rb) {              \
        f64 a = cpu->fpr[ra], b = cpu->fpr[rb], r = expr;                            \
        if (JN_LIKELY(jn_double_ok(r) && (extra))) cpu->fpr[d] = r; else slow(cpu, d, ra, rb); }
JN_BIN2(jn_fadd, ppc_fadd, a + b, 1)
JN_BIN2(jn_fsub, ppc_fsub, a - b, 1)
JN_BIN2(jn_fmul, ppc_fmul, a * b, 1)
JN_BIN2(jn_fdiv, ppc_fdiv, a / b, jn_bits(b) << 1)
static __forceinline void jn_frsp(CPUState* cpu, u8 d, u8 b) {
    f64 v = cpu->fpr[b]; if (JN_LIKELY(jn_single_ok(v))) cpu->fpr[d] = cpu->ps1[d] = (f64)(f32)v; else ppc_frsp(cpu, d, b);
}
static __forceinline bool jn_fma(CPUState* cpu, f64 a, f64 c, f64 b, bool single, bool subtract, bool negative, f64* out) {
    f64 r = jn_fmadd(a, c, subtract ? -b : b);
    if (single) { if (!JN_LIKELY(jn_single_ok(r) && jn_c_ok(c) && jn_no_tie(r))) return ppc_fma(cpu, a, c, b, single, subtract, negative, out); r = (f64)(f32)r; }
    else if (!JN_LIKELY(jn_double_ok(r))) return ppc_fma(cpu, a, c, b, single, subtract, negative, out);
    *out = negative ? -r : r; return true;
}
static __forceinline void jn_fcmp(CPUState* cpu, u8 crfd, f64 a, f64 b, bool ordered) {
    if (!JN_LIKELY(a == a && b == b)) { ppc_fcmp(cpu, crfd, a, b, ordered); return; }
    u32 v = a < b ? 8u : a > b ? 4u : 2u, sh = 4u * (7u - crfd); cpu->cr = (cpu->cr & ~(0xFu << sh)) | v << sh;
}
#define JN_PAIR(d, r0, r1) do { cpu->fpr[d] = (f64)(f32)(r0); cpu->ps1[d] = (f64)(f32)(r1); } while (0)
#define JN_PMUL(name, slow, C0, C1)                                                  \
    static __forceinline void name(CPUState* cpu, u8 d, u8 a, u8 c) {                \
        f64 c0 = C0, c1 = C1, r0 = cpu->fpr[a] * c0, r1 = cpu->ps1[a] * c1;          \
        if (JN_LIKELY(jn_single_ok(r0) && jn_single_ok(r1) && jn_c_ok(c0) && jn_c_ok(c1))) JN_PAIR(d, r0, r1); else slow(cpu, d, a, c); }
JN_PMUL(jn_ps_mul_op, ppc_ps_mul_op, cpu->fpr[c], cpu->ps1[c])
JN_PMUL(jn_ps_muls0, ppc_ps_muls0, cpu->fpr[c], cpu->fpr[c])
JN_PMUL(jn_ps_muls1, ppc_ps_muls1, cpu->ps1[c], cpu->ps1[c])
#define JN_PMADD(name, slow, C0, C1)                                                 \
    static __forceinline void name(CPUState* cpu, u8 d, u8 a, u8 c, u8 b) {          \
        f64 c0 = C0, c1 = C1, r0 = jn_fmadd(cpu->fpr[a], c0, cpu->fpr[b]), r1 = jn_fmadd(cpu->ps1[a], c1, cpu->ps1[b]); \
        if (JN_LIKELY(jn_single_ok(r0) && jn_single_ok(r1) && jn_c_ok(c0) && jn_c_ok(c1) && jn_no_tie(r0) && jn_no_tie(r1))) JN_PAIR(d, r0, r1); else slow(cpu, d, a, c, b); }
JN_PMADD(jn_ps_madds0, ppc_ps_madds0, cpu->fpr[c], cpu->fpr[c])
JN_PMADD(jn_ps_madds1, ppc_ps_madds1, cpu->ps1[c], cpu->ps1[c])
static __forceinline void jn_ps_madd_op(CPUState* cpu, u8 d, u8 a, u8 c, u8 b, bool subtract, bool negative) {
    f64 c0 = cpu->fpr[c], c1 = cpu->ps1[c], b0 = cpu->fpr[b], b1 = cpu->ps1[b];
    f64 r0 = jn_fmadd(cpu->fpr[a], c0, subtract ? -b0 : b0), r1 = jn_fmadd(cpu->ps1[a], c1, subtract ? -b1 : b1);
    if (JN_LIKELY(jn_single_ok(r0) && jn_single_ok(r1) && jn_c_ok(c0) && jn_c_ok(c1) && jn_no_tie(r0) && jn_no_tie(r1))) {
        if (negative) JN_PAIR(d, -r0, -r1); else JN_PAIR(d, r0, r1);
    } else ppc_ps_madd_op(cpu, d, a, c, b, subtract, negative);
}
// Quantized loads and stores. Scales are powers of two, so multiplying is exact.
static __forceinline f64 jn_pow2(int e) { union { u64 u; f64 f; } x; x.u = (u64)(1023 + e) << 52; return x.f; }
static __forceinline bool jn_f32_fast(u32 v) { return ((v >> 23) & 0xFF) - 1u < 254u || !(v << 1); }
static __forceinline f64 jn_f32(u32 v) { union { u32 u; f32 f; } x; x.u = v; return (f64)x.f; }
static __forceinline bool jn_psq_load(CPUState* cpu, u8 d, u32 ea, bool w, u8 g, bool indexed, u32 cia) {
    u32 q = cpu->gqr[g & 7] >> 16, off = JN_RAM_OFFSET(ea);
    if (JN_LIKELY(off <= GC_MAIN_RAM_SIZE - 8 && (cpu->hid2 & 0xA0000000u) == 0xA0000000u)) {
        const u8* p = cpu->ram + off; int s = (int)(q >> 8 & 63); s = -((s ^ 32) - 32); f64 a, b = 1.0;
        switch (q & 7) {
        case 0: { u32 x, y = 0; if (ea & 3) goto slow; memcpy(&x, p, 4); x = __builtin_bswap32(x); if (!w) { memcpy(&y, p + 4, 4); y = __builtin_bswap32(y); }
            if (!JN_LIKELY(jn_f32_fast(x) && jn_f32_fast(y))) goto slow; cpu->fpr[d] = jn_f32(x); cpu->ps1[d] = w ? 1.0 : jn_f32(y); return true; }
        case 4: a = p[0]; if (!w) b = p[1] * jn_pow2(s); break;
        case 6: a = (s8)p[0]; if (!w) b = (s8)p[1] * jn_pow2(s); break;
        case 5: { u16 x, y; memcpy(&x, p, 2); memcpy(&y, p + 2, 2); a = __builtin_bswap16(x); if (!w) b = __builtin_bswap16(y) * jn_pow2(s); break; }
        case 7: { u16 x, y; memcpy(&x, p, 2); memcpy(&y, p + 2, 2); a = (s16)__builtin_bswap16(x); if (!w) b = (s16)__builtin_bswap16(y) * jn_pow2(s); break; }
        default: goto slow;
        }
        cpu->fpr[d] = a * jn_pow2(s); cpu->ps1[d] = b; return true;
    }
slow:
    return ppc_psq_load(cpu, d, ea, w, g, indexed, cia);
}
static __forceinline bool jn_psq_store(CPUState* cpu, u8 r, u32 ea, bool w, u8 g, bool indexed, u32 cia) {
    f64 a = cpu->fpr[r], b = cpu->ps1[r];
    if (JN_LIKELY((cpu->gqr[g & 7] & 7) == 0 && !(ea & 3) && (cpu->hid2 & 0xA0000000u) == 0xA0000000u && jn_single_ok(a) && (w || jn_single_ok(b)))) {
        union { f32 f; u32 u; } x, y; x.f = (f32)a; jn_write32(cpu, ea, x.u);
        if (!w) { y.f = (f32)b; jn_write32(cpu, ea == 0xCC008000u ? ea : ea + 4, y.u); }
        return true;
    }
    return ppc_psq_store(cpu, r, ea, w, g, indexed, cia);
}

#ifndef JN_NO_CPU_MACROS
#define mem_read8 jn_read8
#define mem_read16 jn_read16
#define mem_read32 jn_read32
#define mem_read64 jn_read64
#define mem_write8 jn_write8
#define mem_write16 jn_write16
#define mem_write32 jn_write32
#define mem_write64 jn_write64
#define ppc_fadds jn_fadds
#define ppc_fsubs jn_fsubs
#define ppc_fmuls jn_fmuls
#define ppc_fdivs jn_fdivs
#define ppc_fadd jn_fadd
#define ppc_fsub jn_fsub
#define ppc_fmul jn_fmul
#define ppc_fdiv jn_fdiv
#define ppc_frsp jn_frsp
#define ppc_fma jn_fma
#define ppc_fcmp jn_fcmp
#define ppc_ps_mul_op jn_ps_mul_op
#define ppc_ps_muls0 jn_ps_muls0
#define ppc_ps_muls1 jn_ps_muls1
#define ppc_ps_madds0 jn_ps_madds0
#define ppc_ps_madds1 jn_ps_madds1
#define ppc_ps_madd_op jn_ps_madd_op
#define ppc_psq_load_inline jn_psq_load
#define ppc_psq_store_inline jn_psq_store
#define ppc_mftb rt_mftb
#endif
#endif
