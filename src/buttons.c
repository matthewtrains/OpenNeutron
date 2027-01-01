// The buttons shown on screen. The games show GameCube buttons, as pictures among the letters of their fonts and on
// signs. Here they are found in a texture as it is loaded, and painted over with the buttons of whatever is being
// played with: keyboard, Xbox or PlayStation controller. The new pictures are drawn by this file.
#include "runtime.h"
#include "game.h"
#include <windows.h>
#include <math.h>
#include <stdlib.h>

enum { BT_A, BT_B, BT_X, BT_Y, BT_Z, BT_L, BT_R, BT_START, BT_UD, BT_LR, BT_PAD, BT_STICK };
enum { KEYS, XBOX, SONY };
typedef struct { int kind, x, y, w, h; } Spot;
typedef struct { u32* p; int w, h; } Pic;

// ---- finding them ---------------------------------------------------------------------------------
#ifdef GAME_BUTTON_SIGNS
// What a button looks like: its size, and the colour and cover of 4 x 4 parts of it
static const struct { int kind, w, h; u8 part[64]; } s_look[] = {
    {BT_A, 38, 38, {0,28,26,82,0,117,109,241,0,120,112,246,0,34,32,94,0,113,104,241,43,160,151,255,45,161,152,255,0,116,107,242,0,113,105,246,59,167,159,255,64,170,161,255,0,116,107,247,0,31,28,94,0,114,105,242,0,116,107,247,0,37,34,105}},
    {BT_B, 26, 26, {32,17,17,71,179,112,112,243,182,77,77,241,40,4,4,91,178,82,82,243,252,114,114,255,252,130,130,255,175,9,9,239,178,22,22,248,252,112,112,255,252,145,145,255,169,7,7,243,37,1,1,91,165,34,34,239,166,35,35,243,42,1,1,109}},
    {BT_X, 23, 34, {77,83,98,210,149,163,188,255,109,119,137,218,12,13,14,48,34,38,47,130,123,138,166,255,76,85,104,255,99,109,129,217,0,0,0,0,61,68,83,202,90,102,124,255,121,140,168,255,0,0,0,0,43,50,61,137,125,141,168,255,53,59,71,161}},
    {BT_START, 26, 26, {11,13,16,71,125,130,139,243,116,124,137,241,15,17,21,91,114,121,134,243,151,168,198,255,147,165,196,255,90,102,124,239,93,104,123,248,146,164,196,255,146,164,196,255,88,101,124,243,14,16,20,91,85,98,120,239,87,100,123,243,19,22,28,109}},
    {BT_Z, 52, 23, {40,52,81,180,76,98,150,255,77,99,150,255,39,52,80,173,72,96,166,252,100,125,195,255,123,144,204,255,71,95,164,252,72,97,168,255,113,136,200,255,99,124,195,255,71,95,165,255,35,48,81,186,79,97,151,255,79,98,152,255,34,46,79,180}},
    {BT_Y, 34, 29, {0,0,0,14,76,81,91,166,131,141,162,250,92,98,111,194,64,70,79,146,112,126,149,255,116,132,159,255,132,149,178,255,120,133,157,241,125,142,171,255,112,125,151,250,61,69,83,166,91,103,125,223,65,73,89,177,1,1,1,16,0,0,0,0}},
    {BT_LR, 30, 30, {0,0,0,0,77,78,93,191,87,90,110,219,0,0,0,0,135,122,21,191,186,169,50,239,192,175,59,246,136,121,14,191,151,137,17,219,199,179,33,246,203,182,37,250,151,137,8,219,0,0,0,0,77,77,93,191,88,90,112,219,0,0,0,0}},
    {BT_R, 49, 31, {41,45,52,103,116,126,146,246,37,41,46,100,0,0,0,0,114,128,152,231,113,126,152,255,112,124,147,247,7,8,9,27,16,18,22,74,76,86,105,199,132,148,179,255,66,74,87,142,0,0,0,0,0,0,0,0,18,20,25,80,66,74,88,189}},
    {BT_UD, 30, 30, {0,0,0,0,135,122,21,191,152,138,18,219,0,0,0,0,79,80,94,191,186,169,49,239,199,180,33,246,76,77,92,191,88,89,110,219,193,176,59,246,204,183,38,250,91,92,114,219,0,0,0,0,136,121,14,191,151,137,8,219,0,0,0,0}},
};
static int known(const u32* px, int W, int x0, int y0, int w, int h) {
    int sig[64], best = -1, low = 20 * 64;
    for (int j = 0; j < 4; j++) for (int i = 0; i < 4; i++) {
        int t[4] = {0}, n = 0;
        for (int y = y0 + (j * h >> 2); y < y0 + ((j + 1) * h >> 2); y++) for (int x = x0 + (i * w >> 2); x < x0 + ((i + 1) * w >> 2); x++) {
            u32 p = px[y * W + x]; n++; if (p >> 24 >= 128) { t[0] += p & 255; t[1] += p >> 8 & 255; t[2] += p >> 16 & 255; t[3] += 255; }
        }
        for (int k = 0; k < 4; k++) sig[(j * 4 + i) * 4 + k] = t[k] / n;
    }
    for (int k = 0; k < (int)(sizeof s_look / sizeof *s_look); k++) {
        if (abs(w * s_look[k].h - h * s_look[k].w) * 8 > h * s_look[k].w) continue;
        int d = 0; for (int i = 0; i < 64; i++) d += abs(sig[i] - s_look[k].part[i]);
        if (d < low) { low = d; best = s_look[k].kind; }
    }
    return best;
}
// Every separate patch of the picture is compared with the known buttons
static int find(const u32* px, int W, int H, u64 id, Spot* out, int max) {
    static u8 seen[256 * 256]; static int todo[256 * 256]; int n = 0;
    if (W > 256 || H > 256 || W < 32 || H < 32) return 0;
    int clear = 0; for (int i = 0; i < W * H; i++) { seen[i] = px[i] >> 24 < 128; clear += seen[i]; } if (clear * 8 < W * H) return 0;
    for (int i = 0; i < W * H && n < max; i++) {
        if (seen[i]) continue;
        int k = 0, x0 = W, x1 = 0, y0 = H, y1 = 0; todo[k++] = i; seen[i] = 1;
        while (k) {
            int p = todo[--k], x = p % W, y = p / W; if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y;
            if (x > 0 && !seen[p - 1]) seen[p - 1] = 1, todo[k++] = p - 1;
            if (x < W - 1 && !seen[p + 1]) seen[p + 1] = 1, todo[k++] = p + 1;
            if (y > 0 && !seen[p - W]) seen[p - W] = 1, todo[k++] = p - W;
            if (y < H - 1 && !seen[p + W]) seen[p + W] = 1, todo[k++] = p + W;
        }
        int w = x1 - x0 + 1, h = y1 - y0 + 1; if (w < 20 || h < 16) continue;
        int b = known(px, W, x0, y0, w, h); if (b >= 0) out[n++] = (Spot){b, x0, y0, w, h};
    }
    return n;
}
#else
// The fonts are whole pictures here, so the places are known
static int find(const u32* px, int W, int H, u64 id, Spot* out, int max) {
    static const Spot plain[] = {{BT_A, 63, 117, 20, 20}, {BT_X, 84, 117, 20, 20}, {BT_B, 105, 117, 20, 20}, {BT_Y, 126, 117, 20, 20}, {BT_UD, 147, 117, 20, 20},
        {BT_LR, 168, 117, 20, 20}, {BT_PAD, 189, 117, 20, 20}, {BT_L, 210, 117, 26, 20}, {BT_Z, 1, 96, 26, 20}};
    static const Spot edged[] = {{BT_A, 107, 122, 24, 24}, {BT_X, 132, 123, 18, 23}, {BT_B, 151, 122, 24, 24}, {BT_Y, 176, 126, 23, 20}, {BT_UD, 199, 126, 17, 20},
        {BT_LR, 217, 127, 20, 19}, {BT_PAD, 1, 102, 20, 19}, {BT_L, 23, 103, 21, 18}, {BT_Z, 47, 100, 36, 21}};
    (void)px; (void)W; (void)H; (void)max; if (id == 0x13E7159C4848321Eull) { memcpy(out, plain, sizeof plain); return 9; }
    if (id == 0xD0070A31E1652491ull) { memcpy(out, edged, sizeof edged); return 9; }
    return 0;
}
#endif

