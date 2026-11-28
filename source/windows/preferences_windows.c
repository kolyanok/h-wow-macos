#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wchar.h>
#include "WindowsBridge.h"

static const WCHAR preference_key[] = L"Software\\HWoWLocal";
static const WCHAR preference_name[] = L"AppLanguage";

int32_t hw_preferences_language(void) {
    HKEY key = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, preference_key, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
        return 0;
    WCHAR value[8] = {0};
    DWORD bytes = sizeof(value), type = 0;
    LSTATUS result = RegQueryValueExW(key, preference_name, NULL, &type, (BYTE *)value, &bytes);
    RegCloseKey(key);
    if (result != ERROR_SUCCESS || type != REG_SZ || bytes < sizeof(WCHAR)
        || bytes > sizeof(value) || bytes % sizeof(WCHAR) != 0)
        return 0;
    value[(sizeof(value) / sizeof(value[0])) - 1] = L'\0';
    if (wcscmp(value, L"en") == 0) return 1;
    if (wcscmp(value, L"ru") == 0) return 2;
    return 0;
}

int32_t hw_preferences_system_russian(void) {
    return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_RUSSIAN;
}

void hw_preferences_set_language(int32_t language) {
    const WCHAR *value = language == 1 ? L"en" : language == 2 ? L"ru" : NULL;
    if (!value) return;
    HKEY key = NULL;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, preference_key, 0, NULL, 0, KEY_SET_VALUE,
                       NULL, &key, NULL) != ERROR_SUCCESS)
        return;
    RegSetValueExW(key, preference_name, 0, REG_SZ, (const BYTE *)value,
                   (DWORD)((wcslen(value) + 1) * sizeof(WCHAR)));
    RegCloseKey(key);
}
