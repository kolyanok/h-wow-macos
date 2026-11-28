#ifndef HWOW_WINDOWS_BRIDGE_H
#define HWOW_WINDOWS_BRIDGE_H
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
/* Swift's Windows SDK imports the umbrella as Clang modules. Import each
 * used leaf header explicitly so HANDLE types and APIs stay visible while
 * Clang builds the bridging-header PCH. */
#include <minwindef.h>
#include <windef.h>
#include <winnt.h>
#include <winbase.h>
#include <winuser.h>
#include <wingdi.h>
#include <libloaderapi.h>
#include <commctrl.h>
#include <stdint.h>
#include "../engine.h"

/* This header only normalizes Win32's pointer-heavy ABI for Swift. Layout,
 * labels, control creation, events and application state live in App.swift. */
extern intptr_t hwow_swift_window_proc(uintptr_t window, uint32_t message,
                                      uintptr_t wparam, intptr_t lparam);

static inline LRESULT CALLBACK hw_ui_window_proc(HWND window, UINT message,
                                                 WPARAM wparam, LPARAM lparam) {
    return (LRESULT)hwow_swift_window_proc((uintptr_t)window, (uint32_t)message,
                                         (uintptr_t)wparam, (intptr_t)lparam);
}

static inline HBRUSH hw_ui_background(void) {
    static HBRUSH brush = NULL;
    if (!brush) brush = CreateSolidBrush(RGB(29, 29, 31));
    return brush;
}

static inline int32_t hw_ui_dpi(uintptr_t window) {
    HDC dc = GetDC((HWND)window);
    int32_t dpi = dc ? GetDeviceCaps(dc, LOGPIXELSY) : 96;
    if (dc) ReleaseDC((HWND)window, dc);
    return dpi > 0 ? dpi : 96;
}

static inline uintptr_t hw_ui_make_window(const uint16_t *title, int32_t width, int32_t height) {
    INITCOMMONCONTROLSEX common = {sizeof(common), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&common);
    SetProcessDPIAware();
    HINSTANCE instance = GetModuleHandleW(NULL);
    WNDCLASSEXW cls;
    ZeroMemory(&cls, sizeof(cls));
    cls.cbSize = sizeof(cls);
    cls.lpfnWndProc = hw_ui_window_proc;
    cls.hInstance = instance;
    cls.hCursor = LoadCursorW(NULL, IDC_ARROW);
    cls.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    cls.hbrBackground = hw_ui_background();
    cls.lpszClassName = L"HWoWSwiftWindows";
    RegisterClassExW(&cls);
    int dpi = hw_ui_dpi(0);
    RECT rect = {0, 0, MulDiv(width, dpi, 96), MulDiv(height, dpi, 96)};
    AdjustWindowRectEx(&rect, WS_OVERLAPPEDWINDOW, FALSE, WS_EX_CONTROLPARENT);
    return (uintptr_t)CreateWindowExW(WS_EX_CONTROLPARENT, cls.lpszClassName,
        (LPCWSTR)title, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
        rect.right - rect.left, rect.bottom - rect.top, NULL, NULL, instance, NULL);
}

static inline uintptr_t hw_ui_control(uintptr_t parent, int32_t identifier,
                                     int32_t kind, const uint16_t *text) {
    LPCWSTR cls = L"STATIC";
    DWORD style = WS_CHILD | WS_VISIBLE;
    DWORD extended = 0;
    switch (kind) {
        case 1: cls = L"BUTTON"; style |= BS_PUSHBUTTON | WS_TABSTOP; break;
        case 2: cls = L"BUTTON"; style |= BS_AUTOCHECKBOX | WS_TABSTOP; break;
        case 3: cls = L"EDIT"; style |= ES_AUTOHSCROLL | WS_TABSTOP; extended = WS_EX_CLIENTEDGE; break;
        case 4: cls = L"COMBOBOX"; style |= CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP; break;
        case 5: cls = L"LISTBOX"; style |= LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_VSCROLL | WS_HSCROLL | WS_TABSTOP;
                extended = WS_EX_CLIENTEDGE; break;
        case 6: cls = TRACKBAR_CLASSW; style |= TBS_HORZ | TBS_AUTOTICKS | WS_TABSTOP; break;
        case 7: cls = L"STATIC"; style |= SS_ETCHEDHORZ; break;
        default: style |= SS_LEFT; break;
    }
    return (uintptr_t)CreateWindowExW(extended, cls, (LPCWSTR)text, style,
        0, 0, 1, 1, (HWND)parent, (HMENU)(INT_PTR)identifier,
        GetModuleHandleW(NULL), NULL);
}

static inline void hw_ui_move(uintptr_t handle, int32_t x, int32_t y, int32_t w, int32_t h) {
    int dpi = hw_ui_dpi(handle);
    MoveWindow((HWND)handle, MulDiv(x, dpi, 96), MulDiv(y, dpi, 96),
               MulDiv(w, dpi, 96), MulDiv(h, dpi, 96), TRUE);
}

static inline int32_t hw_ui_client_width(uintptr_t window) {
    RECT rect = {0}; GetClientRect((HWND)window, &rect);
    return MulDiv(rect.right, 96, hw_ui_dpi(window));
}

static inline int32_t hw_ui_client_height(uintptr_t window) {
    RECT rect = {0}; GetClientRect((HWND)window, &rect);
    return MulDiv(rect.bottom, 96, hw_ui_dpi(window));
}

static inline void hw_ui_minimum_size(uintptr_t window, intptr_t data, int32_t w, int32_t h) {
    MINMAXINFO *info = (MINMAXINFO *)data;
    if (!info) return;
    int dpi = hw_ui_dpi(window);
    info->ptMinTrackSize.x = MulDiv(w, dpi, 96);
    info->ptMinTrackSize.y = MulDiv(h, dpi, 96);
}

