// PlayStation controllers (DualShock 4, DualSense, DualSense Edge) over USB or Bluetooth.
// Windows only offers these as plain HID devices, so a background thread finds them and
// reads their input reports. Xbox controllers go through XInput instead (input.c).
#include "runtime.h"
#include <windows.h>
#include <hidsdi.h>
#include <setupapi.h>
#include "hidpad.h"

typedef struct { HANDLE h, ev; OVERLAPPED ov; u8 buf[600]; DWORD len; int pending, dualsense, bluetooth, writable, rumbling; DWORD out_len; WCHAR path[300]; } Dev;
static Dev s_dev[4]; static HidPad s_pad[4]; static CRITICAL_SECTION s_cs; static volatile LONG s_started; static HANDLE s_wake; static volatile LONG s_rumble[4];

static u32 crc32_of(u32 c, const u8* p, u32 n) { while (n--) { c ^= *p++; for (int k = 0; k < 8; k++) c = c >> 1 ^ (0xEDB88320u & (0u - (c & 1))); } return c; }
// Turns both motors on or off and leaves everything else (light bar, triggers) alone
u32 hidpad_rumble_report(int dualsense, int bt, int on, u8 o[78]) {
    u8 weak = on ? 160 : 0, strong = on ? 200 : 0; memset(o, 0, 78);
    if (!bt) {
        if (dualsense) { o[0] = 0x02; o[1] = 0x03; o[3] = weak; o[4] = strong; return 48; }
        o[0] = 0x05; o[1] = 0x01; o[4] = weak; o[5] = strong; return 32;
    }
    if (dualsense) { o[0] = 0x31; o[1] = 0x02; o[2] = 0x03; o[4] = weak; o[5] = strong; }
    else { o[0] = 0x11; o[1] = 0xC4; o[3] = 0x01; o[6] = weak; o[7] = strong; }
    static const u8 head = 0xA2; u32 c = ~crc32_of(crc32_of(~0u, &head, 1), o, 74); for (int i = 0; i < 4; i++) o[74 + i] = (u8)(c >> (i * 8)); return 78;
}
static void send_rumble(Dev* d, int on) {
    u8 b[600] = {0}; DWORD n = hidpad_rumble_report(d->dualsense, d->bluetooth, on, b), got; if (d->out_len > n && d->out_len <= sizeof b) n = d->out_len;
    OVERLAPPED ov = {0}; ov.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL); d->rumbling = on; if (!ov.hEvent) return;
    int ok = WriteFile(d->h, b, n, NULL, &ov);
    if (!ok && GetLastError() == ERROR_IO_PENDING) { if (WaitForSingleObject(ov.hEvent, 200) != WAIT_OBJECT_0) CancelIoEx(d->h, &ov); ok = GetOverlappedResult(d->h, &ov, &got, TRUE); }
    if (!ok) { d->writable = 0; rt_log("input: this controller does not take vibration (error %lu)", GetLastError()); }
    CloseHandle(ov.hEvent);
}
void hidpad_rumble(int i, int on) { if (s_started && s_wake && InterlockedExchange(&s_rumble[i], on) != on) SetEvent(s_wake); }

