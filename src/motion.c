// Smoother body movement. The games go from one stored pose to the next in straight lines, so at every pose the limbs change
// speed all at once. Here each bone is followed by two averages in a row; twice the first minus the second keeps up with
// even movement without delay and turns those corners into curves.
#include "gx_internal.h"
#include "game.h"
#include <math.h>
#define MB 96
#define MOVES 64
typedef struct { u32 who, at; int n, shared; float in[MB][12], a[MB][12], b[MB][12], o[MB][12]; } Move;
static Move s_m[MOVES]; static u64 s_did, s_twice, s_cuts; int g_motion = 1;

// Finds what is known about a character. 1: go on and average, 0: the answer is already in m (or it is left as it is).
static int begin(Move** out, u32 who, u32 t, float (*m)[12], int n, u32* gap) {
    if (!g_motion || n < 1 || n > MB) return 0;
    Move* v = NULL; for (int i = 0; i < MOVES; i++) { if (s_m[i].who == who) { v = &s_m[i]; break; } if (!v || t - s_m[i].at > t - v->at) v = &s_m[i]; }
    size_t size = n * sizeof *m; int same = v->who == who && v->n == n; *gap = t - v->at; *out = v;
    if (same && !memcmp(m, v->o, size)) memcpy(m, v->in, size);     // the game kept our answer and asks again
    if (same && !*gap) {
        if (memcmp(m, v->in, size)) { v->shared = 30; s_twice++; } else memcpy(m, v->o, size);     // several characters taking turns on one skeleton: hands off
        return 0;
    }
    if (same && v->shared) { v->shared--; v->at = t; memcpy(v->in, m, size); memcpy(v->o, m, size); *gap = 1000; }
    memcpy(v->in, m, size); if (same && *gap <= 6) return 1;
    if (!same) v->shared = 0; v->who = who; v->n = n; v->at = t; memcpy(v->a, m, size); memcpy(v->b, m, size); memcpy(v->o, m, size); return 0;
}
static void restart(Move* v, u32 t, float (*m)[12]) { size_t size = v->n * sizeof *m; v->at = t; memcpy(v->a, m, size); memcpy(v->b, m, size); memcpy(v->o, m, size); s_cuts++; }

// m: rows of rotation, then position, for n bones of one character; t: time in fields; k: how many fields the averages span.
void motion_smooth(u32 who, u32 t, float (*m)[12], int n, float k) {
    Move* v; u32 gap; if (!begin(&v, who, t, m, n, &gap)) return;
    float gone = 0, size = 0; for (int i = 0; i < n; i++) for (int j = 9; j < 12; j++) { gone += fabsf(m[i][j] - v->a[i][j]); size += fabsf(m[i][j] - m[0][j]); }
    if (gone > size * 1.5f) { restart(v, t, m); return; }           // put somewhere else altogether
    float f = 1 - expf(-(float)gap / k); v->at = t;
    for (int i = 0; i < n; i++) {
        float* a = v->a[i], * b = v->b[i], * o = v->o[i];
        for (int j = 0; j < 12; j++) { a[j] += (m[i][j] - a[j]) * f; b[j] += (a[j] - b[j]) * f; o[j] = 2 * a[j] - b[j]; }
        for (int r = 0; r < 3; r++) {        // square again, with the original's lengths
            float* x = o + r * 3; const float* y = m[i] + r * 3;
            for (int q = 0; q < r; q++) { const float* z = o + q * 3; float zz = z[0] * z[0] + z[1] * z[1] + z[2] * z[2], d = zz > 1e-12f ? (x[0] * z[0] + x[1] * z[1] + x[2] * z[2]) / zz : 0; for (int j = 0; j < 3; j++) x[j] -= z[j] * d; }
            float l = sqrtf(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]), w = sqrtf(y[0] * y[0] + y[1] * y[1] + y[2] * y[2]);
            if (l < w * 0.3f || l < 1e-6f) { memcpy(o, m[i], 36); break; }      // turned too far to follow
            for (int j = 0; j < 3; j++) x[j] *= w / l;
        }
    }
    memcpy(m, v->o, n * sizeof *m); s_did++;
}

// The same for joints that turn within their parent: a quaternion and an offset each.
static void smooth_joints(u32 who, u32 t, float (*m)[12], int n, float k) {
    Move* v; u32 gap; if (!begin(&v, who, t, m, n, &gap)) return;
    float turned = 0; for (int i = 0; i < n; i++) { const float* a = v->a[i]; turned += 1 - fabsf(a[0] * m[i][0] + a[1] * m[i][1] + a[2] * m[i][2] + a[3] * m[i][3]); }
    if (turned > n * 0.15f) { restart(v, t, m); return; }           // a cut to another pose, in a cutscene say
    float f = 1 - expf(-(float)gap / k); v->at = t;
    for (int i = 0; i < n; i++) {
        float* a = v->a[i], * b = v->b[i], * o = v->o[i], x[7]; memcpy(x, m[i], sizeof x);
        if (a[0] * x[0] + a[1] * x[1] + a[2] * x[2] + a[3] * x[3] < 0) for (int j = 0; j < 4; j++) x[j] = -x[j];      // q and -q are the same turn
        for (int j = 0; j < 7; j++) { a[j] += (x[j] - a[j]) * f; b[j] += (a[j] - b[j]) * f; o[j] = 2 * a[j] - b[j]; }
        float l = sqrtf(o[0] * o[0] + o[1] * o[1] + o[2] * o[2] + o[3] * o[3]); if (l < 0.3f) memcpy(o, x, sizeof x); else for (int j = 0; j < 4; j++) o[j] /= l;
    }
    memcpy(m, v->o, n * sizeof *m); s_did++;
}

#ifdef GAME_HANIM_UPDATE
// RenderWare is about to turn a skeleton's joints into matrices. h: flags, number of joints, ..., [8] the animation:
// [9] bytes per joint, [15] the routine that reads a joint, and from byte 76 the joints, with the turn at 8 and the offset at 24.
void motion_skeleton(u32 h) {
    if (!g_motion || !ram_ok(h, 36)) return; const u32* p = (const u32*)ram_ptr(h); u32 n = _byteswap_ulong(p[1]), an = _byteswap_ulong(p[8]); if (n < 4 || n > MB || !ram_ok(an, 76)) return;
    p = (const u32*)ram_ptr(an); u32 step = _byteswap_ulong(p[9]); if (_byteswap_ulong(p[15]) != GAME_HANIM_APPLY || step < 36 || step > 256 || !ram_ok(an + 76, n * step)) return;
    static float m[MB][12]; float was[MB][12]; memset(m, 0, n * sizeof *m); u8* j = ram_ptr(an + 76);
    for (u32 i = 0; i < n; i++) for (int q = 0; q < 7; q++) { u32 x = read_be32(j + i * step + 8 + q * 4); memcpy(&m[i][q], &x, 4); }
    memcpy(was, m, n * sizeof *m); smooth_joints(h, g_vi_fields, m, (int)n, 3);
    for (u32 i = 0; i < n; i++) for (int q = 0; q < 7; q++) if (memcmp(&was[i][q], &m[i][q], 4)) { u32 x; memcpy(&x, &m[i][q], 4); write_be32(j + i * step + 8 + q * 4, x); }
}
#endif
void motion_stats(void) { if (s_did) rt_log("motion: smoothed %llu poses, %llu cuts, %llu on shared skeletons", s_did, s_cuts, s_twice); }
