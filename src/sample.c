// Sampling profiler (JN_SAMPLE=<first field>): reports which host functions the main thread spends time in.
#include "runtime.h"
#include <windows.h>
#include <mmsystem.h>
#include <dbghelp.h>
#include <stdio.h>
#include <stdlib.h>
#define MAXS 60000
static DWORD64 s_rip[MAXS]; static u32 s_pc[MAXS]; static volatile LONG s_n, s_stop; static HANDLE s_main, s_thr; static u32 s_from;
static DWORD WINAPI sampler(void* u) {
    (void)u; timeBeginPeriod(1);
    while (!s_stop) {
        Sleep(1); if (g_vi_fields < s_from || s_n >= MAXS) continue;
        CONTEXT c; c.ContextFlags = CONTEXT_CONTROL;
        if (SuspendThread(s_main) == (DWORD)-1) continue;
        if (GetThreadContext(s_main, &c)) { s_rip[s_n] = c.Rip; s_pc[s_n] = g_cpu.pc; s_n++; }
        ResumeThread(s_main);
    }
    timeEndPeriod(1); return 0;
}
void sample_start(void) {
    const char* e = getenv("JN_SAMPLE"); if (!e) return; s_from = strtoul(e, NULL, 0);
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &s_main, 0, FALSE, DUPLICATE_SAME_ACCESS);
    s_thr = CreateThread(NULL, 0, sampler, NULL, 0, NULL);
}
struct Row { char n[100]; u32 c; };
static int rcmp(const void* a, const void* b) { return (int)((const struct Row*)b)->c - (int)((const struct Row*)a)->c; }
void sample_report(void) {
    if (!s_thr) return; s_stop = 1; WaitForSingleObject(s_thr, 1000);
    HANDLE p = GetCurrentProcess(); SymSetOptions(SYMOPT_UNDNAME); SymInitialize(p, NULL, TRUE);
    static struct Row r[4000]; int nr = 0; union { SYMBOL_INFO s; char b[sizeof(SYMBOL_INFO) + 300]; } y;
    for (LONG i = 0; i < s_n; i++) {
        char nm[100] = "?"; memset(&y, 0, sizeof y); y.s.SizeOfStruct = sizeof(SYMBOL_INFO); y.s.MaxNameLen = 299; DWORD64 d;
        if (SymFromAddr(p, s_rip[i], &d, &y.s)) snprintf(nm, sizeof nm, "%.95s", y.s.Name);
        int k = 0; while (k < nr && strcmp(r[k].n, nm)) k++;
        if (k == nr) { if (nr == 4000) continue; strcpy(r[nr++].n, nm); } r[k].c++;
    }
    qsort(r, nr, sizeof *r, rcmp); rt_log("samples: %ld", s_n);
    for (int i = 0; i < nr && i < 45; i++) rt_log("  %5.1f%% %s", 100.0 * r[i].c / s_n, r[i].n);
}