static inline void hw_ui_text(uintptr_t handle, const uint16_t *text) { SetWindowTextW((HWND)handle, (LPCWSTR)text); }
static inline int32_t hw_ui_get_text(uintptr_t handle, uint16_t *text, int32_t capacity) {
    return (int32_t)GetWindowTextW((HWND)handle, (LPWSTR)text, capacity);
}
static inline void hw_ui_enable(uintptr_t handle, int32_t enabled) { EnableWindow((HWND)handle, enabled != 0); }
static inline void hw_ui_check(uintptr_t handle, int32_t checked) {
    SendMessageW((HWND)handle, BM_SETCHECK, checked ? BST_CHECKED : BST_UNCHECKED, 0);
}
static inline int32_t hw_ui_checked(uintptr_t handle) {
    return SendMessageW((HWND)handle, BM_GETCHECK, 0, 0) == BST_CHECKED;
}
static inline void hw_ui_combo_reset(uintptr_t handle) { SendMessageW((HWND)handle, CB_RESETCONTENT, 0, 0); }
static inline void hw_ui_combo_add(uintptr_t handle, const uint16_t *text) {
    SendMessageW((HWND)handle, CB_ADDSTRING, 0, (LPARAM)text);
}
static inline void hw_ui_combo_select(uintptr_t handle, int32_t index) {
    SendMessageW((HWND)handle, CB_SETCURSEL, (WPARAM)(INT_PTR)index, 0);
}
static inline int32_t hw_ui_combo_index(uintptr_t handle) {
    return (int32_t)SendMessageW((HWND)handle, CB_GETCURSEL, 0, 0);
}
static inline void hw_ui_list_reset(uintptr_t handle) { SendMessageW((HWND)handle, LB_RESETCONTENT, 0, 0); }
static inline void hw_ui_list_add(uintptr_t handle, const uint16_t *text) {
    SendMessageW((HWND)handle, LB_ADDSTRING, 0, (LPARAM)text);
}
static inline void hw_ui_list_select(uintptr_t handle, int32_t index) {
    SendMessageW((HWND)handle, LB_SETCURSEL, (WPARAM)(INT_PTR)index, 0);
}
static inline int32_t hw_ui_list_index(uintptr_t handle) {
    return (int32_t)SendMessageW((HWND)handle, LB_GETCURSEL, 0, 0);
}
static inline void hw_ui_slider_range(uintptr_t handle, int32_t minimum, int32_t maximum) {
    SendMessageW((HWND)handle, TBM_SETRANGEMIN, FALSE, minimum);
    SendMessageW((HWND)handle, TBM_SETRANGEMAX, TRUE, maximum);
}
static inline void hw_ui_slider_position(uintptr_t handle, int32_t position) {
    SendMessageW((HWND)handle, TBM_SETPOS, TRUE, position);
}
static inline int32_t hw_ui_slider_value(uintptr_t handle) {
    return (int32_t)SendMessageW((HWND)handle, TBM_GETPOS, 0, 0);
}
static inline uintptr_t hw_ui_font(uintptr_t window, int32_t points, int32_t bold) {
    return (uintptr_t)CreateFontW(-MulDiv(points, hw_ui_dpi(window), 72), 0, 0, 0,
        bold ? FW_SEMIBOLD : FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
}
static inline void hw_ui_set_font(uintptr_t handle, uintptr_t font) {
    SendMessageW((HWND)handle, WM_SETFONT, (WPARAM)font, TRUE);
}
static inline void hw_ui_delete_font(uintptr_t font) { if (font) DeleteObject((HGDIOBJ)font); }
static inline intptr_t hw_ui_control_colour(uintptr_t dc, intptr_t control, int32_t accent) {
    SetTextColor((HDC)dc, !IsWindowEnabled((HWND)control) ? RGB(145,145,145)
        : accent ? RGB(250,195,94) : RGB(235,235,235));
    SetBkColor((HDC)dc, RGB(29,29,31));
    return (intptr_t)hw_ui_background();
}
static inline int32_t hw_ui_control_id(intptr_t handle) { return (int32_t)GetDlgCtrlID((HWND)handle); }
static inline void hw_ui_show(uintptr_t window) { ShowWindow((HWND)window, SW_SHOWNORMAL); UpdateWindow((HWND)window); }
static inline void hw_ui_destroy(uintptr_t window) { DestroyWindow((HWND)window); }
static inline void hw_ui_timer(uintptr_t window) { SetTimer((HWND)window, 1, 100, NULL); }
static inline void hw_ui_stop_timer(uintptr_t window) { KillTimer((HWND)window, 1); }
static inline void hw_ui_post(uintptr_t window, uint32_t message) { PostMessageW((HWND)window, message, 0, 0); }
static inline void hw_ui_quit(void) { PostQuitMessage(0); }
static inline intptr_t hw_ui_default(uintptr_t window, uint32_t message, uintptr_t wp, intptr_t lp) {
    return (intptr_t)DefWindowProcW((HWND)window, message, (WPARAM)wp, (LPARAM)lp);
}
static inline int32_t hw_ui_loop(uintptr_t window) {
    MSG msg;
    int status;
    while ((status = (int)GetMessageW(&msg, NULL, 0, 0)) > 0) {
        if (!IsDialogMessageW((HWND)window, &msg)) {
            TranslateMessage(&msg); DispatchMessageW(&msg);
        }
    }
    return status < 0 ? 1 : (int32_t)msg.wParam;
}
#endif

