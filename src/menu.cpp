// Settings over the game: F1, or the View / Create button of a controller. The game stands still meanwhile, and runs for a
// moment after each change to show it. Changes go to settings.txt next to the save, from where the launcher takes them over.
#include <windows.h>
#include <atomic>
#include <functional>
#include <map>
#include "game.h"
#include "ui_text.h"
extern "C" { extern int g_no_rumble, g_closing; void input_rumble(int ch, int on); }

namespace {
struct Item { const char *key, *label, *help; std::vector<const char*> vals, names; std::function<std::string()> get; std::function<void(const char*)> set; bool quiet; };      // no key: a heading; no values: something to do
std::vector<Item> items; std::map<std::string, std::string> changed; std::string file; std::vector<int> now_at;
std::atomic<bool> is_open{false}, forget{false}; std::atomic<int> cur{1}, run{0}; bool sure; ULONGLONG notice_from, notice_ms = 9000;
struct Row { float y0, y1, x0, mid, x1; }; Row rows[40]; int client_w, client_h;       // where the rows were drawn last, for the mouse
bool given(const char* e) { const char* s = getenv(e); return s && *s; }
void head(const char* t) { items.push_back({nullptr, t, "", {}, {}, nullptr, nullptr, true}); }
void on_off(const char* key, const char* label, const char* help, const char* on, const char* off, std::function<bool()> get, std::function<void(bool)> set, bool quiet) {
    items.push_back({key, label, help, {"1", "0"}, {on, off}, [get] { return get() ? "1" : "0"; }, [set](const char* v) { set(*v == '1'); }, quiet});
}
void save() { FILE* f = fopen(file.c_str(), "w"); if (!f) return; for (auto& c : changed) fprintf(f, "%s=%s\n", c.first.c_str(), c.second.c_str()); fclose(f); }
void find_values() { now_at.assign(items.size(), 0); for (size_t i = 0; i < items.size(); i++) if (items[i].get) { std::string v = items[i].get(); for (size_t k = 0; k < items[i].vals.size(); k++) if (v == items[i].vals[k]) now_at[i] = (int)k; } }
void show(bool on) {
    if (on == is_open) return; sure = false;
    if (on) { find_values(); window_release_mouse(); for (int i = 0; i < 4; i++) input_rumble(i, 0); if (items[cur].key == nullptr || !strcmp(items[cur].key, "quit")) cur = 1; } else { input_wait_release(); window_want_mouse(); forget = true; }
    g_paused = on; run = 0; is_open = on; rt_log("settings: %s at field %u", on ? "opened" : "closed", g_vi_fields);
}
void step_to(int d) { int n = (int)items.size(), c = cur; do c = (c + d + n) % n; while (!items[c].key); cur = c; sure = false; }
void change(int d) {
    Item& it = items[cur];
    if (it.vals.empty()) { if (d != 2) return; if (!strcmp(it.key, "quit") && !sure) { sure = true; return; } it.set(""); return; }
    int n = (int)it.vals.size(), k = now_at[cur]; k = d == 2 ? (k + 1) % n : std::clamp(k + d, 0, n - 1); if (k == now_at[cur]) return;
    now_at[cur] = k; it.set(it.vals[k]); changed[it.key] = !strcmp(it.key, "full") ? "0" : it.vals[k]; save(); if (!it.quiet) run = 10;      // the window remembers by itself whether it was full screen
}
enum { UP = 8, DOWN = 4, LEFT = 1, RIGHT = 2, A = 0x100, B = 0x200, START = 0x1000, OPEN = 0x8000 };
void press(u32 b) {
    if (b & OPEN) { show(!is_open); return; } if (!is_open) return;
    if (b & (B | START)) show(false); else if (b & UP) step_to(-1); else if (b & DOWN) step_to(1); else if (b & LEFT) change(-1); else if (b & RIGHT) change(1); else if (b & A) change(2);
}
}