// ---- drawing them ---------------------------------------------------------------------------------
#define RGB_(r, g, b) ((u32)(r) | (u32)(g) << 8 | (u32)(b) << 16)
static void over(Pic* o, int x, int y, u32 c, float a) {
    if (x < 0 || y < 0 || x >= o->w || y >= o->h || a <= 0) return; if (a > 1) a = 1;
    u32* p = &o->p[y * o->w + x]; float b = (*p >> 24) / 255.0f, t = a + b * (1 - a); u32 r = (u32)(t * 255 + 0.5f) << 24;
    for (int k = 0; k < 24; k += 8) r |= (u32)(((c >> k & 255) * a + (*p >> k & 255) * b * (1 - a)) / t + 0.5f) << k;
    *p = r;
}
static void box(Pic* o, float x, float y, float w, float h, float round, u32 c) {     // a circle is a box as round as it can be
    float cx = x + w / 2, cy = y + h / 2; if (round > w / 2) round = w / 2; if (round > h / 2) round = h / 2;
    for (int j = (int)y - 1; j <= y + h + 1; j++) for (int i = (int)x - 1; i <= x + w + 1; i++) {
        float dx = fabsf(i + 0.5f - cx) - w / 2 + round, dy = fabsf(j + 0.5f - cy) - h / 2 + round;
        float d = hypotf(dx > 0 ? dx : 0, dy > 0 ? dy : 0) + (dx > dy ? (dx < 0 ? dx : 0) : (dy < 0 ? dy : 0)) - round; over(o, i, j, c, 0.5f - d);
    }
}
static float to_line(float px, float py, float x0, float y0, float x1, float y1) {
    float dx = x1 - x0, dy = y1 - y0, t = ((px - x0) * dx + (py - y0) * dy) / (dx * dx + dy * dy + 1e-6f); t = t < 0 ? 0 : t > 1 ? 1 : t; return hypotf(px - x0 - t * dx, py - y0 - t * dy);
}
static void line(Pic* o, float x0, float y0, float x1, float y1, float thick, u32 c) {
    for (int j = (int)(fminf(y0, y1) - thick) - 1; j <= fmaxf(y0, y1) + thick + 1; j++) for (int i = (int)(fminf(x0, x1) - thick) - 1; i <= fmaxf(x0, x1) + thick + 1; i++)
        over(o, i, j, c, 0.5f + thick / 2 - to_line(i + 0.5f, j + 0.5f, x0, y0, x1, y1));
}
static void ring(Pic* o, float cx, float cy, float r, float thick, u32 c) {
    for (int j = (int)(cy - r - thick) - 1; j <= cy + r + thick + 1; j++) for (int i = (int)(cx - r - thick) - 1; i <= cx + r + thick + 1; i++)
        over(o, i, j, c, 0.5f + thick / 2 - fabsf(hypotf(i + 0.5f - cx, j + 0.5f - cy) - r));
}
static void arrow(Pic* o, float cx, float cy, float r, int dir, u32 c) {              // up, right, down, left
    float dx = dir == 1 ? 1.0f : dir == 3 ? -1.0f : 0, dy = dir == 2 ? 1.0f : dir == 0 ? -1.0f : 0;
    for (int j = (int)(cy - r) - 1; j <= cy + r + 1; j++) for (int i = (int)(cx - r) - 1; i <= cx + r + 1; i++) {
        float x = i + 0.5f - cx, y = j + 0.5f - cy, u = x * dx + y * dy, v = fabsf(x * dy) + fabsf(y * dx), back = -u - r * 0.5f, side = (v * 1.0f + u * 0.62f - r * 0.5f) * 0.85f;
        over(o, i, j, c, 0.5f - (back > side ? back : side));
    }
}
// Words, in a font every Windows has. Shrunk to fit; at the left or in the middle.
static void words(Pic* o, const wchar_t* t, float x, float y, float w, float h, int middle, u32 c) {
    int W = (int)w + 2, H = (int)h + 2; if (W < 4 || H < 4) return; BITMAPINFO bi = {{sizeof bi.bmiHeader, W, -H, 1, 32}}; u32* d = NULL; HDC dc = CreateCompatibleDC(NULL);
    HBITMAP bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void**)&d, NULL, 0); if (!bm) { DeleteDC(dc); return; }
    HGDIOBJ ob = SelectObject(dc, bm); int n = (int)wcslen(t), size = (int)(h * (middle && n > 2 ? 1.0f : 1.38f)), wide = 0; SIZE s;
    for (int k = 0; k < 2; k++) {
        HFONT f = CreateFontW(-size * 72 / 96, wide, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI"); HGDIOBJ of = SelectObject(dc, f);
        GetTextExtentPoint32W(dc, t, n, &s);
        if (s.cx > W && !k) { TEXTMETRICW m; GetTextMetricsW(dc, &m); wide = m.tmAveCharWidth * W / s.cx; if (wide < 1) wide = 1; SelectObject(dc, of); DeleteObject(f); continue; }
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, 0xFFFFFF); TextOutW(dc, middle ? (W - s.cx) / 2 : 0, (H - s.cy) / 2, t, n); GdiFlush(); SelectObject(dc, of); DeleteObject(f); break;
    }
    for (int j = 0; j < H; j++) for (int i = 0; i < W; i++) over(o, (int)x + i, (int)y + j, c, (d[j * W + i] >> 8 & 255) / 255.0f);
    SelectObject(dc, ob); DeleteObject(bm); DeleteDC(dc);
}
#define DARK RGB_(18, 20, 26)
#define WHITE RGB_(255, 255, 255)
static void key(Pic* o, float x, float y, float w, float h, const wchar_t* t, int dir) {
    float e = h * 0.05f + 1, r = h * 0.2f; box(o, x, y, w, h, r, DARK); box(o, x + e, y + e, w - 2 * e, h - 2 * e, r - e, RGB_(168, 174, 186));
    box(o, x + e, y + e, w - 2 * e, h * 0.86f - 2 * e, r - e, RGB_(244, 245, 248));
    float in = h * 0.12f; if (t) words(o, t, x + in, y + h * 0.05f, w - 2 * in, h * 0.74f, 1, DARK); else arrow(o, x + w / 2, y + h * 0.45f, h * 0.3f, dir, DARK);
}
static void cross(Pic* o, float cx, float cy, float s, int lit) {      // lit: 1 up and down, 2 left and right, 3 all
    float a = s * 0.34f, e = s * 0.045f + 1; u32 on = RGB_(255, 206, 30), off = RGB_(150, 156, 172);
    box(o, cx - s / 2, cy - a / 2, s, a, e * 2, DARK); box(o, cx - a / 2, cy - s / 2, a, s, e * 2, DARK);
    box(o, cx - s / 2 + e, cy - a / 2 + e, s - 2 * e, a - 2 * e, e, off); box(o, cx - a / 2 + e, cy - s / 2 + e, a - 2 * e, s - 2 * e, e, off);
    if (lit & 1) { box(o, cx - a / 2 + e, cy - s / 2 + e, a - 2 * e, (s - a) / 2, e, on); box(o, cx - a / 2 + e, cy + a / 2 - e, a - 2 * e, (s - a) / 2, e, on); }
    if (lit & 2) { box(o, cx - s / 2 + e, cy - a / 2 + e, (s - a) / 2, a - 2 * e, e, on); box(o, cx + a / 2 - e, cy - a / 2 + e, (s - a) / 2, a - 2 * e, e, on); }
}
static void paint(Pic* o, int kind, int dev, float x, float y, float w, float h) {
    float cx = x + w / 2, cy = y + h / 2, d = w < h ? w : h, e = d * 0.05f + 1; float X = cx - d / 2, Y = cy - d / 2;
    if (dev == KEYS) {
        static const wchar_t kx[] = {GAME_KEY_X, 0}, ky[] = {GAME_KEY_Y, 0}; static const wchar_t* n[] = {L"Space", L"F", kx, ky, L"R", L"Shift", L"Tab", L"Enter"};
        if (kind <= BT_START) { float kw = wcslen(n[kind]) > 1 ? w : d; key(o, cx - kw / 2, Y, kw, d, n[kind], 0); return; }
        float k = d * 0.49f, g = d * 0.02f;
        if (kind == BT_UD) { key(o, cx - k / 2, Y, k, k, NULL, 0); key(o, cx - k / 2, Y + k + g, k, k, NULL, 2); return; }
        if (kind == BT_LR) { key(o, X, cy - k / 2, k, k, NULL, 3); key(o, X + k + g, cy - k / 2, k, k, NULL, 1); return; }
        k = d * 0.33f; float top = cy - k; const wchar_t* t[4] = {L"W", L"A", L"S", L"D"}; if (kind == BT_PAD) t[0] = t[1] = t[2] = t[3] = NULL;
        key(o, cx - k / 2, top, k, k, t[0], 0); key(o, cx - k * 1.5f, top + k, k, k, t[1], 3); key(o, cx - k / 2, top + k, k, k, t[2], 2); key(o, cx + k / 2, top + k, k, k, t[3], 1); return;
    }
    if (kind == BT_UD || kind == BT_LR || kind == BT_PAD) { cross(o, cx, cy, d, kind == BT_UD ? 1 : kind == BT_LR ? 2 : 3); return; }
    if (kind == BT_STICK) { box(o, X, Y, d, d, d, DARK); box(o, X + e, Y + e, d - 2 * e, d - 2 * e, d, RGB_(74, 78, 90)); box(o, X + d * 0.2f, Y + d * 0.2f, d * 0.6f, d * 0.6f, d, RGB_(196, 200, 210)); words(o, L"L", X + d * 0.2f, Y + d * 0.2f, d * 0.6f, d * 0.56f, 1, DARK); return; }
    if (kind == BT_Z || kind == BT_L || kind == BT_R) {
        const wchar_t* t = dev == XBOX ? (kind == BT_Z ? L"RB" : kind == BT_L ? L"LT" : L"RT") : (kind == BT_Z ? L"R1" : kind == BT_L ? L"L2" : L"R2");
        float bw = w < d * 1.35f ? w : d * 1.35f, bh = bw * 0.78f < d ? bw * 0.78f : d, bx = cx - bw / 2, by = cy - bh / 2; int s = dev == SONY;
        box(o, bx, by, bw, bh, bh * 0.3f, s ? RGB_(205, 210, 222) : DARK); box(o, bx + e, by + e, bw - 2 * e, bh - 2 * e, bh * 0.3f - e, s ? RGB_(34, 37, 46) : RGB_(226, 229, 236));
        words(o, t, bx + bw * 0.1f, by + bh * 0.08f, bw * 0.8f, bh * 0.8f, 1, s ? WHITE : DARK); return;
    }
    if (kind == BT_START) {
        int s = dev == SONY; box(o, X, Y, d, d, s ? d * 0.3f : d, DARK); box(o, X + e, Y + e, d - 2 * e, d - 2 * e, s ? d * 0.3f - e : d, s ? RGB_(34, 37, 46) : RGB_(226, 229, 236));
        for (int i = -1; i < 2; i++) line(o, cx - d * 0.2f, cy + i * d * 0.17f, cx + d * 0.2f, cy + i * d * 0.17f, d * 0.08f, s ? WHITE : DARK); return;
    }
    if (dev == XBOX) {
        static const u32 c[] = {RGB_(58, 160, 52), RGB_(214, 48, 40), RGB_(36, 106, 206), RGB_(232, 168, 12)}; static const wchar_t* n[] = {L"A", L"B", L"X", L"Y"};
        box(o, X, Y, d, d, d, DARK); box(o, X + e, Y + e, d - 2 * e, d - 2 * e, d, c[kind]); words(o, n[kind], X + d * 0.12f, Y + d * 0.06f, d * 0.76f, d * 0.76f, 1, WHITE); return;
    }
    float t = d * 0.085f, r = d * 0.25f; box(o, X, Y, d, d, d, RGB_(205, 210, 222)); box(o, X + e, Y + e, d - 2 * e, d - 2 * e, d, RGB_(34, 37, 46));
    if (kind == BT_A) { u32 c = RGB_(124, 172, 240); r *= 0.86f; line(o, cx - r, cy - r, cx + r, cy + r, t, c); line(o, cx - r, cy + r, cx + r, cy - r, t, c); }
    else if (kind == BT_B) ring(o, cx, cy, r, t, RGB_(244, 96, 106));
    else if (kind == BT_X) { u32 c = RGB_(236, 140, 200); r *= 0.86f; line(o, cx - r, cy - r, cx + r, cy - r, t, c); line(o, cx + r, cy - r, cx + r, cy + r, t, c); line(o, cx + r, cy + r, cx - r, cy + r, t, c); line(o, cx - r, cy + r, cx - r, cy - r, t, c); }
    else { u32 c = RGB_(70, 208, 170); float a = r * 1.12f, ty = cy - a, by = cy + a * 0.6f, bx = a * 0.95f; line(o, cx, ty, cx + bx, by, t, c); line(o, cx + bx, by, cx - bx, by, t, c); line(o, cx - bx, by, cx, ty, t, c); }
}

