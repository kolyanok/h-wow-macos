/* Single-file distribution bootstrap. Extracts only its embedded application,
 * verifies every payload hash, then forwards the command line to the Swift UI.
 * It never opens a game process or requests elevated permissions. */
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <bcrypt.h>
#include <fdi.h>
#include <stdint.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define PATH_CAP 32768
#define PAYLOAD_RESOURCE 102

typedef struct PayloadEntry { const char *member; const wchar_t *relative; uint64_t size; const char *sha256; } PayloadEntry;
#include "payload_manifest.h"

typedef struct Stream { HANDLE file; size_t position; BOOL cabinet; } Stream;
static const unsigned char *cabinet_data;
static DWORD cabinet_size;
static wchar_t staging[PATH_CAP];
static BOOL extracted[HW_PAYLOAD_COUNT];
static BOOL unattended;

static BOOL append_path(wchar_t *out, const wchar_t *base, const wchar_t *tail) {
    size_t a = wcslen(base), b = wcslen(tail);
    if (!a || a + b + 2 >= PATH_CAP) return FALSE;
    memcpy(out, base, a * sizeof(wchar_t));
    out[a++] = L'\\';
    memcpy(out + a, tail, (b + 1) * sizeof(wchar_t));
    return TRUE;
}

static BOOL ordinary_directory(const wchar_t *path) {
    DWORD attrs = GetFileAttributesW(path);
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY)
        && !(attrs & FILE_ATTRIBUTE_REPARSE_POINT);
}

static BOOL ensure_directory(const wchar_t *path) {
    if (CreateDirectoryW(path, NULL)) return TRUE;
    return GetLastError() == ERROR_ALREADY_EXISTS && ordinary_directory(path);
}

static BOOL create_parents(wchar_t *path) {
    size_t begin = wcslen(staging) + 1;
    for (size_t i = begin; path[i]; ++i) {
        if (path[i] != L'\\') continue;
        path[i] = 0;
        BOOL ok = ensure_directory(path);
        path[i] = L'\\';
        if (!ok) return FALSE;
    }
    return TRUE;
}

static BOOL digest_file(const wchar_t *path, const PayloadEntry *entry) {
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (file == INVALID_HANDLE_VALUE) return FALSE;
    BY_HANDLE_FILE_INFORMATION info;
    BCRYPT_ALG_HANDLE algorithm = NULL;
    BCRYPT_HASH_HANDLE hash = NULL;
    UCHAR *object = NULL, digest[32], buffer[65536];
    DWORD object_size = 0, got = 0;
    uint64_t size = 0;
    BOOL ok = FALSE;
    if (!GetFileInformationByHandle(file, &info) || (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) goto done;
    size = ((uint64_t)info.nFileSizeHigh << 32) | info.nFileSizeLow;
    if (size != entry->size || BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, NULL, 0) < 0
        || BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH, (PUCHAR)&object_size, sizeof(object_size), &got, 0) < 0) goto done;
    object = (UCHAR *)malloc(object_size);
    if (!object || BCryptCreateHash(algorithm, &hash, object, object_size, NULL, 0, 0) < 0) goto done;
    for (;;) {
        if (!ReadFile(file, buffer, sizeof(buffer), &got, NULL)) goto done;
        if (!got) break;
        if (BCryptHashData(hash, buffer, got, 0) < 0) goto done;
    }
    if (BCryptFinishHash(hash, digest, sizeof(digest), 0) < 0) goto done;
    for (size_t i = 0; i < sizeof(digest); ++i) {
        static const char hex[] = "0123456789abcdef";
        if (entry->sha256[i * 2] != hex[digest[i] >> 4] || entry->sha256[i * 2 + 1] != hex[digest[i] & 15]) goto done;
    }
    ok = TRUE;
done:
    if (hash) BCryptDestroyHash(hash);
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    free(object);
    CloseHandle(file);
    return ok;
}

