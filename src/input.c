// Controller input: Xbox (XInput) and PlayStation (hidpad.c) controllers, keyboard on
// port 1, or a test script. Controllers fill the four ports in order, Xbox first.
#include "runtime.h"
#include "game.h"
#include <windows.h>
#include <xinput.h>
#include <stdio.h>
#include "hidpad.h"

enum { B_LEFT = 1, B_RIGHT = 2, B_DOWN = 4, B_UP = 8, B_Z = 0x10, B_R = 0x20, B_L = 0x40, B_A = 0x100, B_B = 0x200, B_X = 0x400, B_Y = 0x800, B_START = 0x1000 };
static struct { u32 at, len; u16 btn; s8 x, y, cx, cy; } s_scr[1024]; static int s_nscr, s_scripted;
// What was used last decides which buttons the game shows, unless one was chosen
static int s_shown = -2, s_used = -1;
int input_show_buttons(const char* w) {
    static const char* n[] = {"gamecube", "keyboard", "xbox", "playstation"}; if (!strcmp(w, "auto")) { s_shown = -2; return 1; }
    for (int i = 0; i < 4; i++) if (!strcmp(w, n[i])) { s_shown = i - 1; return 1; } return 0;
}
const char* input_shown(void) { static const char* n[] = {"auto", "gamecube", "keyboard", "xbox", "playstation"}; return n[s_shown + 2]; }
int input_device(void) { return s_shown > -2 ? s_shown : s_used < 0 ? 0 : s_used; }
static int s_menu_button;
static int s_port[4] = {-1, -1, -1, -1};     // which controller drives a port: bit 4 set = PlayStation