// Boy Genius' pictures of a GameCube controller become a list, with the title and the screen behind it left as they are
static int layout_of(u64 id) { return id == 0x7AB04977D389D87Aull ? 1 : id == 0x98677400BFA2AB00ull ? 2 : id == 0xBAB9BD9F3D5EF610ull ? 3 : 0; }
static void list_controls(Pic* o, int which, int dev, float k) {
    static const u8 b[3][3] = {{BT_B, BT_X, BT_Y}, {BT_X, BT_B, BT_Y}, {BT_B, BT_R, BT_Y}}; static const wchar_t* n[] = {L"RUN", L"JUMP", L"USE ITEM / KICK", L"TALK", L"DROP ITEM / EXIT MODE", L"PAUSE / SCORE"};
    for (int y = (int)(26 * k); y < o->h; y++) for (int x = (int)(5 * k); x < o->w - (int)(5 * k); x++) o->p[y * o->w + x] = o->p[y * o->w + (int)(4 * k)];
    for (int i = 0; i < 6; i++) {
        int kind = i == 0 ? BT_STICK : i == 1 ? BT_A : i == 5 ? BT_START : b[which - 1][i - 2]; float y = (38 + i * 34) * k;
        paint(o, kind, dev, 18 * k, y, 46 * k, 29 * k); words(o, n[i], 76 * k, y + 5 * k, 172 * k, 17 * k, 0, RGB_(0, 212, 60));
    }
}