static BOOL expected_path(const wchar_t *relative, BOOL directory) {
    size_t length = wcslen(relative);
    for (size_t i = 0; i < HW_PAYLOAD_COUNT; ++i) {
        const wchar_t *expected = payload_entries[i].relative;
        if (!directory && !_wcsicmp(relative, expected)) return TRUE;
        if (directory && !_wcsnicmp(relative, expected, length) && expected[length] == L'\\') return TRUE;
    }
    return FALSE;
}

static BOOL verify_tree(const wchar_t *directory, const wchar_t *relative) {
    wchar_t *pattern = (wchar_t *)malloc(PATH_CAP * sizeof(wchar_t));
    wchar_t *path = (wchar_t *)malloc(PATH_CAP * sizeof(wchar_t));
    wchar_t *child = (wchar_t *)malloc(PATH_CAP * sizeof(wchar_t));
    if (!pattern || !path || !child) { free(pattern); free(path); free(child); return FALSE; }
    BOOL ok = append_path(pattern, directory, L"*");
    WIN32_FIND_DATAW found;
    HANDLE scan = ok ? FindFirstFileW(pattern, &found) : INVALID_HANDLE_VALUE;
    if (scan == INVALID_HANDLE_VALUE) ok = FALSE;
    else {
        do {
            if (!wcscmp(found.cFileName, L".") || !wcscmp(found.cFileName, L"..")) continue;
            if (*relative) ok = append_path(child, relative, found.cFileName);
            else { ok = wcslen(found.cFileName) < PATH_CAP; if (ok) wcscpy(child, found.cFileName); }
            BOOL is_directory = (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            if (!ok || (found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || !expected_path(child, is_directory)
                || !append_path(path, directory, found.cFileName)
                || (is_directory && !verify_tree(path, child))) { ok = FALSE; break; }
        } while (FindNextFileW(scan, &found));
        if (ok && GetLastError() != ERROR_NO_MORE_FILES) ok = FALSE;
        FindClose(scan);
    }
    free(pattern); free(path); free(child);
    return ok;
}

static BOOL verify_directory(const wchar_t *directory) {
    if (!ordinary_directory(directory)) return FALSE;
    wchar_t *path = (wchar_t *)malloc(PATH_CAP * sizeof(wchar_t));
    if (!path) return FALSE;
    BOOL ok = TRUE;
    for (size_t i = 0; i < HW_PAYLOAD_COUNT; ++i) {
        if (!append_path(path, directory, payload_entries[i].relative) || !digest_file(path, &payload_entries[i])) { ok = FALSE; break; }
    }
    free(path);
    return ok && verify_tree(directory, L"");
}

static BOOL remove_tree(const wchar_t *directory) {
    if (!ordinary_directory(directory)) return FALSE;
    wchar_t *pattern = (wchar_t *)malloc(PATH_CAP * sizeof(wchar_t));
    wchar_t *path = (wchar_t *)malloc(PATH_CAP * sizeof(wchar_t));
    if (!pattern || !path) { free(pattern); free(path); return FALSE; }
    BOOL ok = append_path(pattern, directory, L"*");
    WIN32_FIND_DATAW found;
    HANDLE scan = ok ? FindFirstFileW(pattern, &found) : INVALID_HANDLE_VALUE;
    if (scan != INVALID_HANDLE_VALUE) {
        do {
            if (!wcscmp(found.cFileName, L".") || !wcscmp(found.cFileName, L"..")) continue;
            if (!append_path(path, directory, found.cFileName) || (found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) { ok = FALSE; break; }
            if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { if (!remove_tree(path)) { ok = FALSE; break; } }
            else if (!DeleteFileW(path)) { ok = FALSE; break; }
        } while (FindNextFileW(scan, &found));
        FindClose(scan);
    }
    free(pattern); free(path);
    return ok && RemoveDirectoryW(directory);
}

static FNALLOC(cab_alloc) { return malloc(cb); }
static FNFREE(cab_free) { free(pv); }
static FNOPEN(cab_open) {
    (void)oflag; (void)pmode;
    if (strcmp(pszFile, "payload.cab")) return -1;
    Stream *s = (Stream *)calloc(1, sizeof(*s));
    if (!s) return -1;
    s->cabinet = TRUE; s->file = INVALID_HANDLE_VALUE;
    return (INT_PTR)s;
}
static FNREAD(cab_read) {
    Stream *s = (Stream *)hf;
    if (!s || !s->cabinet) return (UINT)-1;
    size_t remain = cabinet_size - s->position;
    UINT count = cb < remain ? cb : (UINT)remain;
    memcpy(pv, cabinet_data + s->position, count);
    s->position += count;
    return count;
}
static FNWRITE(cab_write) {
    Stream *s = (Stream *)hf; DWORD written = 0;
    if (!s || s->cabinet || !WriteFile(s->file, pv, cb, &written, NULL)) return (UINT)-1;
    return written;
}
static FNCLOSE(cab_close) {
    Stream *s = (Stream *)hf;
    if (!s) return -1;
    BOOL ok = s->cabinet || CloseHandle(s->file);
    free(s);
    return ok ? 0 : -1;
}
static FNSEEK(cab_seek) {
    Stream *s = (Stream *)hf;
    if (!s || !s->cabinet) return -1;
    int64_t base = seektype == SEEK_SET ? 0 : seektype == SEEK_CUR ? (int64_t)s->position : seektype == SEEK_END ? (int64_t)cabinet_size : -1;
    int64_t result = base + dist;
    if (base < 0 || result < 0 || result > cabinet_size || result > LONG_MAX) return -1;
    s->position = (size_t)result;
    return (long)result;
}
static FNFDINOTIFY(cab_notify) {
    if (fdint == fdintCOPY_FILE) {
        size_t index = HW_PAYLOAD_COUNT;
        for (size_t i = 0; i < HW_PAYLOAD_COUNT; ++i) if (!strcmp(pfdin->psz1, payload_entries[i].member)) { index = i; break; }
        if (index == HW_PAYLOAD_COUNT || extracted[index] || pfdin->cb < 0 || (uint64_t)pfdin->cb != payload_entries[index].size) return -1;
        wchar_t *path = (wchar_t *)malloc(PATH_CAP * sizeof(wchar_t));
        if (!path) return -1;
        if (!append_path(path, staging, payload_entries[index].relative) || !create_parents(path)) { free(path); return -1; }
        HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        free(path);
        if (file == INVALID_HANDLE_VALUE) return -1;
        Stream *s = (Stream *)calloc(1, sizeof(*s));
        if (!s) { CloseHandle(file); return -1; }
        s->file = file;
        extracted[index] = TRUE;
        return (INT_PTR)s;
    }
    if (fdint == fdintCLOSE_FILE_INFO) return cab_close(pfdin->hf) == 0 ? TRUE : -1;
    if (fdint == fdintNEXT_CABINET || fdint == fdintPARTIAL_FILE) return -1;
    return 0;
}

static BOOL verify_cabinet(void) {
    BCRYPT_ALG_HANDLE algorithm = NULL;
    BCRYPT_HASH_HANDLE hash = NULL;
    UCHAR *object = NULL, digest[32]; DWORD object_size = 0, got = 0;
    BOOL ok = FALSE;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, NULL, 0) < 0
        || BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH, (PUCHAR)&object_size, sizeof(object_size), &got, 0) < 0) goto done;
    object = (UCHAR *)malloc(object_size);
    if (!object || BCryptCreateHash(algorithm, &hash, object, object_size, NULL, 0, 0) < 0
        || BCryptHashData(hash, (PUCHAR)cabinet_data, cabinet_size, 0) < 0
        || BCryptFinishHash(hash, digest, sizeof(digest), 0) < 0) goto done;
    for (size_t i = 0; i < sizeof(digest); ++i) {
        static const wchar_t hex[] = L"0123456789abcdef";
        if (HW_PAYLOAD_HASH[i * 2] != hex[digest[i] >> 4] || HW_PAYLOAD_HASH[i * 2 + 1] != hex[digest[i] & 15]) goto done;
    }
    ok = TRUE;
done:
    if (hash) BCryptDestroyHash(hash);
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    free(object);
    return ok;
}