extern "C" void menu_init(const char* dir) {
    file = std::string(dir) + "/settings.txt"; DeleteFileA(file.c_str()); notice_from = 0;
    head("Picture");
    items.push_back({"scale", "Sharpness", "How finely the game is drawn. Higher needs a faster graphics card.", {"1", "3", "4", "5", "6"}, {"Original", "1080p", "1440p", "4K", "4K, extra smooth"}, [] { const char* s = getenv("JN_SCALE"); return std::string(s ? s : "3"); }, [](const char* v) { _putenv_s("JN_SCALE", v); g_want_scale = atoi(v); }, false});
    on_off("wide", "Shape", "16:9 shows more to the left and right.", "16:9", "Original (4:3)", [] { return g_wide != 0; }, [](bool on) { g_wide = on; g_want_scale = given("JN_SCALE") ? atoi(getenv("JN_SCALE")) : 3; }, false);
    items.push_back({"fps", "Frame rate", "120 and 240 draw extra pictures between the game's own 60. Needs a display that fast.", {"60", "120", "240"}, {"Original (60)", "120", "240"}, [] { const char* s = getenv("JN_FPS"); return std::string(s ? s : "60"); }, [](const char* v) { _putenv_s("JN_FPS", v); g_want_fps = atoi(v); }, false});
    on_off("full", "Window", "F11 does this too.", "Full screen", "Window", [] { return window_is_full() != 0; }, [](bool) { window_toggle_full(); }, true);
    if (given("JN_TEXTURES")) on_off("textures", "Textures", "Upscaled are the sharper ones made from your disc.", "Upscaled", "Original", [] { return g_textures_on != 0; }, [](bool on) { g_want_textures = on; }, false);
    if (given("JN_MOVIES")) on_off("movies", "Movies", "Upscaled are the 4K ones made from your disc.", "Upscaled to 4K", "Original", [] { return g_movies_on != 0; }, [](bool on) { g_movies_on = on; }, true);
    on_off("motion", "Movement", "Smooth fills in the characters' movement between the positions the game has stored.", "Smooth", "Original", [] { return g_motion != 0; }, [](bool on) { g_motion = on; }, true);
    if (given("JN_OUTSIDE")) items.push_back({"outside", "View outside", "What you see through the windows of Jimmy's house. F2 switches enhanced on and off.", {"1", "2", "0"}, {"Neighborhood, enhanced", "Neighborhood", "Painted picture"}, [] { return std::to_string(g_outside); }, [](const char* v) { g_outside = atoi(v); }, true});
    if (given("JN_JIMMY")) on_off("jimmy", "Jimmy", "Which Jimmy you play. A change shows the next time you start the game.", "Attack of the Twonkies", "Original", [] { return changed.count("jimmy") ? changed["jimmy"] == "1" : !given("JN_JIMMYOFF"); }, [](bool) {}, true);
    head("Controls");
    on_off("invertx", "Camera left / right", "Which way the camera turns with the right stick or the mouse.", "Inverted", "Normal", [] { return g_invert_x != 0; }, [](bool on) { g_invert_x = on; }, true);
    on_off("inverty", "Camera up / down", "Which way the camera turns with the right stick or the mouse.", "Inverted", "Normal", [] { return g_invert_y != 0; }, [](bool on) { g_invert_y = on; }, true);
    items.push_back({"mouse", "Mouse speed", "How fast the mouse turns the camera.", {"25", "50", "75", "100", "125", "150", "200", "300"}, {"25%", "50%", "75%", "100%", "125%", "150%", "200%", "300%"}, [] { return std::to_string(g_mouse_speed); }, [](const char* v) { g_mouse_speed = atoi(v); }, true});
    items.push_back({"buttons", "Button icons", "Which buttons the game shows in its messages.", {"auto", "keyboard", "xbox", "playstation", "gamecube"}, {"What I play with", "Keyboard", "Xbox", "PlayStation", "GameCube"}, [] { return std::string(input_shown()); }, [](const char* v) { input_show_buttons(v); }, false});
    on_off("rumble", "Vibration", "", "On", "Off", [] { return !g_no_rumble; }, [](bool on) { g_no_rumble = !on; }, true);
    head("Game");
    items.push_back({"volume", "Volume", "", {"0", "10", "20", "30", "40", "50", "60", "70", "80", "90", "100"}, {"Off", "10%", "20%", "30%", "40%", "50%", "60%", "70%", "80%", "90%", "100%"}, [] { return std::to_string(g_volume); }, [](const char* v) { g_volume = atoi(v); }, true});
#ifdef GAME_HINTS
    on_off("hints", "Tutorial messages", "Off skips the lessons about the controls. Doors, pickups and points stay as they are.", "On", "Off", [] { return !g_no_hints; }, [](bool on) { g_no_hints = !on; }, true);
#endif
    items.push_back({"close", "Back to the game", "", {}, {}, nullptr, [](const char*) { show(false); }, true});
    items.push_back({"quit", "Quit the game", "What you have not saved in the game is lost.", {}, {}, nullptr, [](const char*) { g_closing = 1; show(false); }, true});
}
extern "C" int menu_is_open(void) { return is_open; }
extern "C" int menu_paused(void) { return is_open && !run; }
extern "C" int menu_key(int vk) {
    if (vk == VK_F1) { press(OPEN); return 1; } if (vk == VK_F2 && given("JN_OUTSIDE")) { g_outside = g_outside == 1 ? 2 : 1; g_shadows = g_outside == 1; if (is_open) find_values(); return 1; } if (!is_open) return 0;       // F2: enhanced or not, to compare
    switch (vk) {
    case VK_UP: case 'W': press(UP); break; case VK_DOWN: case 'S': press(DOWN); break; case VK_LEFT: case 'A': press(LEFT); break; case VK_RIGHT: case 'D': press(RIGHT); break;
    case VK_RETURN: case VK_SPACE: press(A); break; case VK_ESCAPE: case VK_BACK: press(B); break; case VK_F11: return 0;
    }
    return 1;
}
extern "C" void menu_mouse(int x, int y, int click) {
    for (int i = 0; i < (int)items.size() && i < 40; i++) {
        const Row& r = rows[i]; if (!items[i].key || y < r.y0 || y >= r.y1 || x < r.x0 || x >= r.x1) continue;
        if (cur != i) { cur = i; sure = false; } if (click) change(items[i].vals.empty() ? 2 : x < r.mid ? 2 : x < (r.mid + r.x1) / 2 ? -1 : 1);
    }
}
// JN_MENU=field:keys plays keys in a test: O open or close, U D L R, A choose, . wait a third of a second
static void scripted(void) {
    static const char* s = getenv("JN_MENU"); static u32 at; static const char* p; static ULONGLONG next; if (!s) return; if (!p) { char* e; at = strtoul(s, &e, 0); p = *e ? e + 1 : e; }
    if (g_vi_fields < at || !*p || (is_open && run) || GetTickCount64() < next) return; const char c = *p++;
    next = GetTickCount64() + (c == '.' ? 330 : 30); if (c == 'O') press(OPEN); if (c == 'U') press(UP); if (c == 'D') press(DOWN); if (c == 'L') press(LEFT); if (c == 'R') press(RIGHT); if (c == 'A') press(A);
}
extern "C" int menu_step(void) {
    static u32 last; static ULONGLONG again; const ULONGLONG t = GetTickCount64(); scripted();
    if (is_open && run > 0) { run--; return 0; }
    u32 b = input_menu(), down = b & ~last; if (down) again = t + 420; else if ((b & 15) && t >= again) { down = b & 15; again = t + 110; } last = b;
    if (down) press(down);
    return is_open && !run;
}

