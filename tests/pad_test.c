// Checks the PlayStation controller report decoding with reports built from the documented layouts.
#include "runtime.h"
#include <stdio.h>
#include "hidpad.h"
void rt_log(const char* f, ...) { (void)f; }
static int bad; static void want(const char* n, const HidPad* p, int ok, u16 b, int lx, int ly, int lt, int rt) {
    int good = ok && p->buttons == b && p->lx == lx && p->ly == ly && p->lt == lt && p->rt == rt; if (!good) bad++;
    printf("%-24s %s (buttons %03X stick %d,%d triggers %d,%d)\n", n, good ? "ok" : "WRONG", p->buttons, p->lx, p->ly, p->lt, p->rt);
}
int main(void) {
    HidPad p; int ok;
    u8 a[64] = {1, 0, 255, 128, 128, 0x20 | 8, 0x20, 0, 10, 200}; ok = hidpad_parse(0, a, 64, &p); want("DualShock 4 USB", &p, ok, HP_CROSS | HP_OPTIONS, 0, 255, 10, 200);
    u8 b[78] = {0x11, 0xC0, 0, 255, 0, 128, 128, 0x80 | 2, 0x02, 0, 0, 255}; ok = hidpad_parse(0, b, 78, &p); want("DualShock 4 Bluetooth", &p, ok, HP_TRIANGLE | HP_RIGHT | HP_R1, 255, 0, 0, 255);
    u8 c[64] = {1, 0, 255, 128, 128, 33, 44, 9, 0x10 | 0, 0x01}; c[28] = 5; ok = hidpad_parse(1, c, 64, &p); want("DualSense USB", &p, ok, HP_SQUARE | HP_UP | HP_L1, 0, 255, 33, 44);
    u8 d[78] = {0x31, 1, 12, 34, 128, 128, 55, 66, 9, 0x40 | 8, 0x20}; ok = hidpad_parse(1, d, 78, &p); want("DualSense Bluetooth", &p, ok, HP_CIRCLE | HP_OPTIONS, 12, 34, 55, 66);
    u8 e[78] = {1, 12, 34, 128, 128, 0x20 | 5, 0, 0, 77, 88}; ok = hidpad_parse(1, e, 78, &p); want("DualSense simple mode", &p, ok, HP_CROSS | HP_DOWN | HP_LEFT, 12, 34, 77, 88);
    // Vibration reports: size, motor bytes, and the checksum Bluetooth needs (over 0xA2 and the first 74 bytes)
    static const struct { const char* n; int ds5, bt; u32 size; int id, weak; } r[] = {{"DualSense USB motors", 1, 0, 48, 0x02, 3}, {"DualShock 4 USB motors", 0, 0, 32, 0x05, 4}, {"DualSense BT motors", 1, 1, 78, 0x31, 4}, {"DualShock 4 BT motors", 0, 1, 78, 0x11, 6}};
    for (int i = 0; i < 4; i++) {
        u8 o[78], q[79]; u32 n = hidpad_rumble_report(r[i].ds5, r[i].bt, 1, o); int good = n == r[i].size && o[0] == r[i].id && o[r[i].weak] && o[r[i].weak + 1];
        if (r[i].bt) { q[0] = 0xA2; memcpy(q + 1, o, 78); u32 c = ~0u; for (int k = 0; k < 79; k++) { c ^= q[k]; for (int b2 = 0; b2 < 8; b2++) c = c >> 1 ^ (0xEDB88320u & (0u - (c & 1))); } good = good && c == 0xDEBB20E3u; }
        hidpad_rumble_report(r[i].ds5, r[i].bt, 0, o); good = good && !o[r[i].weak] && !o[r[i].weak + 1]; if (!good) bad++; printf("%-24s %s\n", r[i].n, good ? "ok" : "WRONG");
    }
    return bad;
}
