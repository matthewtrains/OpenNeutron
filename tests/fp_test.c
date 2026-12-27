// Checks the inline arithmetic in recomp_cpu.h against DolRecomp's exact versions.
#define JN_NO_CPU_MACROS
#include "recomp_cpu.h"
#include <stdio.h>
u8 g_gather[64]; int g_gather_n; void hw_gather_flush(void) { g_gather_n = 0; }
u32 rt_mftb(CPUState* c, u16 t, u32 i) { (void)c; (void)t; (void)i; return 0; }
static u64 st = 88172645463325252ull; static u64 rnd(void) { st ^= st << 13; st ^= st >> 7; st ^= st << 17; return st * 0x2545F4914F6CDD1Dull; }
static f64 val(void) {
    union { u64 u; f64 d; } x; union { u32 u; f32 f; } y; u64 r = rnd(), k = rnd() >> 60;
    static const u64 sp[] = {0, 0x8000000000000000ull, 0x7FF0000000000000ull, 0xFFF0000000000000ull, 0x7FF8000000000001ull, 0x7FF0000000000001ull, 1, 0x380FFFFFFFFFFFFFull, 0x47EFFFFFE0000000ull, 0x3810000000000000ull, 0x36A0000000000000ull};
    if (k == 0) { x.u = sp[r % 11]; return x.d; }
    if (k == 1) { x.u = r; return x.d; }
    if (k == 2) { y.u = (u32)r; return y.f; }
    if (k < 5) { x.u = (r & 0x800FFFFFFFFFFFFFull) | (u64)(1013 + (r >> 52 & 15)) << 52; return x.d; }
    y.u = ((u32)r & 0x807FFFFFu) | (u32)(117 + (r >> 40 & 15)) << 23; return y.f;
}
static CPUState A, B; static u8 ma[GC_MAIN_RAM_SIZE], mb[GC_MAIN_RAM_SIZE]; static u64 bad, n;
static void check(const char* op, int fast) {
    (void)fast; n++;
    if (memcmp(A.fpr, B.fpr, sizeof A.fpr) || memcmp(A.ps1, B.ps1, sizeof A.ps1) || A.cr != B.cr || A.exception != B.exception || memcmp(ma + 0x1000, mb + 0x1000, 32)) {
        if (bad++ < 12) printf("%s differs: a=%.17g b=%.17g c=%.17g -> %016llX / %016llX  ps1 %016llX / %016llX\n", op, B.fpr[2], B.fpr[3], B.fpr[4], jn_bits(A.fpr[1]), jn_bits(B.fpr[1]), jn_bits(A.ps1[1]), jn_bits(B.ps1[1]));
    }
}
#define T(fast, slow) do { init(); fast; { CPUState* t = &B; (void)t; } slow; check(#slow, 1); } while (0)
static u32 fps;
static void init(void) {
    for (int i = 1; i < 5; i++) { A.fpr[i] = B.fpr[i] = val(); A.ps1[i] = B.ps1[i] = val(); }
    A.cr = B.cr = (u32)rnd(); A.fpscr = B.fpscr = fps; A.exception = B.exception = 0;
    u64 q = rnd(); static const u8 ty[] = {0, 0, 0, 4, 5, 6, 7, 0}; A.gqr[1] = B.gqr[1] = (u32)(q & 0x3F003F00u) | ty[q >> 40 & 7] | (u32)ty[q >> 44 & 7] << 16;
    for (int i = 0; i < 4; i++) { u32 v; f32 f = (f32)val(); memcpy(&v, &f, 4); if (rnd() & 1) v = _byteswap_ulong(v); else v = (u32)rnd(); memcpy(ma + 0x1000 + i * 4, &v, 4); memcpy(mb + 0x1000 + i * 4, &v, 4); }
}
int main(void) {
    A.ram = ma; B.ram = mb; A.ram_size = B.ram_size = GC_MAIN_RAM_SIZE; A.hid2 = B.hid2 = 0xE0000000u; A.msr = B.msr = 0x2000;
    for (int i = 0; i < 1500000; i++) {
        fps = i & 1 ? 4 : 0; u32 ea = 0x80001000u + (u32)(rnd() & 7); if (rnd() & 3) ea &= ~3u; bool w = rnd() & 1, sub = rnd() & 1, neg = rnd() & 1, one = rnd() & 1; f64 r;
#define B3(f) T(jn_##f(&A, 1, 2, 3), ppc_##f(&B, 1, 2, 3))
#define B4(f) T(jn_##f(&A, 1, 2, 3, 4), ppc_##f(&B, 1, 2, 3, 4))
        B3(fadds); B3(fsubs); B3(fmuls); B3(fdivs); B3(fadd); B3(fsub); B3(fmul); B3(fdiv); B3(ps_mul_op); B3(ps_muls0); B3(ps_muls1); B4(ps_madds0); B4(ps_madds1);
        T(jn_frsp(&A, 1, 2), ppc_frsp(&B, 1, 2));
        T(jn_ps_madd_op(&A, 1, 2, 3, 4, sub, neg), ppc_ps_madd_op(&B, 1, 2, 3, 4, sub, neg));
        T(jn_fcmp(&A, 2, A.fpr[2], A.fpr[3], w), ppc_fcmp(&B, 2, B.fpr[2], B.fpr[3], w));
        T({ if (jn_fma(&A, A.fpr[2], A.fpr[3], A.fpr[4], one, sub, neg, &r)) A.fpr[1] = r; }, { if (ppc_fma(&B, B.fpr[2], B.fpr[3], B.fpr[4], one, sub, neg, &r)) B.fpr[1] = r; });
        T(jn_psq_load(&A, 1, ea, w, 1, false, 0), ppc_psq_load(&B, 1, ea, w, 1, false, 0));
        T(jn_psq_store(&A, 2, ea, w, 1, false, 0), ppc_psq_store(&B, 2, ea, w, 1, false, 0));
    }
    printf("%llu checks, %llu differences\n", n, bad); return bad != 0;
}