// ---- drawing, on the thread that shows the pictures
static bool noticing() { if (!notice_from) notice_from = GetTickCount64(); return GetTickCount64() - notice_from < notice_ms; }
extern "C" int menu_wants_draw(void) { return is_open || forget || (!boot_active() && noticing()); }
extern "C" void menu_draw(int w, int h) {
    static std::map<std::string, Text> texts; const u32 WHITE = 0xFFFFFF, ACCENT = 0x1A6CEE; const float W = (float)w, H = (float)h, u = std::min(H, W * 0.75f) / 100;
    if (forget.exchange(false)) { for (auto& t : texts) drop(t.second); texts.clear(); }
    auto text = [&](const std::string& s, float size, bool bold) -> Text& { Text& t = texts[(bold ? "b" : "n") + std::to_string((int)(size * 4)) + s]; make(t, s, bold ? L"Segoe UI Semibold" : L"Segoe UI", size); return t; };
    if (client_w != w || client_h != h) { client_w = w; client_h = h; for (auto& t : texts) drop(t.second); texts.clear(); }
    if (!is_open) {
        const float t = (float)(GetTickCount64() - notice_from) / 1000, a = std::clamp(std::min(t - 1, notice_ms / 1000.0f - t) / 0.5f, 0.0f, 1.0f); if (a <= 0) return;
        const int dev = input_device(); Text& n = text(std::string(dev == 1 ? "View button" : dev == 2 ? "Create button" : "F1") + ": settings", u * 2.2f, false);
        const float x = W - n.w - u * 4, y = H - n.h - u * 3.4f; r_quad(x - u * 1.4f, y - u * 0.7f, x + n.w + u * 1.4f, y + n.h + u * 0.8f, fade(0x18120F, 0.78f * a), 0, 0); r_quad(x - u * 1.4f, y - u * 0.7f, x - u * 1.1f, y + n.h + u * 0.8f, fade(ACCENT, a), 0, 0); put(n, x, y, 1, fade(WHITE, 0.95f * a)); return;
    }
    r_quad(0, 0, W, H, fade(0, 0.35f), 0, 0);
    float rh = u * 4.05f, all = u * 9.5f + u * 7.5f; for (auto& i : items) all += i.key ? rh : u * 4.6f; const float width = std::min(W * 0.94f, u * 104), x0 = std::round((W - width) / 2), x1 = x0 + width; float y = std::round(std::max(0.0f, (H - all) / 2)); const float top = y;
    r_quad(x0, y, x1, y + all, fade(0x1E1714, 0.94f), 0, 0); r_quad(x0, y, x1, y + std::max(2.0f, u * 0.4f), fade(ACCENT, 1), 0, 0);
    put(text("Settings", u * 4.2f, true), x0 + u * 4, y + u * 2.6f, 1, fade(WHITE, 1)); { Text& g = text(GAME_TITLE, u * 2.1f, false); put(g, x1 - g.w - u * 4, y + u * 4.3f, 1, fade(WHITE, 0.5f)); } y += u * 8.8f;
    const float mid = x0 + width * 0.47f, vx = (mid + x1 - u * 4) / 2;
    for (int i = 0; i < (int)items.size(); i++) {
        const Item& it = items[i];
        if (!it.key) { Text& t = text(it.label, u * 2.0f, true); put(t, x0 + u * 4, y + u * 1.7f, 1, fade(ACCENT, 1)); y += u * 4.6f; if (i < 40) rows[i] = {}; continue; }
        const bool on = i == cur; if (i < 40) rows[i] = {y, y + rh, x0, mid, x1};
        if (on) { r_quad(x0 + u * 2, y, x1 - u * 2, y + rh, fade(WHITE, 0.10f), 0, 0); r_quad(x0 + u * 2, y, x0 + u * 2.4f, y + rh, fade(ACCENT, 1), 0, 0); }
        const bool ask = on && sure && !strcmp(it.key, "quit"); Text& l = text(ask ? "Quit? Press again to close the game" : it.label, u * 2.5f, false); put(l, x0 + u * 4, y + (rh - l.h) / 2, 1, fade(ask ? ACCENT : WHITE, on ? 1 : 0.82f));
        if (!it.vals.empty()) {
            const int k = now_at[i], n = (int)it.vals.size(); Text& v = text(it.names[k], u * 2.5f, on); put(v, vx - v.w / 2.0f, y + (rh - v.h) / 2, 1, fade(WHITE, on ? 1 : 0.7f));
            if (on) { Text &a = text("\x8B", u * 3.4f, true), &b = text("\x9B", u * 3.4f, true); put(a, mid + u, y + (rh - a.h) / 2 - u * 0.3f, 1, fade(k > 0 ? ACCENT : WHITE, k > 0 ? 1 : 0.2f)); put(b, x1 - u * 5 - b.w, y + (rh - b.h) / 2 - u * 0.3f, 1, fade(k < n - 1 ? ACCENT : WHITE, k < n - 1 ? 1 : 0.2f)); }
        }
        y += rh;
    }
    y = top + all - u * 5.6f; r_quad(x0 + u * 4, y - u * 0.6f, x1 - u * 4, y - u * 0.6f + 1, fade(WHITE, 0.15f), 0, 0); if (*items[cur].help) put(text(items[cur].help, u * 2.1f, false), x0 + u * 4, y + u * 0.8f, 1, fade(WHITE, 0.65f));
}
