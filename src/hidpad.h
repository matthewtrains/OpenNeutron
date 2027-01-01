#pragma once
enum { HP_UP = 1, HP_DOWN = 2, HP_LEFT = 4, HP_RIGHT = 8, HP_SQUARE = 0x10, HP_CROSS = 0x20, HP_CIRCLE = 0x40, HP_TRIANGLE = 0x80, HP_L1 = 0x100, HP_R1 = 0x200, HP_OPTIONS = 0x400, HP_SHARE = 0x800 };
typedef struct { int connected; u16 buttons; u8 lx, ly, rx, ry, lt, rt; } HidPad;   // stick axes 0-255, y grows downwards
int hidpad_get(int index, HidPad* out);
int hidpad_parse(int dualsense, const u8* report, u32 size, HidPad* out);
void hidpad_rumble(int index, int on);
u32 hidpad_rumble_report(int dualsense, int bluetooth, int on, u8 out[78]);   // returns its size