// -> the picture with its buttons replaced, 4 times as large (or as large as the sharper copy, if there is one); NULL if it has none
u32* buttons_replace(const u32* px, int w, int h, u64 id, const u32* sharp, int sw, int sh, int* ow, int* oh) {
    int dev = input_device(); if (dev < 0) return NULL;
    Spot s[32]; int n = find(px, w, h, id, s, 32), which = layout_of(id); if (!n && !which) return NULL;
    int k = sharp ? sw / w : 4; if (k < 1 || (sharp && (sw != w * k || sh != h * k))) return NULL;
    Pic o = {malloc((size_t)w * h * k * k * 4), w * k, h * k}; if (!o.p) return NULL;
    if (sharp) memcpy(o.p, sharp, (size_t)sw * sh * 4);
    else for (int y = 0; y < o.h; y++) for (int x = 0; x < o.w; x++) {     // smoothly enlarged, colours weighted by how solid they are
        float fx = (x + 0.5f) / k - 0.5f, fy = (y + 0.5f) / k - 0.5f; int x0 = (int)floorf(fx), y0 = (int)floorf(fy); float u = fx - x0, v = fy - y0, c[4] = {0}, m = 0;
        for (int j = 0; j < 4; j++) {
            int X = x0 + (j & 1), Y = y0 + (j >> 1); X = X < 0 ? 0 : X >= w ? w - 1 : X; Y = Y < 0 ? 0 : Y >= h ? h - 1 : Y;
            u32 p = px[Y * w + X]; float f = (j & 1 ? u : 1 - u) * (j >> 1 ? v : 1 - v), a = f * ((p >> 24) + 0.01f); m += a; c[3] += f * (p >> 24); for (int q = 0; q < 3; q++) c[q] += a * (p >> (q * 8) & 255);
        }
        o.p[y * o.w + x] = (u32)(c[0] / m + 0.5f) | (u32)(c[1] / m + 0.5f) << 8 | (u32)(c[2] / m + 0.5f) << 16 | (u32)(c[3] + 0.5f) << 24;
    }
    if (which) list_controls(&o, which, dev, (float)k);
    for (int i = 0; i < n; i++) {
        int m = 2, x0 = (s[i].x - m) * k, y0 = (s[i].y - m) * k, x1 = (s[i].x + s[i].w + m) * k, y1 = (s[i].y + s[i].h + m) * k; float g = 0;
#ifndef GAME_BUTTON_SIGNS
        int in = id == 0x13E7159C4848321Eull ? m : m - 1; x0 += in * k; y0 += in * k; x1 -= in * k; y1 -= in * k;       // the letters stand close together here
#else
        g = (s[i].w < s[i].h ? s[i].w : s[i].h) * 0.04f * k;
#endif
        for (int y = y0 < 0 ? 0 : y0; y < y1 && y < o.h; y++) for (int x = x0 < 0 ? 0 : x0; x < x1 && x < o.w; x++) o.p[y * o.w + x] = 0;
        paint(&o, s[i].kind, dev, s[i].x * k - g, s[i].y * k - g, s[i].w * k + 2 * g, s[i].h * k + 2 * g);
    }
    *ow = o.w; *oh = o.h; return o.p;
}