int hidpad_parse(int dualsense, const u8* r, u32 n, HidPad* o) {
    const u8* d, * b; u8 lt, rt;
    if (n < 10) return 0;
    if (r[0] == 0x01 && dualsense && n > 60 && (r[11] | r[12] | r[13] | r[14] | r[28] | r[29] | r[33])) { d = r + 1; lt = d[4]; rt = d[5]; b = d + 7; }  // USB
    else if (r[0] == 0x31 && dualsense && n > 12) { d = r + 2; lt = d[4]; rt = d[5]; b = d + 7; }   // Bluetooth, full report
    else if (r[0] == 0x01) { d = r + 1; b = d + 4; lt = d[7]; rt = d[8]; }                          // DualShock 4 USB, or either pad's simple Bluetooth report
    else if (r[0] == 0x11 && !dualsense && n > 12) { d = r + 3; b = d + 4; lt = d[7]; rt = d[8]; }  // DualShock 4 Bluetooth, full report
    else return 0;
    static const u8 hat[16] = {HP_UP, HP_UP | HP_RIGHT, HP_RIGHT, HP_RIGHT | HP_DOWN, HP_DOWN, HP_DOWN | HP_LEFT, HP_LEFT, HP_LEFT | HP_UP};
    memset(o, 0, sizeof *o); o->connected = 1; o->lx = d[0]; o->ly = d[1]; o->rx = d[2]; o->ry = d[3]; o->lt = lt; o->rt = rt;
    o->buttons = hat[b[0] & 15];
    static const struct { u8 at, bit; u16 b; } m[] = {{0, 0x10, HP_SQUARE}, {0, 0x20, HP_CROSS}, {0, 0x40, HP_CIRCLE}, {0, 0x80, HP_TRIANGLE}, {1, 0x01, HP_L1}, {1, 0x02, HP_R1}, {1, 0x20, HP_OPTIONS}, {1, 0x10, HP_SHARE}};
    for (int i = 0; i < 7; i++) if (b[m[i].at] & m[i].bit) o->buttons |= m[i].b;
    return 1;
}
static void drop(int i) {
    Dev* d = &s_dev[i]; if (d->pending) { DWORD n; CancelIoEx(d->h, &d->ov); GetOverlappedResult(d->h, &d->ov, &n, TRUE); }
    CloseHandle(d->h); CloseHandle(d->ev); memset(d, 0, sizeof *d);
    EnterCriticalSection(&s_cs); memset(&s_pad[i], 0, sizeof s_pad[i]); LeaveCriticalSection(&s_cs); rt_log("input: PlayStation controller %d disconnected", i + 1);
}
static void start_read(int i) {
    Dev* d = &s_dev[i]; ResetEvent(d->ev); memset(&d->ov, 0, sizeof d->ov); d->ov.hEvent = d->ev;
    if (ReadFile(d->h, d->buf, d->len, NULL, &d->ov) || GetLastError() == ERROR_IO_PENDING) d->pending = 1; else drop(i);
}
static void scan(void) {
    GUID g; HidD_GetHidGuid(&g); HDEVINFO di = SetupDiGetClassDevsW(&g, NULL, NULL, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE); if (di == INVALID_HANDLE_VALUE) return;
    SP_DEVICE_INTERFACE_DATA id = {sizeof id};
    for (DWORD k = 0; SetupDiEnumDeviceInterfaces(di, NULL, &g, k, &id); k++) {
        union { SP_DEVICE_INTERFACE_DETAIL_DATA_W d; u8 b[1200]; } u; u.d.cbSize = sizeof u.d;
        if (!SetupDiGetDeviceInterfaceDetailW(di, &id, &u.d, sizeof u, NULL, NULL)) continue;
        int slot = -1, known = 0; for (int i = 3; i >= 0; i--) { if (!s_dev[i].h) slot = i; else if (!wcscmp(s_dev[i].path, u.d.DevicePath)) known = 1; }
        if (known || slot < 0 || wcslen(u.d.DevicePath) >= 300) continue;
        HANDLE q = CreateFileW(u.d.DevicePath, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL); if (q == INVALID_HANDLE_VALUE) continue;
        HIDD_ATTRIBUTES a = {sizeof a}; PHIDP_PREPARSED_DATA pp; HIDP_CAPS c = {0}; int ok = HidD_GetAttributes(q, &a) && a.VendorID == 0x054C;
        int ds5 = a.ProductID == 0x0CE6 || a.ProductID == 0x0DF2, ds4 = a.ProductID == 0x05C4 || a.ProductID == 0x09CC || a.ProductID == 0x0BA0;
        if (ok && HidD_GetPreparsedData(q, &pp)) { HidP_GetCaps(pp, &c); HidD_FreePreparsedData(pp); } CloseHandle(q);
        if (!ok || !(ds4 || ds5) || c.UsagePage != 1 || (c.Usage != 5 && c.Usage != 4) || c.InputReportByteLength > 600) continue;
        int wr = 1; HANDLE h = CreateFileW(u.d.DevicePath, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
        if (h == INVALID_HANDLE_VALUE) { wr = 0; h = CreateFileW(u.d.DevicePath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL); } if (h == INVALID_HANDLE_VALUE) continue;
        Dev* d = &s_dev[slot]; d->h = h; d->ev = CreateEventW(NULL, TRUE, FALSE, NULL); d->len = c.InputReportByteLength; d->dualsense = ds5; d->bluetooth = c.InputReportByteLength != 64; d->writable = wr; d->out_len = c.OutputReportByteLength; wcscpy(d->path, u.d.DevicePath);
        rt_log("input: %s connected as PlayStation controller %d", ds5 ? "DualSense" : "DualShock 4", slot + 1); start_read(slot);
    }
    SetupDiDestroyDeviceInfoList(di);
}
static DWORD WINAPI worker(void* u) {
    (void)u; ULONGLONG next = 0;
    for (;;) {
        if (GetTickCount64() >= next) { scan(); next = GetTickCount64() + 2000; }
        for (int i = 0; i < 4; i++) if (s_dev[i].h && s_dev[i].writable && s_dev[i].rumbling != s_rumble[i]) send_rumble(&s_dev[i], s_rumble[i]);
        HANDLE w[5]; int idx[5]; DWORD n = 0; w[n++] = s_wake; for (int i = 0; i < 4; i++) if (s_dev[i].pending) { idx[n] = i; w[n++] = s_dev[i].ev; }
        DWORD r = WaitForMultipleObjects(n, w, FALSE, 500); if (r == WAIT_TIMEOUT || r == WAIT_OBJECT_0 || r >= n) continue;
        int i = idx[r]; DWORD got = 0; Dev* d = &s_dev[i];
        if (!GetOverlappedResult(d->h, &d->ov, &got, FALSE)) { d->pending = 0; drop(i); continue; }
        HidPad p; if (hidpad_parse(d->dualsense, d->buf, got, &p)) { EnterCriticalSection(&s_cs); s_pad[i] = p; LeaveCriticalSection(&s_cs); }
        d->pending = 0; start_read(i);
    }
}
int hidpad_get(int i, HidPad* o) {
    if (!InterlockedExchange(&s_started, 1)) { InitializeCriticalSection(&s_cs); s_wake = CreateEventW(NULL, FALSE, FALSE, NULL); CloseHandle(CreateThread(NULL, 0, worker, NULL, 0, NULL)); }
    EnterCriticalSection(&s_cs); *o = s_pad[i]; LeaveCriticalSection(&s_cs); return o->connected;
}
