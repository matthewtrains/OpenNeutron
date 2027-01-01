// The boot animation, the same as in the author's OpenToon project: a game shows one flat colour or nothing at all while it
// loads for the first time. This covers it with a logo until there is a picture, then fades out and never comes back.
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>
#include "gx_internal.h"
#include "game.h"
#include "ui_text.h"

namespace {
const float FADE_IN = 0.7f, FADE_OUT = 0.4f; const u32 WHITE = 0xFFFFFF, ACCENT = 0x1A6CEE;     // 0xBBGGRR; the launcher's orange
bool on; double start = -1, picture = -1; int pictures;     // picture: when the game had something to show; pictures: in a row that are not one flat colour
std::atomic<const char*> status{"Starting the graphics"}, file{nullptr};
double now() { LARGE_INTEGER f, t; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t); return (double)t.QuadPart / f.QuadPart; }

Text word[2], name, line;
}

extern "C" void boot_begin(int yes) { on = yes != 0; }
extern "C" int boot_active(void) { return on; }
extern "C" void boot_status(const char* text) { file.store(nullptr, std::memory_order_relaxed); status.store(text, std::memory_order_relaxed); }
extern "C" void boot_file(const char* path) { file.store(path, std::memory_order_relaxed); }

// 64 x 64 points of a picture of the game, without the edges, which it may leave black; NULL: there is none
extern "C" void boot_sees(const u8* px, int pitch) {
    if (!on || picture >= 0) return; int different = 0; const u8* mid = px ? px + 32 * pitch + 32 * 4 : nullptr;
    if (px) for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++) { const u8* p = px + y * pitch + x * 4; for (int c = 0; c < 3; c++) if (abs(p[c] - mid[c]) > 6) { different++; break; } }
    pictures = different > 8 ? pictures + 1 : 0;        // not for a single one: the screen may be cleared in parts
    if (pictures >= 4) { picture = now(); rt_log("boot: the game's first picture after %.1f s", start < 0 ? 0 : picture - start); }
}

// Over the game's picture, on a target of w x h pixels
extern "C" void boot_draw(int w, int h) {
    if (!on) return; const double t = now(); if (start < 0) start = t;
    const float leaving = picture < 0 ? 0 : (float)(t - picture) / FADE_OUT;
    if (leaving >= 1) { drop(word[0]); drop(word[1]); drop(name); drop(line); on = false; return; }
    const float W = (float)w, H = (float)h, time = (float)(t - start), eased = 1 - std::pow(1 - std::clamp(time / FADE_IN, 0.0f, 1.0f), 3.0f), shown = eased * (1 - leaving);
    r_quad(0, 0, W, H, fade(0, 1 - leaving), 0, 0);

    const float k = 0.94f + 0.06f * eased; make(word[0], "Open", L"Segoe UI Black", H * 0.15f); make(word[1], "Neutron", L"Segoe UI Black", H * 0.15f);
    const float size = H * 0.15f * k, left = (W - (word[0].w + word[1].w) * k) / 2, top = H * 0.46f - size / 2;
    put(word[0], left, top, k, fade(WHITE, shown)); put(word[1], left + word[0].w * k, top, k, fade(ACCENT, shown));

    // A light that runs along a line: the game is loading, for as long as it takes
    const float length = H * 0.42f, thick = std::max(2.0f, std::round(H * 0.004f)), x = (W - length) / 2, y = std::round(top + size + H * 0.02f);
    r_quad(x, y, x + length, y + thick, fade(WHITE, 0.14f * shown), 0, 0);
    const float at = std::fmod(time * 0.8f, 1.4f) - 0.4f, from = std::clamp(at, 0.0f, 1.0f), to = std::clamp(at + 0.4f, 0.0f, 1.0f);
    if (to > from) r_quad(x + from * length, y, x + to * length, y + thick, fade(ACCENT, shown), 0, 2);

    // The game that is starting, a moment after the logo
    static float for_w, for_h, name_size; if (for_w != W || for_h != H) { for_w = W; for_h = H; name_size = H * 0.045f; float n = width(GAME_TITLE, L"Segoe UI Semibold", name_size); if (n > W * 0.86f) name_size *= W * 0.86f / n; }
    make(name, GAME_TITLE, L"Segoe UI Semibold", name_size); const float name_in = std::clamp((time - 0.35f) / FADE_IN, 0.0f, 1.0f) * (1 - leaving);
    put(name, (W - name.w) / 2, y + H * 0.035f, 1, fade(WHITE, 0.8f * name_in));

    // If it ever stops here, this tells where
    const char *f = file.load(std::memory_order_relaxed), *s = status.load(std::memory_order_relaxed); std::string text = s;
    if (f) { const char* b = strrchr(f, '/'); text = std::string("Loading ") + (b ? b + 1 : f); }
    make(line, text + (time > 25 ? " (this takes longer than usual)" : "..."), L"Segoe UI Semibold", H * 0.026f);
    put(line, (W - line.w) / 2, y + H * 0.05f + name_size, 1, fade(WHITE, 0.42f * name_in));
}