// Script lines: <field> <duration> <button names, stick=x,y or cstick=x,y>
int input_script(const char* path) {
    FILE* f = fopen(path, "r"); if (!f) { fprintf(stderr, "cannot open %s\n", path); return 0; }
    static const struct { const char* n; u16 b; } nm[] = {{"A", B_A}, {"B", B_B}, {"X", B_X}, {"Y", B_Y}, {"Z", B_Z}, {"L", B_L}, {"R", B_R}, {"START", B_START}, {"UP", B_UP}, {"DOWN", B_DOWN}, {"LEFT", B_LEFT}, {"RIGHT", B_RIGHT}};
    char line[200];
    while (fgets(line, sizeof line, f) && s_nscr < 1024) {
        char* t = strtok(line, " \t\r\n"); if (!t || *t == '#') continue;
        s_scr[s_nscr].at = strtoul(t, NULL, 0); t = strtok(NULL, " \t\r\n"); if (!t) continue; s_scr[s_nscr].len = strtoul(t, NULL, 0);
        while ((t = strtok(NULL, " \t\r\n"))) {
            int x, y; if (sscanf(t, "stick=%d,%d", &x, &y) == 2) { s_scr[s_nscr].x = (s8)x; s_scr[s_nscr].y = (s8)y; }
            if (sscanf(t, "cstick=%d,%d", &x, &y) == 2) { s_scr[s_nscr].cx = (s8)x; s_scr[s_nscr].cy = (s8)y; }
            for (int i = 0; i < 12; i++) if (!strcmp(t, nm[i].n)) s_scr[s_nscr].btn |= nm[i].b;
        }
        s_nscr++;
    }
    fclose(f); s_scripted = 1; return 1;
}
// The game's motor commands go to whichever controller drives the port
int g_no_rumble; static int s_motor[4];
void input_rumble(int ch, int on) {
    if (s_motor[ch] == on) return; s_motor[ch] = on; if (g_verbose) rt_log("input: port %d motor %s at field %u", ch + 1, on ? "on" : "off", g_vi_fields);
    int src = s_scripted || g_no_rumble ? -1 : s_port[ch];
    if (src >= 16) hidpad_rumble(src & 3, on);
    else if (src >= 0) { XINPUT_VIBRATION v = {on ? 40000 : 0, on ? 30000 : 0}; XInputSetState(src, &v); }
}
void input_shutdown(void) { int any = 0; for (int i = 0; i < 4; i++) { any |= s_motor[i]; input_rumble(i, 0); } if (any) Sleep(100); }
static u8 axis(int v, int dead) {
    if (v > -dead && v < dead) return 128;
    int s = v < 0 ? -1 : 1; v = 128 + s * (int)((float)(abs(v) - dead) / (32767 - dead) * 100); return (u8)(v < 28 ? 28 : v > 228 ? 228 : v);
}
static u8 axis8(int v) { v -= 128; int s = v < 0 ? -1 : 1, m = abs(v); if (m < 14) return 128; v = 128 + s * (m - 14) * 100 / 113; return (u8)(v < 28 ? 28 : v > 228 ? 228 : v); }
static void add_sony(const HidPad* p, PadState* o) {
    static const struct { u16 h, g; } m[] = {{HP_CROSS, B_A}, {HP_CIRCLE, B_B}, {HP_SQUARE, B_X}, {HP_TRIANGLE, B_Y}, {HP_OPTIONS, B_START}, {HP_R1, B_Z}, {HP_L1, B_Z}, {HP_UP, B_UP}, {HP_DOWN, B_DOWN}, {HP_LEFT, B_LEFT}, {HP_RIGHT, B_RIGHT}}; if (p->buttons & HP_SHARE) s_menu_button = 1;
    for (int i = 0; i < 11; i++) if (p->buttons & m[i].h) o->buttons |= m[i].g;
    o->lt = p->lt; o->rt = p->rt; if (o->lt > 200) o->buttons |= B_L; if (o->rt > 200) o->buttons |= B_R;
    o->sx = axis8(p->lx); o->sy = axis8(255 - p->ly); o->cx = axis8(p->rx); o->cy = axis8(255 - p->ry);
}
// Rechecked every half second
static void assign_ports(void) {
    static u32 next; if (g_vi_fields < next && next) return; next = g_vi_fields + 30;
    int found[8], n = 0; XINPUT_STATE st; HidPad p; static u32 retry[4];
    for (int i = 0; i < 4; i++) if (g_vi_fields >= retry[i]) { if (XInputGetState(i, &st) == ERROR_SUCCESS) found[n++] = i; else retry[i] = g_vi_fields + 120 + 7 * i; }
    for (int i = 0; i < 4; i++) if (hidpad_get(i, &p)) found[n++] = 16 | i;
    for (int i = 0; i < 4; i++) { int k = i < n ? found[i] : -1; if (k != s_port[i]) { s_port[i] = k; if (k >= 0) rt_log("input: port %d uses %s controller %d", i + 1, k & 16 ? "PlayStation" : "Xbox", (k & 3) + 1); } }
}
int g_invert_x, g_invert_y, g_mouse_speed = 100; static int s_wait;
// What a controller says, as a GameCube one would. -> what it is, as in input_device(), or 0
static int read_pad(int ch, PadState* o) {
    XINPUT_STATE st; HidPad hp; assign_ports(); int src = s_port[ch];
    if (src >= 16) { if (hidpad_get(src & 3, &hp)) { o->connected = 1; add_sony(&hp, o); } }
    else if (src >= 0) {
        if (XInputGetState(src, &st) == ERROR_SUCCESS) {
            const XINPUT_GAMEPAD* g = &st.Gamepad; WORD b = g->wButtons; o->connected = 1; if (b & XINPUT_GAMEPAD_BACK) s_menu_button = 1;
            static const struct { WORD x; u16 g; } m[] = {{XINPUT_GAMEPAD_A, B_A}, {XINPUT_GAMEPAD_B, B_B}, {XINPUT_GAMEPAD_X, B_X}, {XINPUT_GAMEPAD_Y, B_Y}, {XINPUT_GAMEPAD_START, B_START}, {XINPUT_GAMEPAD_RIGHT_SHOULDER, B_Z}, {XINPUT_GAMEPAD_LEFT_SHOULDER, B_Z},
                {XINPUT_GAMEPAD_DPAD_UP, B_UP}, {XINPUT_GAMEPAD_DPAD_DOWN, B_DOWN}, {XINPUT_GAMEPAD_DPAD_LEFT, B_LEFT}, {XINPUT_GAMEPAD_DPAD_RIGHT, B_RIGHT}};
            for (int i = 0; i < 11; i++) if (b & m[i].x) o->buttons |= m[i].g;
            o->lt = g->bLeftTrigger; o->rt = g->bRightTrigger; if (o->lt > 200) o->buttons |= B_L; if (o->rt > 200) o->buttons |= B_R;
            o->sx = axis(g->sThumbLX, 7849); o->sy = axis(g->sThumbLY, 7849); o->cx = axis(g->sThumbRX, 8689); o->cy = axis(g->sThumbRY, 8689);
        }
    }
    return src < 0 ? 0 : src >= 16 ? 2 : 1;
}
// For the settings over the game: buttons of any controller; the one that opens them (View, Create) is bit 15
u32 input_menu(void) {
    u32 r = 0; if (s_scripted) return 0;
    for (int ch = 0; ch < 4; ch++) { PadState p; memset(&p, 0, sizeof p); p.sx = p.sy = 128; s_menu_button = 0; int dev = read_pad(ch, &p); if (!dev) continue; r |= p.buttons | (s_menu_button ? 0x8000u : 0); if (p.sx < 78) r |= B_LEFT; if (p.sx > 178) r |= B_RIGHT; if (p.sy < 78) r |= B_DOWN; if (p.sy > 178) r |= B_UP; if (p.buttons || s_menu_button) s_used = dev; }
    return r;
}
void input_wait_release(void) { s_wait = 1; }       // the game sees nothing until all buttons are up again
static void poll(int ch, PadState* o);
void input_poll(int ch, PadState* o) {
    poll(ch, o); int menu = menu_is_open();
    if (menu || (s_wait && ch == 0)) { int c = o->connected; if (!menu && !o->buttons) s_wait = 0; memset(o, 0, sizeof *o); o->sx = o->sy = o->cx = o->cy = 128; o->connected = c; return; }
    if (g_invert_x && o->cx) o->cx = (u8)(256 - o->cx); if (g_invert_y && o->cy) o->cy = (u8)(256 - o->cy);
}
static void poll(int ch, PadState* o) {
    memset(o, 0, sizeof *o); o->sx = o->sy = o->cx = o->cy = 128; o->connected = ch == 0;
    if (s_scripted) {
        if (ch == 0) for (int i = 0; i < s_nscr; i++) if (g_vi_fields >= s_scr[i].at && g_vi_fields < s_scr[i].at + s_scr[i].len) { o->buttons |= s_scr[i].btn; o->sx = (u8)(o->sx + s_scr[i].x); o->sy = (u8)(o->sy + s_scr[i].y); o->cx = (u8)(o->cx + s_scr[i].cx); o->cy = (u8)(o->cy + s_scr[i].cy); }
        return;
    }
    int dev = read_pad(ch, o), moved = o->buttons || o->sx != 128 || o->sy != 128 || o->cx != 128 || o->cy != 128;
    if (ch == 0 && o->connected && (moved || s_used < 0)) s_used = dev;
    if (ch != 0 || !window_focused()) return;
    PadState was = *o;
    #define K(k) (GetAsyncKeyState(k) & 0x8000)
    // The first key of each button is the one its picture shows (buttons.c)
    static const struct { int k; u16 b; } kb[] = {{VK_SPACE, B_A}, {'F', B_B}, {VK_BACK, B_B}, {GAME_KEY_X, B_X}, {GAME_KEY_Y, B_Y}, {VK_RETURN, B_START}, {VK_ESCAPE, B_START}, {'R', B_Z}, {VK_SHIFT, B_L}, {VK_TAB, B_R},
        {VK_UP, B_UP}, {VK_DOWN, B_DOWN}, {VK_LEFT, B_LEFT}, {VK_RIGHT, B_RIGHT}};
    if (!K(VK_MENU) && !K(VK_CONTROL)) {
        for (int i = 0; i < 14; i++) if (K(kb[i].k)) o->buttons |= kb[i].b;
        if (K(VK_SHIFT)) o->lt = 255; if (K(VK_TAB)) o->rt = 255;
    }
    if (K('A')) o->sx = 28; if (K('D')) o->sx = 228; if (K('W')) o->sy = 228; if (K('S')) o->sy = 28;
    if (K('J')) o->cx = 28; if (K('L')) o->cx = 228; if (K('I')) o->cy = 228; if (K('K')) o->cy = 28;
    PadState keys = *o; int mx, my, click;
    if (window_mouse(&mx, &my, &click)) {      // it turns the camera; the faster it moves, the further the C-stick is pushed
        static u32 at; static int x, y; if (at != g_vi_fields) { at = g_vi_fields; x = (x + mx * g_mouse_speed / 20) / 2; y = (y + my * g_mouse_speed / 20) / 2; }
        if (abs(x) > 3) o->cx = (u8)(128 + (x < -100 ? -100 : x > 100 ? 100 : x)); if (abs(y) > 3) o->cy = (u8)(128 - (y < -100 ? -100 : y > 100 ? 100 : y));
        if (click) o->buttons |= B_B, keys.buttons |= B_B;
    }
    if (!moved && memcmp(&was, &keys, sizeof was)) s_used = 0;
}
