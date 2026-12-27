// Controller input: Xbox (XInput) and PlayStation (hidpad.c) controllers, keyboard on
// port 1, or a test script. Controllers fill the four ports in order, Xbox first.
#include "runtime.h"
#include <windows.h>
#include <xinput.h>
#include <stdio.h>
#include "hidpad.h"

enum { B_LEFT = 1, B_RIGHT = 2, B_DOWN = 4, B_UP = 8, B_Z = 0x10, B_R = 0x20, B_L = 0x40, B_A = 0x100, B_B = 0x200, B_X = 0x400, B_Y = 0x800, B_START = 0x1000 };
static struct { u32 at, len; u16 btn; s8 x, y; } s_scr[1024]; static int s_nscr, s_scripted;

// Script lines: <field> <duration> <button names or stick=x,y>
int input_script(const char* path) {
    FILE* f = fopen(path, "r"); if (!f) { fprintf(stderr, "cannot open %s\n", path); return 0; }
    static const struct { const char* n; u16 b; } nm[] = {{"A", B_A}, {"B", B_B}, {"X", B_X}, {"Y", B_Y}, {"Z", B_Z}, {"L", B_L}, {"R", B_R}, {"START", B_START}, {"UP", B_UP}, {"DOWN", B_DOWN}, {"LEFT", B_LEFT}, {"RIGHT", B_RIGHT}};
    char line[200];
    while (fgets(line, sizeof line, f) && s_nscr < 1024) {
        char* t = strtok(line, " \t\r\n"); if (!t || *t == '#') continue;
        s_scr[s_nscr].at = strtoul(t, NULL, 0); t = strtok(NULL, " \t\r\n"); if (!t) continue; s_scr[s_nscr].len = strtoul(t, NULL, 0);
        while ((t = strtok(NULL, " \t\r\n"))) {
            int x, y; if (sscanf(t, "stick=%d,%d", &x, &y) == 2) { s_scr[s_nscr].x = (s8)x; s_scr[s_nscr].y = (s8)y; }
            for (int i = 0; i < 12; i++) if (!strcmp(t, nm[i].n)) s_scr[s_nscr].btn |= nm[i].b;
        }
        s_nscr++;
    }
    fclose(f); s_scripted = 1; return 1;
}
static u8 axis(int v, int dead) {
    if (v > -dead && v < dead) return 128;
    int s = v < 0 ? -1 : 1; v = 128 + s * (int)((float)(abs(v) - dead) / (32767 - dead) * 100); return (u8)(v < 28 ? 28 : v > 228 ? 228 : v);
}
static u8 axis8(int v) { v -= 128; int s = v < 0 ? -1 : 1, m = abs(v); if (m < 14) return 128; v = 128 + s * (m - 14) * 100 / 113; return (u8)(v < 28 ? 28 : v > 228 ? 228 : v); }
static void add_sony(const HidPad* p, PadState* o) {
    static const struct { u16 h, g; } m[] = {{HP_CROSS, B_A}, {HP_CIRCLE, B_B}, {HP_SQUARE, B_X}, {HP_TRIANGLE, B_Y}, {HP_OPTIONS, B_START}, {HP_R1, B_Z}, {HP_L1, B_Z}, {HP_UP, B_UP}, {HP_DOWN, B_DOWN}, {HP_LEFT, B_LEFT}, {HP_RIGHT, B_RIGHT}};
    for (int i = 0; i < 11; i++) if (p->buttons & m[i].h) o->buttons |= m[i].g;
    o->lt = p->lt; o->rt = p->rt; if (o->lt > 200) o->buttons |= B_L; if (o->rt > 200) o->buttons |= B_R;
    o->sx = axis8(p->lx); o->sy = axis8(255 - p->ly); o->cx = axis8(p->rx); o->cy = axis8(255 - p->ry);
}
// Which controller drives a port: bit 4 set = PlayStation. Rechecked every half second.
static int s_port[4] = {-1, -1, -1, -1};
static void assign_ports(void) {
    static u32 next; if (g_vi_fields < next && next) return; next = g_vi_fields + 30;
    int found[8], n = 0; XINPUT_STATE st; HidPad p; static u32 retry[4];
    for (int i = 0; i < 4; i++) if (g_vi_fields >= retry[i]) { if (XInputGetState(i, &st) == ERROR_SUCCESS) found[n++] = i; else retry[i] = g_vi_fields + 120 + 7 * i; }
    for (int i = 0; i < 4; i++) if (hidpad_get(i, &p)) found[n++] = 16 | i;
    for (int i = 0; i < 4; i++) { int k = i < n ? found[i] : -1; if (k != s_port[i]) { s_port[i] = k; if (k >= 0) rt_log("input: port %d uses %s controller %d", i + 1, k & 16 ? "PlayStation" : "Xbox", (k & 3) + 1); } }
}
void input_poll(int ch, PadState* o) {
    memset(o, 0, sizeof *o); o->sx = o->sy = o->cx = o->cy = 128; o->connected = ch == 0;
    if (s_scripted) {
        if (ch == 0) for (int i = 0; i < s_nscr; i++) if (g_vi_fields >= s_scr[i].at && g_vi_fields < s_scr[i].at + s_scr[i].len) { o->buttons |= s_scr[i].btn; o->sx = (u8)(o->sx + s_scr[i].x); o->sy = (u8)(o->sy + s_scr[i].y); }
        return;
    }
    XINPUT_STATE st; HidPad hp; assign_ports(); int src = s_port[ch];
    if (src >= 16) { if (hidpad_get(src & 3, &hp)) { o->connected = 1; add_sony(&hp, o); } }
    else if (src >= 0) {
        if (XInputGetState(src, &st) == ERROR_SUCCESS) {
            const XINPUT_GAMEPAD* g = &st.Gamepad; WORD b = g->wButtons; o->connected = 1;
            static const struct { WORD x; u16 g; } m[] = {{XINPUT_GAMEPAD_A, B_A}, {XINPUT_GAMEPAD_B, B_B}, {XINPUT_GAMEPAD_X, B_X}, {XINPUT_GAMEPAD_Y, B_Y}, {XINPUT_GAMEPAD_START, B_START}, {XINPUT_GAMEPAD_RIGHT_SHOULDER, B_Z}, {XINPUT_GAMEPAD_LEFT_SHOULDER, B_Z},
                {XINPUT_GAMEPAD_DPAD_UP, B_UP}, {XINPUT_GAMEPAD_DPAD_DOWN, B_DOWN}, {XINPUT_GAMEPAD_DPAD_LEFT, B_LEFT}, {XINPUT_GAMEPAD_DPAD_RIGHT, B_RIGHT}};
            for (int i = 0; i < 11; i++) if (b & m[i].x) o->buttons |= m[i].g;
            o->lt = g->bLeftTrigger; o->rt = g->bRightTrigger; if (o->lt > 200) o->buttons |= B_L; if (o->rt > 200) o->buttons |= B_R;
            o->sx = axis(g->sThumbLX, 7849); o->sy = axis(g->sThumbLY, 7849); o->cx = axis(g->sThumbRX, 8689); o->cy = axis(g->sThumbRY, 8689);
        }
    }
    if (ch != 0 || !window_focused()) return;
    #define K(k) (GetAsyncKeyState(k) & 0x8000)
    static const struct { int k; u16 b; } kb[] = {{'X', B_A}, {VK_SPACE, B_A}, {'Z', B_B}, {'C', B_X}, {'V', B_Y}, {VK_RETURN, B_START}, {'F', B_Z}, {'Q', B_L}, {'E', B_R}, {'T', B_UP}, {'G', B_DOWN}, {'R', B_LEFT}, {'Y', B_RIGHT}};
    if (!K(VK_MENU)) for (int i = 0; i < 13; i++) if (K(kb[i].k)) o->buttons |= kb[i].b;
    if (K('Q')) o->lt = 255; if (K('E')) o->rt = 255;
    if (K('A') || K(VK_LEFT)) o->sx = 28; if (K('D') || K(VK_RIGHT)) o->sx = 228; if (K('W') || K(VK_UP)) o->sy = 228; if (K('S') || K(VK_DOWN)) o->sy = 28;
    if (K('J')) o->cx = 28; if (K('L')) o->cx = 228; if (K('I')) o->cy = 228; if (K('K')) o->cy = 28;
}