static void clean_abandoned_staging(const wchar_t *runtime) {
    wchar_t *pattern = (wchar_t *)malloc(PATH_CAP * sizeof(wchar_t));
    wchar_t *path = (wchar_t *)malloc(PATH_CAP * sizeof(wchar_t));
    if (!pattern || !path) { free(pattern); free(path); return; }
    wchar_t suffix[128];
    swprintf(suffix, 128, L"%ls.partial.*", HW_PAYLOAD_HASH);
    WIN32_FIND_DATAW found;
    HANDLE scan = append_path(pattern, runtime, suffix) ? FindFirstFileW(pattern, &found) : INVALID_HANDLE_VALUE;
    if (scan != INVALID_HANDLE_VALUE) {
        do {
            if ((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
                && append_path(path, runtime, found.cFileName)) (void)remove_tree(path);
        } while (FindNextFileW(scan, &found));
        FindClose(scan);
    }
    free(pattern); free(path);
}

static BOOL unpack(const wchar_t *directory) {
    HRSRC resource = FindResourceW(NULL, MAKEINTRESOURCEW(PAYLOAD_RESOURCE), RT_RCDATA);
    if (!resource || (cabinet_size = SizeofResource(NULL, resource)) != HW_PAYLOAD_BYTES) return FALSE;
    HGLOBAL loaded = LoadResource(NULL, resource);
    cabinet_data = (const unsigned char *)LockResource(loaded);
    if (!cabinet_data || !verify_cabinet() || wcslen(directory) >= PATH_CAP) return FALSE;
    wcscpy(staging, directory);
    memset(extracted, 0, sizeof(extracted));
    ERF error = {0};
    HFDI fdi = FDICreate(cab_alloc, cab_free, cab_open, cab_read, cab_write, cab_close, cab_seek, cpuUNKNOWN, &error);
    if (!fdi) return FALSE;
    BOOL ok = FDICopy(fdi, "payload.cab", "", 0, cab_notify, NULL, NULL);
    FDIDestroy(fdi);
    for (size_t i = 0; i < HW_PAYLOAD_COUNT; ++i) if (!extracted[i]) ok = FALSE;
    return ok && verify_directory(directory);
}

static int fail(const wchar_t *message) {
    OutputDebugStringW(message);
    HANDLE error = GetStdHandle(STD_ERROR_HANDLE);
    if (error && error != INVALID_HANDLE_VALUE) {
        char text[2048]; DWORD written = 0;
        int count = WideCharToMultiByte(CP_UTF8, 0, message, -1, text, sizeof(text) - 2, NULL, NULL);
        if (count > 0) { text[count - 1] = '\n'; (void)WriteFile(error, text, (DWORD)count, &written, NULL); }
    }
    if (!unattended) MessageBoxW(NULL, message, L"H-WoW Windows", MB_OK | MB_ICONERROR);
    return 1;
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, PWSTR arguments, int show) {
    (void)instance; (void)previous; (void)show;
    int argument_count = 0;
    wchar_t **argument_values = CommandLineToArgvW(GetCommandLineW(), &argument_count);
    BOOL verify_only = argument_values && argument_count == 2
        && !wcscmp(argument_values[1], L"--bootstrap-verify");
    unattended = wcsstr(arguments, L"--smoke-") != NULL || verify_only;
    if (argument_values) LocalFree(argument_values);
    wchar_t *local = NULL;
    wchar_t *base = (wchar_t *)calloc(PATH_CAP, sizeof(wchar_t));
    wchar_t *runtime = (wchar_t *)calloc(PATH_CAP, sizeof(wchar_t));
    wchar_t *cache = (wchar_t *)calloc(PATH_CAP, sizeof(wchar_t));
    wchar_t *part = (wchar_t *)calloc(PATH_CAP, sizeof(wchar_t));
    wchar_t *executable = (wchar_t *)calloc(PATH_CAP, sizeof(wchar_t));
    if (!base || !runtime || !cache || !part || !executable) return fail(L"Not enough memory to start H-WoW.");
    if (FAILED(SHGetKnownFolderPath(&FOLDERID_LocalAppData, KF_FLAG_CREATE, NULL, &local))) return fail(L"Could not locate Local AppData.");
    BOOL paths = append_path(base, local, L"H-WoW") && ensure_directory(base)
        && append_path(runtime, base, L"runtime") && ensure_directory(runtime)
        && append_path(cache, runtime, HW_PAYLOAD_HASH);
    CoTaskMemFree(local);
    if (!paths) return fail(L"Could not create the H-WoW runtime cache in Local AppData.");
    wchar_t mutex_name[128];
    swprintf(mutex_name, 128, L"Local\\HWoW.Runtime.%ls", HW_PAYLOAD_HASH);
    HANDLE mutex = CreateMutexW(NULL, FALSE, mutex_name);
    if (!mutex) return fail(L"Could not lock the H-WoW runtime cache.");
    DWORD wait = WaitForSingleObject(mutex, 120000);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) { CloseHandle(mutex); return fail(L"Another H-WoW runtime extraction did not finish. Try again."); }
    clean_abandoned_staging(runtime);
    BOOL ready = verify_directory(cache);
    if (!ready) {
        wchar_t suffix[128];
        swprintf(suffix, 128, L"%ls.partial.%lu.%llu", HW_PAYLOAD_HASH, (unsigned long)GetCurrentProcessId(), (unsigned long long)GetTickCount64());
        if (append_path(part, runtime, suffix) && CreateDirectoryW(part, NULL) && unpack(part)) {
            DWORD attrs = GetFileAttributesW(cache);
            BOOL empty = attrs == INVALID_FILE_ATTRIBUTES || remove_tree(cache);
            ready = empty && MoveFileExW(part, cache, MOVEFILE_WRITE_THROUGH) && verify_directory(cache);
        }
        if (!ready && ordinary_directory(part)) (void)remove_tree(part);
    }
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    if (!ready || !append_path(executable, cache, L"HWoW.exe")) return fail(L"Could not extract or verify the embedded H-WoW runtime. Check free disk space and cache permissions.");
    if (verify_only) {
        free(base); free(runtime); free(cache); free(part); free(executable);
        return 0;
    }
    size_t command_size = wcslen(executable) + wcslen(arguments) + 4;
    if (command_size >= 32767) return fail(L"The command line is too long.");
    wchar_t *command = (wchar_t *)malloc(command_size * sizeof(wchar_t));
    if (!command) return fail(L"Not enough memory to launch H-WoW.");
    swprintf(command, command_size, L"\"%ls\" %ls", executable, arguments);
    STARTUPINFOW start = {0}; PROCESS_INFORMATION process = {0};
    start.cb = sizeof(start);
    BOOL inherit = GetStdHandle(STD_OUTPUT_HANDLE) != NULL && GetStdHandle(STD_OUTPUT_HANDLE) != INVALID_HANDLE_VALUE;
    if (inherit) { start.dwFlags = STARTF_USESTDHANDLES; start.hStdInput = GetStdHandle(STD_INPUT_HANDLE); start.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE); start.hStdError = GetStdHandle(STD_ERROR_HANDLE); }
    BOOL launched = CreateProcessW(executable, command, NULL, NULL, inherit, 0, NULL, cache, &start, &process);
    free(command); free(base); free(runtime); free(cache); free(part); free(executable);
    if (!launched) return fail(L"The extracted H-WoW application could not start.");
    CloseHandle(process.hThread);
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD result = 1;
    GetExitCodeProcess(process.hProcess, &result);
    CloseHandle(process.hProcess);
    return (int)result;
}
