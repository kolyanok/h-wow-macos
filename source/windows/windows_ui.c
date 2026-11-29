#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <minwindef.h>
#include <windef.h>
#include <winnt.h>
#include <winbase.h>
#include <winuser.h>
#include <wingdi.h>
#include <libloaderapi.h>
#include <commctrl.h>
#include <stdint.h>
#include <string.h>
#include "WindowsBridge.h"


static LRESULT CALLBACK hw_ui_window_proc(HWND window, UINT message,
                                                 WPARAM wparam, LPARAM lparam) {
    return (LRESULT)hwow_swift_window_proc((uintptr_t)window, (uint32_t)message,
                                         (uintptr_t)wparam, (intptr_t)lparam);
}

static HBRUSH hw_ui_background(void) {
    static HBRUSH brush = NULL;
    if (!brush) brush = CreateSolidBrush(RGB(29, 29, 31));
    return brush;
}

int32_t hw_ui_dpi(uintptr_t window) {
    HDC dc = GetDC((HWND)window);
    int32_t dpi = dc ? GetDeviceCaps(dc, LOGPIXELSY) : 96;
    if (dc) ReleaseDC((HWND)window, dc);
    return dpi > 0 ? dpi : 96;
}

uintptr_t hw_ui_make_window(const uint16_t *title, int32_t width, int32_t height) {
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

uintptr_t hw_ui_make_editor(uintptr_t owner, const uint16_t *title, int32_t width, int32_t height) {
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    const DWORD extended = WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT;
    int dpi = hw_ui_dpi(owner);
    RECT rect = {0, 0, MulDiv(width, dpi, 96), MulDiv(height, dpi, 96)};
    AdjustWindowRectEx(&rect, style, FALSE, extended);
    RECT parent = {0};
    GetWindowRect((HWND)owner, &parent);
    int w = rect.right - rect.left, h = rect.bottom - rect.top;
    int x = parent.left + ((parent.right - parent.left) - w) / 2;
    int y = parent.top + ((parent.bottom - parent.top) - h) / 2;
    return (uintptr_t)CreateWindowExW(extended, L"HWoWSwiftWindows", (LPCWSTR)title,
        style, x, y, w, h, (HWND)owner, NULL, GetModuleHandleW(NULL), NULL);
}

void hw_ui_activate(uintptr_t window) { SetForegroundWindow((HWND)window); }
void hw_ui_focus(uintptr_t handle) { SetFocus((HWND)handle); }
int32_t hw_ui_confirm(uintptr_t owner, const uint16_t *title, const uint16_t *message) {
    return MessageBoxW((HWND)owner, (LPCWSTR)message, (LPCWSTR)title,
        MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES;
}

uintptr_t hw_ui_control(uintptr_t parent, int32_t identifier,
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
        case 8: cls = L"EDIT"; style |= ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL | WS_TABSTOP;
                extended = WS_EX_CLIENTEDGE; break;
        default: style |= SS_LEFT; break;
    }
    return (uintptr_t)CreateWindowExW(extended, cls, (LPCWSTR)text, style,
        0, 0, 1, 1, (HWND)parent, (HMENU)(INT_PTR)identifier,
        GetModuleHandleW(NULL), NULL);
}

void hw_ui_move(uintptr_t handle, int32_t x, int32_t y, int32_t w, int32_t h) {
    int dpi = hw_ui_dpi(handle);
    MoveWindow((HWND)handle, MulDiv(x, dpi, 96), MulDiv(y, dpi, 96),
               MulDiv(w, dpi, 96), MulDiv(h, dpi, 96), TRUE);
}

int32_t hw_ui_client_width(uintptr_t window) {
    RECT rect = {0}; GetClientRect((HWND)window, &rect);
    return MulDiv(rect.right, 96, hw_ui_dpi(window));
}

int32_t hw_ui_client_height(uintptr_t window) {
    RECT rect = {0}; GetClientRect((HWND)window, &rect);
    return MulDiv(rect.bottom, 96, hw_ui_dpi(window));
}

void hw_ui_minimum_size(uintptr_t window, intptr_t data, int32_t w, int32_t h) {
    MINMAXINFO *info = (MINMAXINFO *)data;
    if (!info) return;
    int dpi = hw_ui_dpi(window);
    info->ptMinTrackSize.x = MulDiv(w, dpi, 96);
    info->ptMinTrackSize.y = MulDiv(h, dpi, 96);
}

void hw_ui_text(uintptr_t handle, const uint16_t *text) { SetWindowTextW((HWND)handle, (LPCWSTR)text); }
int32_t hw_ui_get_text(uintptr_t handle, uint16_t *text, int32_t capacity) {
    return (int32_t)GetWindowTextW((HWND)handle, (LPWSTR)text, capacity);
}
int32_t hw_ui_text_length(uintptr_t handle) { return (int32_t)GetWindowTextLengthW((HWND)handle); }
void hw_ui_limit_text(uintptr_t handle, int32_t maximum) {
    SendMessageW((HWND)handle, EM_SETLIMITTEXT, (WPARAM)maximum, 0);
}
void hw_ui_enable(uintptr_t handle, int32_t enabled) { EnableWindow((HWND)handle, enabled != 0); }
int32_t hw_ui_enabled(uintptr_t handle) { return IsWindowEnabled((HWND)handle) != FALSE; }
void hw_ui_check(uintptr_t handle, int32_t checked) {
    SendMessageW((HWND)handle, BM_SETCHECK, checked ? BST_CHECKED : BST_UNCHECKED, 0);
}
int32_t hw_ui_checked(uintptr_t handle) {
    return SendMessageW((HWND)handle, BM_GETCHECK, 0, 0) == BST_CHECKED;
}
void hw_ui_combo_reset(uintptr_t handle) { SendMessageW((HWND)handle, CB_RESETCONTENT, 0, 0); }
void hw_ui_combo_add(uintptr_t handle, const uint16_t *text) {
    SendMessageW((HWND)handle, CB_ADDSTRING, 0, (LPARAM)text);
}
void hw_ui_combo_select(uintptr_t handle, int32_t index) {
    SendMessageW((HWND)handle, CB_SETCURSEL, (WPARAM)(INT_PTR)index, 0);
}
int32_t hw_ui_combo_index(uintptr_t handle) {
    return (int32_t)SendMessageW((HWND)handle, CB_GETCURSEL, 0, 0);
}
void hw_ui_list_reset(uintptr_t handle) { SendMessageW((HWND)handle, LB_RESETCONTENT, 0, 0); }
void hw_ui_list_add(uintptr_t handle, const uint16_t *text) {
    SendMessageW((HWND)handle, LB_ADDSTRING, 0, (LPARAM)text);
}
void hw_ui_list_select(uintptr_t handle, int32_t index) {
    SendMessageW((HWND)handle, LB_SETCURSEL, (WPARAM)(INT_PTR)index, 0);
}
int32_t hw_ui_list_index(uintptr_t handle) {
    return (int32_t)SendMessageW((HWND)handle, LB_GETCURSEL, 0, 0);
}
void hw_ui_slider_range(uintptr_t handle, int32_t minimum, int32_t maximum) {
    SendMessageW((HWND)handle, TBM_SETRANGEMIN, FALSE, minimum);
    SendMessageW((HWND)handle, TBM_SETRANGEMAX, TRUE, maximum);
}
void hw_ui_slider_position(uintptr_t handle, int32_t position) {
    SendMessageW((HWND)handle, TBM_SETPOS, TRUE, position);
}
int32_t hw_ui_slider_value(uintptr_t handle) {
    return (int32_t)SendMessageW((HWND)handle, TBM_GETPOS, 0, 0);
}
uintptr_t hw_ui_font(uintptr_t window, int32_t points, int32_t bold) {
    return (uintptr_t)CreateFontW(-MulDiv(points, hw_ui_dpi(window), 72), 0, 0, 0,
        bold ? FW_SEMIBOLD : FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
}
void hw_ui_set_font(uintptr_t handle, uintptr_t font) {
    SendMessageW((HWND)handle, WM_SETFONT, (WPARAM)font, TRUE);
}
void hw_ui_delete_font(uintptr_t font) { if (font) DeleteObject((HGDIOBJ)font); }
intptr_t hw_ui_control_colour(uintptr_t dc, intptr_t control, int32_t accent) {
    SetTextColor((HDC)dc, !IsWindowEnabled((HWND)control) ? RGB(145,145,145)
        : accent ? RGB(250,195,94) : RGB(235,235,235));
    SetBkColor((HDC)dc, RGB(29,29,31));
    return (intptr_t)hw_ui_background();
}
int32_t hw_ui_control_id(intptr_t handle) { return (int32_t)GetDlgCtrlID((HWND)handle); }
void hw_ui_show(uintptr_t window) { ShowWindow((HWND)window, SW_SHOWNORMAL); UpdateWindow((HWND)window); }
void hw_ui_destroy(uintptr_t window) { DestroyWindow((HWND)window); }
void hw_ui_timer(uintptr_t window) { SetTimer((HWND)window, 1, 100, NULL); }
void hw_ui_stop_timer(uintptr_t window) { KillTimer((HWND)window, 1); }
void hw_ui_post(uintptr_t window, uint32_t message) { PostMessageW((HWND)window, message, 0, 0); }
void hw_ui_quit(void) { PostQuitMessage(0); }
intptr_t hw_ui_default(uintptr_t window, uint32_t message, uintptr_t wp, intptr_t lp) {
    return (intptr_t)DefWindowProcW((HWND)window, message, (WPARAM)wp, (LPARAM)lp);
}
int32_t hw_ui_loop(uintptr_t window) {
    MSG msg;
    int status;
    while ((status = (int)GetMessageW(&msg, NULL, 0, 0)) > 0) {
        HWND root = GetAncestor(msg.hwnd, GA_ROOT);
        HWND dialog = root && (root == (HWND)window || GetWindow(root, GW_OWNER) == (HWND)window)
            ? root : (HWND)window;
        if (!IsDialogMessageW(dialog, &msg)) {
            TranslateMessage(&msg); DispatchMessageW(&msg);
        }
    }
    return status < 0 ? 1 : (int32_t)msg.wParam;
}

void hw_ui_exit(int32_t status) { ExitProcess((UINT)status); }

void hw_ui_smoke_note(const char *message) {
    HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!message || !output || output == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(output, message, (DWORD)strlen(message), &written, NULL);
    WriteFile(output, "\r\n", 2, &written, NULL);
}
