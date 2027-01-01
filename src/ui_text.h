// Text for what is drawn over the game: Windows draws it once into a mask, r_quad shows that in any colour.
#pragma once
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>
#include "gx_internal.h"
struct Text { int id = 0, w = 0, h = 0, pad = 0; std::string what; float size = 0; };
inline void drop(Text& t) { if (t.id) r_tex_free(t.id); t = Text(); }
// Windows takes a font of its own when this one is missing. Drawn at twice the size and averaged, for smooth edges.
inline HFONT font(const wchar_t* face, float size) { return CreateFontW((int)std::lround(size * 2), 0, 0, 0, FW_DONTCARE, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS, 0, ANTIALIASED_QUALITY, 0, face); }
inline float width(const char* s, const wchar_t* face, float size) { HDC dc = CreateCompatibleDC(NULL); HFONT f = font(face, size); HGDIOBJ old = SelectObject(dc, f); SIZE z = {}; GetTextExtentPoint32A(dc, s, (int)strlen(s), &z); SelectObject(dc, old); DeleteObject(f); DeleteDC(dc); return z.cx / 2.0f; }
inline void make(Text& t, const std::string& s, const wchar_t* face, float size) {
    if (t.id && t.what == s && t.size == size) return; drop(t); t.what = s; t.size = size;
    HDC dc = CreateCompatibleDC(NULL); HFONT f = font(face, size); HGDIOBJ of = SelectObject(dc, f); SIZE z = {}; GetTextExtentPoint32A(dc, s.c_str(), (int)s.size(), &z);
    t.pad = (int)(size / 8) + 2; t.w = (z.cx + 1) / 2; t.h = (z.cy + 1) / 2; int w = t.w + t.pad * 2, h = t.h + t.pad * 2;
    BITMAPINFO bi = {}; bi.bmiHeader = {sizeof bi.bmiHeader, w * 2, -h * 2, 1, 32, BI_RGB}; u32* px = nullptr; HBITMAP b = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void**)&px, NULL, 0);
    if (b && px) {
        HGDIOBJ ob = SelectObject(dc, b); SetTextColor(dc, 0xFFFFFF); SetBkMode(dc, TRANSPARENT); TextOutA(dc, t.pad * 2, t.pad * 2, s.c_str(), (int)s.size()); GdiFlush();
        std::vector<u8> a((size_t)w * h); for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { const u32* p = px + (size_t)y * 2 * w * 2 + x * 2; a[(size_t)y * w + x] = (u8)(((p[0] >> 8 & 255) + (p[1] >> 8 & 255) + (p[w * 2] >> 8 & 255) + (p[w * 2 + 1] >> 8 & 255) + 2) / 4); }
        t.id = r_tex_plane(w, h, a.data(), 1, 0); SelectObject(dc, ob);
    }
    if (b) DeleteObject(b); SelectObject(dc, of); DeleteObject(f); DeleteDC(dc);
}
inline u32 fade(u32 c, float a) { return c | (u32)std::lround(std::clamp(a, 0.0f, 1.0f) * 255) << 24; }
inline void put(const Text& t, float x, float y, float k, u32 c) { if (!t.id) return; if (k == 1) { x = std::round(x); y = std::round(y); } float p = t.pad * k; r_quad(x - p, y - p, x + t.w * k + p, y + t.h * k + p, c, t.id, 1); }
