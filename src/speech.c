// Who is talking, and how wide open the mouth should be. Every spoken line on the disc is listed at the front of its
// level's speech file with its name and its own set of decoding coefficients. The mixer sees those coefficients in the
// voice that plays the line, which tells the line; the first three letters of its name are the speaker.
#include "runtime.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct { u8 coef[32]; char who[4]; } Line;
static Line s_line[1024]; static int s_n = -1, s_cur = -1;
static float s_low, s_env, s_peak; static u32 s_last;

static void load(void) {
    s_n = 0;
    for (int l = 1; l <= 9; l++) {
        char p[64]; snprintf(p, sizeof p, "Speech/Level%d/Level%d.sgc", l, l); u32 off, len; if (!disc_find(p, &off, &len)) continue;
        u8 h[64]; for (u32 o = 0; o + 64 <= len && s_n < 1024; o += 64) { if (!disc_read(off + o, h, 64) || memcmp(h + 7, ".DSP", 5)) break; memcpy(s_line[s_n].coef, h + 32, 32); memcpy(s_line[s_n++].who, h, 3); }
    }
    if (g_verbose) rt_log("speech: %d lines", s_n);
}
int speech_voice(const u16* coef) {      // is this voice playing a spoken line?
    if (s_n < 0) load();
    u8 b[32]; for (int i = 0; i < 16; i++) write_be16(b + i * 2, coef[i]);
    for (int i = 0, k = s_cur < 0 ? 0 : s_cur; i < s_n; i++, k = k + 1 < s_n ? k + 1 : 0) if (!memcmp(s_line[k].coef, b, 32)) {
        if (k != s_cur) { s_cur = k; s_env = s_low = 0; s_peak = 1500; } s_last = g_vi_fields; return 1;
    }
    return 0;
}
void speech_sound(const s16* s, int n) {        // 32 samples a millisecond
    float e = 0; for (int i = 0; i < n; i++) { s_low += (s[i] - s_low) * 0.18f; e += s_low * s_low; }      // vowels open the mouth, hissing sounds do not
    e = sqrtf(e / n); if (e > s_peak) s_peak = e; else s_peak += (1500 - s_peak) * 0.0002f;
    s_env += (e - s_env) * (e > s_env ? 0.06f : 0.025f);
}
const char* speech_now(float* open) {
    if (s_cur < 0 || g_vi_fields - s_last > 4) return NULL;
    float v = (s_env / s_peak - 0.06f) * 1.7f; *open = v < 0 ? 0 : v > 1 ? 1 : v; return s_line[s_cur].who;
}
