#include "runtime.h"
#include "game.h"
#include <windows.h>
#include <stdio.h>
static HWND s_wnd; static int s_full; static WINDOWPLACEMENT s_place = {sizeof s_place};
static void toggle_full(void) {
    DWORD st = GetWindowLongW(s_wnd, GWL_STYLE); s_full = !s_full;
    if (s_full) {
        MONITORINFO mi = {sizeof mi}; GetWindowPlacement(s_wnd, &s_place);
        GetMonitorInfoW(MonitorFromWindow(s_wnd, MONITOR_DEFAULTTOPRIMARY), &mi);
        SetWindowLongW(s_wnd, GWL_STYLE, st & ~WS_OVERLAPPEDWINDOW);
        SetWindowPos(s_wnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_FRAMECHANGED);
    } else {
        SetWindowLongW(s_wnd, GWL_STYLE, st | WS_OVERLAPPEDWINDOW); SetWindowPlacement(s_wnd, &s_place);
        SetWindowPos(s_wnd, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    }
}
void window_fullscreen(void) { if (!s_full) toggle_full(); }
// Remembers position, size, maximized and fullscreen state between runs.
static char s_place_path[600];
static void save_place(void) {
    if (!s_wnd || !s_place_path[0]) return;
    WINDOWPLACEMENT p = {sizeof p};
    if (s_full) p = s_place; else if (!GetWindowPlacement(s_wnd, &p)) return;
    RECT r = p.rcNormalPosition; FILE* f = fopen(s_place_path, "w"); if (!f) return;
    fprintf(f, "%ld %ld %ld %ld %d %d\n", r.left, r.top, r.right, r.bottom, p.showCmd == SW_SHOWMAXIMIZED, s_full); fclose(f);
}
static void restore_place(void) {
    WINDOWPLACEMENT p = {sizeof p}; RECT* r = &p.rcNormalPosition; int max = 0, full = 0;
    FILE* f = fopen(s_place_path, "r"); if (!f) return;
    int n = fscanf(f, "%ld %ld %ld %ld %d %d", &r->left, &r->top, &r->right, &r->bottom, &max, &full); fclose(f);
    if (n != 6 || r->right - r->left < 160 || r->bottom - r->top < 120) return;
    if (!MonitorFromRect(r, MONITOR_DEFAULTTONULL)) return;     // that monitor is gone
    p.showCmd = max ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL; SetWindowPlacement(s_wnd, &p);
    if (full) toggle_full();
}
static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_CLOSE) { save_place(); g_quit = 1; return 0; }
    if (m == WM_EXITSIZEMOVE) save_place();
    if (m == WM_SIZE && w != SIZE_MINIMIZED) gx_resize();
    if ((m == WM_SYSKEYDOWN && w == VK_RETURN) || (m == WM_KEYDOWN && w == VK_F11)) { if (!(l & 0x40000000)) toggle_full(); return 0; }
    if (m == WM_SYSCHAR) return 0;
    return DefWindowProcW(h, m, w, l);
}
void* window_create(int w, int h, const char* save_dir) {
    snprintf(s_place_path, sizeof s_place_path, "%s/window.txt", save_dir);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW c = {0}; c.lpfnWndProc = proc; c.hInstance = GetModuleHandleW(NULL); c.lpszClassName = L"JimmyRecomp";
    c.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW); c.hbrBackground = GetStockObject(BLACK_BRUSH); RegisterClassW(&c);
    RECT r = {0, 0, w, h}; AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    wchar_t t[100]; MultiByteToWideChar(CP_UTF8, 0, GAME_TITLE, -1, t, 100);
    s_wnd = CreateWindowW(c.lpszClassName, t, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, NULL, NULL, c.hInstance, NULL);
    restore_place(); if (!IsWindowVisible(s_wnd)) ShowWindow(s_wnd, SW_SHOWNORMAL);
    return s_wnd;
}
void window_pump(void) { MSG m; while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); } }
int window_focused(void) { return s_wnd && GetForegroundWindow() == s_wnd; }
