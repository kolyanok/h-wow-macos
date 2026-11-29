#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <tlhelp32.h>
#include <bcrypt.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <string.h>
#include <wchar.h>

#include "../engine.h"
#include "WindowsBridge.h"
#include "client_profile_windows.h"

_Static_assert(sizeof(void *) == 8, "The Windows engine requires a 64-bit build");

typedef struct {
    uintptr_t player, movement;
    uintptr_t world_context, object_manager, handle_slot, descriptor;
    uint64_t object_handle;
    uint32_t handle_flags;
    uint64_t guid[2];
    uint32_t map, flags, path_flags;
    uint64_t transport[2];
    float xyz[3], run, flight;
} HWSnapshot;

#ifdef HW_WINDOWS_ENGINE_TEST
typedef struct HWTestMemory {
    HWSnapshot snapshot;
    bool alive;
    uint32_t identity, map_after_write;
    unsigned reads, writes, fail_read, fail_write;
    bool raw_mode;
    struct { uintptr_t address; size_t size; unsigned char *bytes; } regions[32];
    size_t region_count;
    void (*before_read)(struct HWTestMemory *, uintptr_t address, size_t size);
    void (*before_snapshot)(struct HWTestMemory *);
} HWTestMemory;
#endif

struct HWEngine {
    HANDLE process, image_file;
    DWORD pid;
    FILETIME created;
    BY_HANDLE_FILE_INFORMATION file_identity;
    wchar_t path[32768];
    uintptr_t image_base;
    const HWWindowsClientProfile *profile;
    HWSnapshot bound;
    bool attached, ready, english, position_read, recovering_scope;
    bool speed_active, speed_restore, fly_active, fly_restore, fly_withdrawn;
    bool speed_uncertain;
    bool fly_original;
    float multiplier, original_run, original_flight, written_run, written_flight;
    float previous_run, previous_flight;
    uint64_t generation;
    atomic_bool cancelled;
    char message[1024];
    char failure[64];
#ifdef HW_WINDOWS_ENGINE_TEST
    HWTestMemory *test;
    uint32_t test_identity;
#endif
};

static void message(HWEngine *e, const char *ru, const char *en, ...) {
    if (!e) return;
    va_list arguments;
    va_start(arguments, en);
    vsnprintf(e->message, sizeof(e->message), e->english ? en : ru, arguments);
    va_end(arguments);
}

static bool cancelled(const HWEngine *e) {
    return e && atomic_load_explicit(&e->cancelled, memory_order_relaxed);
}

static bool add_address(uintptr_t base, uint32_t offset, uintptr_t *out) {
    if (base < UINT64_C(0x10000) || base >= UINT64_C(0x0000800000000000)
        || base > UINTPTR_MAX - offset) return false;
    *out = base + offset;
    return *out < UINT64_C(0x0000800000000000);
}

static bool valid_xyz(const float xyz[3]) {
    return isfinite(xyz[0]) && isfinite(xyz[1]) && isfinite(xyz[2])
        && fabsf(xyz[0]) <= 17000.0f && fabsf(xyz[1]) <= 17000.0f
        && fabsf(xyz[2]) <= 17000.0f;
}

static bool valid_speed(float value) {
    return isfinite(value) && value >= 0.01f && value <= 10000.0f;
}

static bool same_float(float a, float b) {
    return !memcmp(&a, &b, sizeof(a));
}

static bool same_player(const HWSnapshot *a, const HWSnapshot *b) {
    return a->player == b->player && a->movement == b->movement
        && a->guid[0] == b->guid[0] && a->guid[1] == b->guid[1]
        && a->world_context == b->world_context && a->object_manager == b->object_manager
        && a->handle_slot == b->handle_slot && a->descriptor == b->descriptor
        && a->object_handle == b->object_handle && a->handle_flags == b->handle_flags;
}

/* World/container metadata may change while the same movement allocation is
 * retained. Only a fresh resolver snapshot may prove this physical owner. */
static bool same_movement_owner(const HWSnapshot *a, const HWSnapshot *b) {
    return a->player == b->player && a->movement == b->movement
        && a->guid[0] == b->guid[0] && a->guid[1] == b->guid[1]
        && a->object_handle == b->object_handle && a->handle_flags == b->handle_flags
        && a->descriptor == b->descriptor;
}

/* Container storage can move without replacing the player or changing worlds.
 * Preserve effects only when the physical allocation generation and actual
 * world/map/transport scope remain identical. */
static bool same_effect_scope(const HWSnapshot *a, const HWSnapshot *b) {
    return same_movement_owner(a, b) && a->world_context == b->world_context
        && a->map == b->map && !memcmp(a->transport, b->transport, sizeof(a->transport));
}

static bool process_alive(const HWEngine *e) {
#ifdef HW_WINDOWS_ENGINE_TEST
    if (e && e->test) return e->test->alive;
#endif
    return e && e->process && WaitForSingleObject(e->process, 0) == WAIT_TIMEOUT;
}

/* Hold the hashed file open without FILE_SHARE_WRITE. A path replacement is
 * checked by file identity before every mutation; PID reuse is checked by the
 * process creation time. No privilege escalation or protection change is used. */
static bool process_identity(const HWEngine *e) {
    if (!e || !e->attached || !process_alive(e)) return false;
#ifdef HW_WINDOWS_ENGINE_TEST
    if (e->test) return e->test->identity == e->test_identity;
#endif
    FILETIME creation, exit_time, kernel, user;
    if (!GetProcessTimes(e->process, &creation, &exit_time, &kernel, &user)
        || memcmp(&creation, &e->created, sizeof(creation))) return false;
    wchar_t path[32768];
    DWORD length = (DWORD)(sizeof(path) / sizeof(path[0]));
    if (!QueryFullProcessImageNameW(e->process, 0, path, &length)
        || _wcsicmp(path, e->path)) return false;
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return false;
    BY_HANDLE_FILE_INFORMATION identity;
    bool ok = GetFileInformationByHandle(file, &identity)
        && identity.dwVolumeSerialNumber == e->file_identity.dwVolumeSerialNumber
        && identity.nFileIndexHigh == e->file_identity.nFileIndexHigh
        && identity.nFileIndexLow == e->file_identity.nFileIndexLow
        && identity.nFileSizeHigh == e->file_identity.nFileSizeHigh
        && identity.nFileSizeLow == e->file_identity.nFileSizeLow
        && !memcmp(&identity.ftLastWriteTime, &e->file_identity.ftLastWriteTime,
                   sizeof(identity.ftLastWriteTime));
    CloseHandle(file);
    return ok;
}

static bool region_access(const HWEngine *e, uintptr_t address, size_t size, bool write) {
    if (!size || address < UINT64_C(0x10000) || address > UINTPTR_MAX - size
        || address + size > UINT64_C(0x0000800000000000)) return false;
#ifdef HW_WINDOWS_ENGINE_TEST
    if (e->test) {
        if (!e->test->raw_mode) return address >= e->test->snapshot.movement
            && address + size <= e->test->snapshot.movement + 4096;
        for (size_t i = 0; i < e->test->region_count; ++i) {
            uintptr_t base = e->test->regions[i].address;
            if (address >= base && address - base <= e->test->regions[i].size
                && size <= e->test->regions[i].size - (address - base)) return true;
        }
        return false;
    }
#endif
    uintptr_t cursor = address, end = address + size;
    while (cursor < end) {
        MEMORY_BASIC_INFORMATION region;
        if (VirtualQueryEx(e->process, (LPCVOID)cursor, &region, sizeof(region))
            != sizeof(region) || region.State != MEM_COMMIT
            || (region.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
        DWORD protection = region.Protect & 0xff;
        bool readable = protection == PAGE_READONLY || protection == PAGE_READWRITE
            || protection == PAGE_WRITECOPY || protection == PAGE_EXECUTE_READ
            || protection == PAGE_EXECUTE_READWRITE || protection == PAGE_EXECUTE_WRITECOPY;
        bool writable = protection == PAGE_READWRITE || protection == PAGE_WRITECOPY
            || protection == PAGE_EXECUTE_READWRITE || protection == PAGE_EXECUTE_WRITECOPY;
        if (!readable || (write && !writable)) return false;
        uintptr_t start = (uintptr_t)region.BaseAddress;
        if (!region.RegionSize || start > UINTPTR_MAX - region.RegionSize
            || start + region.RegionSize <= cursor) return false;
        cursor = start + region.RegionSize;
    }
    return true;
}

#ifdef HW_WINDOWS_ENGINE_TEST
static void *test_field(const HWEngine *e, uintptr_t address, size_t size) {
    HWSnapshot *s = &e->test->snapshot;
    uintptr_t base = s->movement;
    const HWWindowsClientProfile *p = e->profile;
    if (address == base + p->run_speed_offset && size == sizeof(float)) return &s->run;
    if (address == base + p->flight_speed_offset && size == sizeof(float)) return &s->flight;
    if (address == base + p->flags_offset && size == sizeof(uint32_t)) return &s->flags;
    if (address >= base + p->flags_offset && address < base + p->flags_offset + sizeof(uint32_t) && size == 1)
        return (unsigned char *)&s->flags + (address - base - p->flags_offset);
    if (address == base + p->position_offset && size == sizeof(s->xyz)) return s->xyz;
    return NULL;
}
#endif

static bool read_exact(const HWEngine *e, uintptr_t address, size_t size, void *out) {
    if (!e || !out || !region_access(e, address, size, false)) return false;
#ifdef HW_WINDOWS_ENGINE_TEST
    if (e->test) {
        unsigned read = ++e->test->reads;
        if (read == e->test->fail_read) return false;
        if (e->test->before_read) e->test->before_read(e->test, address, size);
        if (e->test->raw_mode) {
            for (size_t i = 0; i < e->test->region_count; ++i) {
                uintptr_t base = e->test->regions[i].address;
                if (address >= base && address - base <= e->test->regions[i].size
                    && size <= e->test->regions[i].size - (address - base)) {
                    memcpy(out, e->test->regions[i].bytes + (address - base), size); return true;
                }
            }
            return false;
        }
        void *field = test_field(e, address, size);
        if (!field) return false;
        memcpy(out, field, size);
        return true;
    }
#endif
    SIZE_T got = 0;
    return ReadProcessMemory(e->process, (LPCVOID)address, out, size, &got) && got == size;
}

static bool write_exact(HWEngine *e, uintptr_t address, size_t size,
                        const void *bytes, bool restoration) {
    if (!process_identity(e) || (!restoration && cancelled(e))
        || !region_access(e, address, size, true)) return false;
#ifdef HW_WINDOWS_ENGINE_TEST
    if (e->test) {
        unsigned write = ++e->test->writes;
        if (write == e->test->fail_write) return false;
        if (e->test->raw_mode) {
            for (size_t i = 0; i < e->test->region_count; ++i) {
                uintptr_t base = e->test->regions[i].address;
                if (address >= base && address - base <= e->test->regions[i].size
                    && size <= e->test->regions[i].size - (address - base)) {
                    memcpy(e->test->regions[i].bytes + (address - base), bytes, size); return true;
                }
            }
            return false;
        }
        void *field = test_field(e, address, size);
        if (!field) return false;
        memcpy(field, bytes, size);
        if (e->test->map_after_write) e->test->snapshot.map = e->test->map_after_write;
        return true;
    }
#endif
    SIZE_T wrote = 0;
    return WriteProcessMemory(e->process, (LPVOID)address, bytes, size, &wrote) && wrote == size;
}

static bool read_relative(const HWEngine *e, uintptr_t base, uint32_t offset,
                          size_t size, void *out) {
    uintptr_t address;
    return add_address(base, offset, &address) && read_exact(e, address, size, out);
}

static bool read_offset64(const HWEngine *e, uintptr_t base, uint64_t offset,
                          size_t size, void *out) {
    if (base < UINT64_C(0x10000) || base >= UINT64_C(0x0000800000000000)
        || offset >= UINT64_C(0x0000800000000000) - base) return false;
    return read_exact(e, base + (uintptr_t)offset, size, out);
}

static uint64_t rotate_right64(uint64_t value, unsigned count) {
    return (value >> count) | (value << (64 - count));
}

/* Exact 68974 cache transform, independently checked against its inverse.
 * The key is read from the current loader allocation, never stored in a profile. */
static uint64_t midnight_decode_player(uint64_t encoded, uint64_t key) {
    uint64_t value = rotate_right64(encoded, 33) ^ key ^ UINT64_C(0x76c8b68426970c62);
    value = rotate_right64((rotate_right64(value, 47) + UINT64_C(0x3a17b53ceb6ad0f8))
                          ^ UINT64_C(0x82581d5f537787c6), 41);
    return (value + UINT64_C(0xb42ff17193f2dcdc)) ^ UINT64_C(0xac);
}

static bool midnight_cached_player(const HWEngine *e, uintptr_t *player) {
    const HWWindowsClientProfile *p = e->profile;
    uint64_t encoded, key, encoded_after, key_after;
    uintptr_t block, block_after;
    if (!read_relative(e, e->image_base, p->encoded_player_rva, 8, &encoded)
        || !read_relative(e, e->image_base, p->key_pointer_rva, 8, &block)
        || !read_relative(e, block, 6, 8, &key)
        || !read_relative(e, e->image_base, p->encoded_player_rva, 8, &encoded_after)
        || !read_relative(e, e->image_base, p->key_pointer_rva, 8, &block_after)
        || block_after != block || encoded_after != encoded
        || !read_relative(e, block_after, 6, 8, &key_after) || key_after != key) return false;
    uint64_t decoded = midnight_decode_player(encoded, key);
    if (decoded && (decoded < UINT64_C(0x10000) || decoded >= UINT64_C(0x0000800000000000))) return false;
    *player = (uintptr_t)decoded;
    return true;
}

/* The world-context GUID selects the Player table. Its handle is resolved only
 * after checking the current pool-slot generation. This is a bounded external
 * read of data; it never invokes target code or changes page protection. */
static bool midnight_root(const HWEngine *e, HWSnapshot *s) {
    const HWWindowsClientProfile *p = e->profile;
    uint64_t capacity, entries, handle = 0;
    if (!read_relative(e, e->image_base, p->world_context_rva, 8, &s->world_context)
        || !read_relative(e, s->world_context, 0x10, 16, s->guid)
        || (s->guid[1] >> 58) != 2 || !s->guid[0]
        || !read_relative(e, s->world_context, p->map_rva_or_offset, 4, &s->map)
        || s->map > 100000
        || !read_relative(e, e->image_base, p->object_manager_rva, 8, &s->object_manager)
        || !read_relative(e, s->object_manager, 0x60, 8, &capacity)
        || !read_relative(e, s->object_manager, 0x68, 8, &entries)
        || !capacity || capacity > UINT64_C(1048576) || (capacity & (capacity - 1))) return false;
    unsigned char chunk[4096];
    bool found = false;
    for (uint64_t first = 0; first < capacity && !found; first += sizeof(chunk) / 32) {
        uint64_t count = capacity - first;
        if (count > sizeof(chunk) / 32) count = sizeof(chunk) / 32;
        if (!process_identity(e) || !read_offset64(e, (uintptr_t)entries, first * 32, (size_t)count * 32, chunk)) return false;
        for (uint64_t i = 0; i < count; ++i) if (!memcmp(chunk + i * 32, s->guid, 16)) {
            memcpy(&handle, chunk + i * 32 + 0x10, 8); found = true; break;
        }
    }
    if (!found || !handle || handle == UINT64_MAX) return false;
    uintptr_t pool, slots, layout;
    uint32_t index = (uint32_t)handle;
    unsigned tag = (unsigned)(handle >> 56);
    if (index > UINT32_C(0x1000000)
        || !read_offset64(e, e->image_base, UINT64_C(0x411ec60) + tag * 8, 8, &pool)
        || !read_relative(e, pool, 8, 8, &slots)
        || slots < UINT64_C(0x10000) || slots >= UINT64_C(0x0000800000000000) - (uint64_t)index * 16) return false;
    s->handle_slot = slots + (uintptr_t)index * 16;
    s->object_handle = handle;
    if (!read_exact(e, s->handle_slot, 4, &s->handle_flags)
        || !(s->handle_flags & UINT32_C(0x80000000))
        || (s->handle_flags & UINT32_C(0x3fffffff)) != ((handle >> 32) & UINT64_C(0xffffff))
        || !read_relative(e, s->handle_slot, 8, 8, &s->descriptor)
        || !read_relative(e, s->descriptor, 8, 8, &layout)) return false;
    int32_t offset;
    if (!read_relative(e, layout, 0x38, 4, &offset)) return false;
    if (offset >= 0) {
        if (offset > 0x10000 || !read_relative(e, s->descriptor, (uint32_t)offset, 8, &s->player)) return false;
    } else {
        uintptr_t rows, row_pointer;
        uint32_t row, column = (uint32_t)offset & UINT32_C(0x7fffffff);
        if (offset == -1 || column > 0x10000
            || !read_relative(e, layout, 0x450, 8, &rows)
            || !read_relative(e, s->descriptor, 0x10, 4, &row) || row > 1048576
            || !read_offset64(e, rows, (uint64_t)row * 48 + 0x18, 8, &row_pointer)
            || !read_offset64(e, row_pointer, (uint64_t)column * 16, 8, &s->player)) return false;
    }
    uintptr_t cached, context_after, manager_after, descriptor_after;
    uint64_t guid_after[2], entries_after, capacity_after;
    uint32_t flags_after, map_after;
    if (!read_relative(e, s->player, p->guid_offset, 16, guid_after) || memcmp(guid_after, s->guid, 16)
        || !midnight_cached_player(e, &cached) || (cached && cached != s->player)
        || !read_relative(e, e->image_base, p->world_context_rva, 8, &context_after) || context_after != s->world_context
        || !read_relative(e, e->image_base, p->object_manager_rva, 8, &manager_after) || manager_after != s->object_manager
        || !read_relative(e, s->world_context, 0x10, 16, guid_after) || memcmp(guid_after, s->guid, 16)
        || !read_relative(e, s->world_context, p->map_rva_or_offset, 4, &map_after) || map_after != s->map
        || !read_relative(e, s->object_manager, 0x60, 8, &capacity_after) || capacity_after != capacity
        || !read_relative(e, s->object_manager, 0x68, 8, &entries_after) || entries_after != entries
        || !read_exact(e, s->handle_slot, 4, &flags_after) || flags_after != s->handle_flags
        || !read_relative(e, s->handle_slot, 8, 8, &descriptor_after) || descriptor_after != s->descriptor
        || !process_identity(e)) return false;
    return true;
}

/* Forever 70888 root. The world context carries the active player's GUID and the map; the .data
 * vector holds 16-byte {tag, Object*} records for the client's player objects. The record whose
 * object carries that GUID is the player. Every read is fresh; the confirmation pass in snapshot()
 * proves that the same world, GUID, player and movement are still there. External read of data
 * only: no target code is invoked and no protection is changed. A failure records its stage. */
static bool fail_stage(HWEngine *e, const char *stage) {
    if (e) snprintf(e->failure, sizeof(e->failure), "%s", stage);
    return false;
}

static bool forever_root(HWEngine *e, HWSnapshot *s) {
    const HWWindowsClientProfile *p = e->profile;
    uintptr_t world = 0, begin = 0, end = 0;
    if (!read_relative(e, e->image_base, p->world_context_rva, 8, &world)) return fail_stage(e, "world-slot");
    if (!read_relative(e, e->image_base, p->player_root_rva, 8, &begin)) return fail_stage(e, "begin-slot");
    if (p->player_root_end_rva && !read_relative(e, e->image_base, p->player_root_end_rva, 8, &end)) end = 0;
    if (world < UINT64_C(0x10000) || world >= UINT64_C(0x0000800000000000)) return fail_stage(e, "world-range");
    if (!read_relative(e, world, p->guid_offset, sizeof(s->guid), s->guid)) return fail_stage(e, "world-guid-read");
    if (!s->guid[0] && !s->guid[1]) return fail_stage(e, "world-guid-zero");
    if ((s->guid[1] >> 58) != 2) return fail_stage(e, "world-guid-type");
    if (!read_relative(e, world, p->map_rva_or_offset, sizeof(s->map), &s->map)) return fail_stage(e, "map-read");
    if (s->map > 100000) return fail_stage(e, "map-range");
    if (begin < UINT64_C(0x10000) || begin >= UINT64_C(0x0000800000000000)) return fail_stage(e, "begin-range");
    if (p->element_size < 8 || p->element_size > 0x1000 || p->element_object_offset >= p->element_size
        || p->element_object_offset > p->element_size - 8 || !p->scan_records || p->scan_records > 1024) return fail_stage(e, "element-layout");
    /* The pool changes as players come into and leave view and its second slot is an allocation
     * cursor, not an end: scan a fixed window of records (widened by a plausible bound) in one
     * call and take the record whose object carries the world's GUID. Free or foreign records,
     * whose object word is a pool pointer or zero, simply skip. */
    uint64_t bytes = (uint64_t)p->scan_records * p->element_size;
    if (p->player_root_end_rva && end > begin && end - begin <= 1024u * p->element_size
        && !((end - begin) % p->element_size) && end - begin > bytes) bytes = end - begin;
    unsigned char buffer[64 * 1024];
    if (bytes > sizeof buffer) bytes = sizeof buffer;
    if (!read_exact(e, begin, (size_t)bytes, buffer)) return fail_stage(e, "pool-read");
    s->world_context = world;
    for (uint64_t offset = 0; offset < bytes; offset += p->element_size) {
        uintptr_t object = 0;
        uint64_t guid[2] = {0};
        memcpy(&object, buffer + offset + p->element_object_offset, sizeof(object));
        if (object < UINT64_C(0x10000) || object >= UINT64_C(0x0000800000000000)) continue;
        if (!read_relative(e, object, p->guid_offset, sizeof(guid), guid) || memcmp(guid, s->guid, sizeof(guid))) continue;
        s->player = object;
        return true;
    }
    return fail_stage(e, "player-record-missing");
}

/* Text dump of the current root pointers, for the live diagnostic tool only. */
void hw_engine_debug_text(HWEngine *e, char *out, size_t capacity) {
    if (!out || !capacity) return;
    out[0] = 0;
    if (!e || !e->attached || !e->profile || e->profile->root_kind != HW_WINDOWS_ROOT_FOREVER_70888) return;
    const HWWindowsClientProfile *p = e->profile;
    uintptr_t world = 0, begin = 0, end = 0;
    uint64_t guid[2] = {0};
    uint32_t map = 0;
    size_t n = 0;
    read_relative(e, e->image_base, p->world_context_rva, 8, &world);
    read_relative(e, e->image_base, p->player_root_rva, 8, &begin);
    read_relative(e, e->image_base, p->player_root_end_rva, 8, &end);
    if (world >= UINT64_C(0x10000) && world < UINT64_C(0x0000800000000000)) {
        read_relative(e, world, p->guid_offset, sizeof(guid), guid);
        read_relative(e, world, p->map_rva_or_offset, sizeof(map), &map);
    }
    n += (size_t)snprintf(out + n, capacity - n, "world=0x%llx guid=%016llx%016llx map=%u begin=0x%llx end=0x%llx\n",
                          (unsigned long long)world, (unsigned long long)guid[1], (unsigned long long)guid[0], map,
                          (unsigned long long)begin, (unsigned long long)end);
    if (begin >= UINT64_C(0x10000) && begin < UINT64_C(0x0000800000000000)) {
        unsigned char buffer[64 * 1024];
        uint64_t bytes = (uint64_t)p->scan_records * p->element_size;
        if (bytes > sizeof buffer) bytes = sizeof buffer;
        if (read_exact(e, begin, (size_t)bytes, buffer)) {
            int shown = 0;
            for (uint64_t offset = 0; offset < bytes && shown < 24 && n < capacity; offset += p->element_size, ++shown) {
                uintptr_t object = 0; uint64_t og[2] = {0}; int ok = 0;
                memcpy(&object, buffer + offset + p->element_object_offset, sizeof(object));
                if (object >= UINT64_C(0x10000) && object < UINT64_C(0x0000800000000000))
                    ok = read_relative(e, object, p->guid_offset, sizeof(og), og) && !memcmp(og, guid, sizeof(og));
                if (object || shown < 6)
                n += (size_t)snprintf(out + n, capacity - n, "  rec[%llu] tag=0x%llx object=0x%llx %s\n", (unsigned long long)(offset / p->element_size),
                                      (unsigned long long)*(uint64_t *)(buffer + offset), (unsigned long long)object, ok ? "<== PLAYER" : "");
            }
        }
    }
}

const char *hw_engine_last_failure(const HWEngine *e) { return e && e->failure[0] ? e->failure : NULL; }

static bool snapshot(HWEngine *e, HWSnapshot *out) {
    if (!e || !e->profile || !e->profile->read_layout_verified || !process_identity(e)) return false;
    const HWWindowsClientProfile *p = e->profile;
    HWSnapshot s = {0};
#ifdef HW_WINDOWS_ENGINE_TEST
    if (e->test && !e->test->raw_mode) {
        if (e->test->before_snapshot) e->test->before_snapshot(e->test);
        s = e->test->snapshot;
    } else
#endif
    {
        if (p->root_kind == HW_WINDOWS_ROOT_MIDNIGHT_68974) {
            if (!midnight_root(e, &s)) return false;
        } else if (p->root_kind == HW_WINDOWS_ROOT_FOREVER_70888) {
            if (!forever_root(e, &s)) return false;
        } else {
            if (p->root_kind != HW_WINDOWS_ROOT_PLAIN || !p->player_root_rva || p->player_path_depth > 6
                || !read_relative(e, e->image_base, p->player_root_rva, sizeof(s.player), &s.player)) return false;
            for (uint32_t i = 0; i < p->player_path_depth; ++i)
                if (!read_relative(e, s.player, p->player_path[i], sizeof(s.player), &s.player)) return false;
            if (!read_relative(e, s.player, p->guid_offset, sizeof(s.guid), s.guid)) return false;
        }
        if (p->movement_is_inline) {
            if (!add_address(s.player, p->movement_offset, &s.movement)) return fail_stage(e, "movement-address");
        } else if (!read_relative(e, s.player, p->movement_offset, sizeof(s.movement), &s.movement)) return fail_stage(e, "movement-read");
        if (p->root_kind == HW_WINDOWS_ROOT_MIDNIGHT_68974 || p->root_kind == HW_WINDOWS_ROOT_FOREVER_70888) {
            uintptr_t alias = 0;
            if (p->root_kind == HW_WINDOWS_ROOT_MIDNIGHT_68974) {
                uintptr_t owner = 0, expected_owner = 0;
                if (!add_address(s.player, p->movement_owner_bias, &expected_owner)
                    || !read_exact(e, s.movement, 8, &owner) || owner != expected_owner) return false;
            }
            if (!read_relative(e, s.player, p->movement_alias_offset, 8, &alias) || alias != s.movement) return fail_stage(e, "movement-alias");
        }
        if (p->movement_vtable_rva) {
            uintptr_t actual, expected;
            if (!add_address(e->image_base, p->movement_vtable_rva, &expected)
                || !read_exact(e, s.movement, sizeof(actual), &actual) || actual != expected) return fail_stage(e, "movement-vtable");
        }
        if ((p->root_kind == HW_WINDOWS_ROOT_PLAIN
             && !read_relative(e, p->map_is_global ? e->image_base : s.player,
                               p->map_rva_or_offset, sizeof(s.map), &s.map))
            || !read_relative(e, s.movement, p->position_offset, sizeof(s.xyz), s.xyz)) return fail_stage(e, "position-read");
        if ((p->speed_verified || p->read_speed_values)
            && (!read_relative(e, s.movement, p->run_speed_offset, sizeof(s.run), &s.run)
                || !read_relative(e, s.movement, p->flight_speed_offset, sizeof(s.flight), &s.flight))) return fail_stage(e, "speed-read");
        if (p->flight_verified || p->teleport_verified || p->root_kind == HW_WINDOWS_ROOT_MIDNIGHT_68974
            || p->root_kind == HW_WINDOWS_ROOT_FOREVER_70888) {
            if (!read_relative(e, s.movement, p->flags_offset, sizeof(s.flags), &s.flags)) return false;
        }
        if ((p->transport_size != 8 && p->transport_size != 16)
            || !read_relative(e, s.movement, p->transport_offset,
                              p->transport_size, s.transport)) return false;
        if (p->teleport_verified && p->path_active_mask) {
            if (!read_relative(e, s.movement, p->path_flags_offset,
                                  sizeof(s.path_flags), &s.path_flags)) return false;
        }
        if (p->root_kind == HW_WINDOWS_ROOT_MIDNIGHT_68974) {
            HWSnapshot confirmation = {0};
            uintptr_t movement_after, owner_after, alias_after, expected_owner;
            if (!midnight_root(e, &confirmation)) return false;
            confirmation.movement = s.movement;
            if (!same_player(&s, &confirmation) || confirmation.map != s.map
                || !read_relative(e, s.player, p->movement_offset, 8, &movement_after) || movement_after != s.movement
                || !add_address(s.player, p->movement_owner_bias, &expected_owner)
                || !read_exact(e, s.movement, 8, &owner_after) || owner_after != expected_owner
                || !read_relative(e, s.player, p->movement_alias_offset, 8, &alias_after) || alias_after != s.movement) return false;
        } else if (p->root_kind == HW_WINDOWS_ROOT_FOREVER_70888) {
            HWSnapshot confirmation = {0};
            uintptr_t movement_after = 0, alias_after = 0;
            if (!forever_root(e, &confirmation)) return false;
            confirmation.movement = s.movement;
            if (!same_player(&s, &confirmation) || confirmation.map != s.map) return fail_stage(e, "confirmation-identity");
            if (!read_relative(e, s.player, p->movement_offset, 8, &movement_after) || movement_after != s.movement) return fail_stage(e, "confirmation-movement");
            if (!read_relative(e, s.player, p->movement_alias_offset, 8, &alias_after) || alias_after != s.movement) return fail_stage(e, "confirmation-alias");
        }
    }
    if (!s.player || !s.movement || (!s.guid[0] && !s.guid[1]) || s.map > 100000) return fail_stage(e, "identity-range");
    if (!valid_xyz(s.xyz)) return fail_stage(e, "position-invalid");
    if ((p->speed_verified || p->read_speed_values) && (!valid_speed(s.run) || !valid_speed(s.flight))) return fail_stage(e, "speed-invalid");
    if (e) e->failure[0] = 0;
    *out = s;
    return true;
}

static void invalidate_position(HWEngine *e) {
    e->position_read = false;
    if (++e->generation == 0) ++e->generation;
}

static void suspend_scope(HWEngine *e) {
    if (!e->recovering_scope) invalidate_position(e);
    e->recovering_scope = true;
    e->ready = false;
}

/* A missing read is not proof that an owned allocation disappeared. Wait for
 * two fresh, matching current-world snapshots before retiring any ownership.
 * Retained physical owners keep their exact-value restoration records; a new
 * owner never receives writes based on the previous owner's saved values. */
static bool recover_scope(HWEngine *e) {
    if (!e || !e->recovering_scope) return e && e->ready;
    HWSnapshot first, second;
    if (!process_identity(e) || !snapshot(e, &first) || !snapshot(e, &second)
        || !same_player(&first, &second) || first.map != second.map
        || memcmp(first.transport, second.transport, sizeof(first.transport))) return false;
    bool retained = same_movement_owner(&e->bound, &second);
    bool unchanged = same_effect_scope(&e->bound, &second);
    if (!retained) {
        e->speed_active = e->speed_restore = e->speed_uncertain = false;
        e->fly_active = e->fly_restore = e->fly_withdrawn = false;
        e->fly_original = false;
        e->original_run = second.run;
        e->original_flight = second.flight;
        e->written_run = e->written_flight = 0;
        e->previous_run = e->previous_flight = 0;
    } else if (!unchanged) {
        if (e->speed_active) e->speed_restore = true;
        if (e->fly_active) e->fly_restore = true;
    }
    e->bound = second;
    e->position_read = false;
    e->recovering_scope = false;
    e->ready = true;
    if (unchanged) {
        message(e, "Чтение персонажа восстановлено. Текущие настройки движения сохранены.",
                "Character reads restored. Existing movement settings are unchanged.");
        return true;
    }
    message(e, retained && (e->speed_restore || e->fly_restore)
                ? "Связь после перехода восстановлена. Выключаю собственные изменения движения."
                : "Связь после перехода восстановлена. Функции выключены; считай позицию заново.",
            retained && (e->speed_restore || e->fly_restore)
                ? "Connection restored after transition. Restoring owned movement changes."
                : "Connection restored after transition. Features are off; read the position again.");
    return true;
}

static bool bound_snapshot(HWEngine *e, HWSnapshot *out) {
    if (!e || !e->ready) return false;
    if (!snapshot(e, out)) {
        suspend_scope(e);
        message(e, "Данные персонажа временно недоступны. Ожидаю подтверждённого состояния.",
                "Character data is temporarily unavailable. Waiting for a verified state.");
        return false;
    }
    if (!same_player(&e->bound, out)) {
        suspend_scope(e);
        message(e, "Мир или персонаж изменился. Ожидаю подтверждённого состояния после перехода.",
                "The world or character changed. Waiting for a verified post-transition state.");
        return false;
    }
    if ((e->speed_active || e->speed_restore || e->fly_active || e->fly_restore)
        && (e->bound.map != out->map
            || memcmp(e->bound.transport, out->transport, sizeof(out->transport)))) {
        suspend_scope(e);
        return false;
    }
    if (e->bound.map != out->map) {
        /* With no owned effects, zoning only invalidates coordinate tokens.
         * Active effects use the confirmed recovery/cleanup path above. */
        e->bound.map = out->map;
        invalidate_position(e);
    }
    memcpy(e->bound.transport, out->transport, sizeof(e->bound.transport));
    return true;
}

static bool file_hash(HANDLE file, char hex[65]) {
    BCRYPT_ALG_HANDLE algorithm = NULL;
    BCRYPT_HASH_HANDLE hash = NULL;
    DWORD object_size = 0, got = 0;
    UCHAR *object = NULL, digest[32], buffer[65536];
    bool ok = false;
    LARGE_INTEGER beginning = {0};
    if (!SetFilePointerEx(file, beginning, NULL, FILE_BEGIN)
        || BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, NULL, 0) < 0
        || BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH, (PUCHAR)&object_size,
                             sizeof(object_size), &got, 0) < 0 || !object_size) goto done;
    object = (UCHAR *)malloc(object_size);
    if (!object || BCryptCreateHash(algorithm, &hash, object, object_size, NULL, 0, 0) < 0) goto done;
    for (;;) {
        if (!ReadFile(file, buffer, sizeof(buffer), &got, NULL)) goto done;
        if (!got) break;
        if (BCryptHashData(hash, buffer, got, 0) < 0) goto done;
    }
    if (BCryptFinishHash(hash, digest, sizeof(digest), 0) < 0) goto done;
    for (size_t i = 0; i < sizeof(digest); ++i) snprintf(hex + i * 2, 3, "%02x", digest[i]);
    hex[64] = 0;
    ok = true;
done:
    if (hash) BCryptDestroyHash(hash);
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    free(object);
    return ok;
}

static bool image_header(HANDLE file, uint32_t *size) {
    IMAGE_DOS_HEADER dos;
    IMAGE_NT_HEADERS64 pe;
    DWORD got = 0;
    LARGE_INTEGER where = {0};
    if (!SetFilePointerEx(file, where, NULL, FILE_BEGIN)
        || !ReadFile(file, &dos, sizeof(dos), &got, NULL) || got != sizeof(dos)
        || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 64 || dos.e_lfanew > 1024 * 1024) return false;
    where.QuadPart = dos.e_lfanew;
    if (!SetFilePointerEx(file, where, NULL, FILE_BEGIN)
        || !ReadFile(file, &pe, sizeof(pe), &got, NULL) || got != sizeof(pe)
        || pe.Signature != IMAGE_NT_SIGNATURE || pe.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64
        || pe.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return false;
    *size = pe.OptionalHeader.SizeOfImage;
    return true;
}

static const HWWindowsClientProfile *const hw_windows_profiles[] = {
    &hw_windows_midnight_68974,
    &hw_windows_forever_70888
};

static const HWWindowsClientProfile *profile_for_file(HANDLE file) {
    char hex[65];
    uint32_t image_size = 0;
    if (!image_header(file, &image_size) || !file_hash(file, hex)) return NULL;
    for (size_t i = 0; i < sizeof(hw_windows_profiles) / sizeof(hw_windows_profiles[0]); ++i) {
        const HWWindowsClientProfile *p = hw_windows_profiles[i];
        if (image_size == p->image_size && !strcmp(hex, p->sha256)) return p;
    }
    return NULL;
}

static bool process_path(DWORD pid, wchar_t path[32768]) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return false;
    DWORD capacity = 32768;
    bool ok = QueryFullProcessImageNameW(process, 0, path, &capacity) != 0;
    CloseHandle(process);
    return ok;
}

static bool main_module(DWORD pid, uintptr_t *base, uint32_t *size) {
    HANDLE modules = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (modules == INVALID_HANDLE_VALUE) return false;
    MODULEENTRY32W module = {0};
    module.dwSize = sizeof(module);
    bool ok = Module32FirstW(modules, &module) != 0;
    if (ok) { *base = (uintptr_t)module.modBaseAddr; *size = module.modBaseSize; }
    CloseHandle(modules);
    return ok;
}

static void utf8(const wchar_t *input, char *out, int capacity) {
    if (!WideCharToMultiByte(CP_UTF8, 0, input, -1, out, capacity, NULL, NULL)) out[0] = 0;
    out[capacity - 1] = 0;
}

int hw_list_processes(HWProcess *out, int capacity) {
    if (!out || capacity <= 0) return 0;
    HANDLE processes = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (processes == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W entry = {0};
    entry.dwSize = sizeof(entry);
    int count = 0;
    if (Process32FirstW(processes, &entry)) do {
        if (_wcsnicmp(entry.szExeFile, L"wow", 3)) continue;
        wchar_t path[32768];
        if (!process_path(entry.th32ProcessID, path)) continue;
        HWProcess row = {0};
        row.pid = (int32_t)entry.th32ProcessID;
        utf8(entry.szExeFile, row.name, sizeof(row.name));
        utf8(path, row.path, sizeof(row.path));
        HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                  NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (file != INVALID_HANDLE_VALUE) {
            row.supported = profile_for_file(file) != NULL;
            CloseHandle(file);
        }
        out[count++] = row;
        if (count == capacity) break;
    } while (Process32NextW(processes, &entry));
    CloseHandle(processes);
    return count;
}

HWEngine *hw_engine_create(void) {
    HWEngine *e = (HWEngine *)calloc(1, sizeof(*e));
    if (!e) return NULL;
    atomic_init(&e->cancelled, false);
    e->multiplier = 2.0f;
    e->generation = 1;
    message(e, "Выбери запущенный WoW и подключись.", "Select a running WoW client and connect.");
    return e;
}

void hw_engine_set_language(HWEngine *e, int32_t english) {
    if (!e || e->attached) return;
    e->english = english != 0;
    message(e, "Выбери запущенный WoW и подключись.", "Select a running WoW client and connect.");
}

static void close_connection(HWEngine *e) {
#ifdef HW_WINDOWS_ENGINE_TEST
    if (!e->test)
#endif
    {
        if (e->process) CloseHandle(e->process);
        if (e->image_file && e->image_file != INVALID_HANDLE_VALUE) CloseHandle(e->image_file);
    }
    e->process = e->image_file = NULL;
    e->attached = e->ready = false;
    e->recovering_scope = e->speed_uncertain = false;
    e->pid = 0;
    e->profile = NULL;
    e->image_base = 0;
    memset(&e->bound, 0, sizeof(e->bound));
    invalidate_position(e);
}

int hw_engine_attach(HWEngine *e, int32_t pid) {
    if (!e || pid <= 0 || e->attached || cancelled(e)) return 0;
    wchar_t path[32768];
    if (!process_path((DWORD)pid, path)) {
        message(e, "Не удалось открыть выбранный процесс игры (Windows %lu).",
                "Could not open the selected game process (Windows %lu).", GetLastError());
        return 0;
    }
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    const HWWindowsClientProfile *p = file != INVALID_HANDLE_VALUE ? profile_for_file(file) : NULL;
    if (!p) {
        if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
        message(e, "Файл Windows-клиента не совпадает с проверенными сборками (Firestorm Midnight 12.0.7.68974, Forever 1.60.1.70888).",
                "The Windows client file does not match a verified distribution (Firestorm Midnight 12.0.7.68974, Forever 1.60.1.70888).");
        return 0;
    }
    /* VirtualQueryEx requires QUERY_INFORMATION on native Windows; the limited
     * right is sufficient only for the earlier path-only identification. */
    DWORD rights = PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | SYNCHRONIZE;
    if (p->read_layout_verified && (p->speed_verified || p->teleport_verified || p->flight_verified))
        rights |= PROCESS_VM_WRITE | PROCESS_VM_OPERATION;
    HANDLE process = OpenProcess(rights, FALSE, (DWORD)pid);
    FILETIME creation, exit_time, kernel, user;
    uintptr_t base = 0;
    uint32_t size = 0;
    BY_HANDLE_FILE_INFORMATION identity;
    if (!process || !GetProcessTimes(process, &creation, &exit_time, &kernel, &user)
        || !GetFileInformationByHandle(file, &identity)
        || !main_module((DWORD)pid, &base, &size) || size != p->image_size || cancelled(e)) {
        DWORD error = GetLastError();
        if (process) CloseHandle(process);
        CloseHandle(file);
        message(e, "Не удалось подтвердить процесс и PE-модуль клиента (Windows %lu).",
                "Could not verify the game process and PE module (Windows %lu).", error);
        return 0;
    }
    e->process = process;
    e->image_file = file;
    e->pid = (DWORD)pid;
    e->created = creation;
    e->file_identity = identity;
    wcscpy(e->path, path);
    e->profile = p;
    e->image_base = base;
    e->attached = true;
    if (!process_identity(e)) {
        close_connection(e);
        message(e, "Процесс игры изменился во время подключения.", "The game process changed during connection.");
        return 0;
    }
    message(e, "Windows-клиент распознан (сборка %u). Проверка файла выполнена.",
            "Windows client recognized (build %u). File verification passed.", p->build);
    return 1;
}

int hw_engine_discover(HWEngine *e, HWProgressCallback callback, void *context) {
    if (!e || !e->attached || cancelled(e)) return 0;
    if (e->ready && (e->speed_active || e->speed_restore || e->fly_active || e->fly_restore)) {
        HWSnapshot current;
        (void)bound_snapshot(e, &current);
    }
    if (e->recovering_scope) {
        if (!recover_scope(e)) {
            message(e, "Переход ещё не завершён. Ожидаю персонажа; функции не включаются повторно.",
                    "The transition is not complete. Waiting for the character; features will stay off.");
            return 0;
        }
        if (e->speed_restore) (void)hw_engine_disable(e);
        if (e->fly_restore) (void)hw_engine_set_fly(e, 0);
    }
    if (e->speed_active || e->fly_active || e->speed_restore || e->fly_restore) {
        message(e, "Сначала верни исходные настройки движения.", "Restore the original movement settings first.");
        return 0;
    }
    if (!e->profile->read_layout_verified) {
        message(e, "Файл клиента распознан, но Windows-профиль памяти ещё не подтверждён. Чтение персонажа и функции движения недоступны.",
                "Client file recognized, but its Windows memory layout is not verified yet. Character reads and movement controls are unavailable.");
        return 0;
    }
    HWSnapshot first, second;
    if (callback) callback(context, 0);
    if (!snapshot(e, &first) || cancelled(e) || !snapshot(e, &second)
        || !same_player(&first, &second) || first.map != second.map) {
        message(e, "Персонаж Windows-клиента не найден. Войди в мир и повтори поиск.",
                "Windows character not found. Enter the world and search again.");
        return 0;
    }
    e->bound = second;
    e->ready = true;
    e->original_run = second.run;
    e->original_flight = second.flight;
    invalidate_position(e);
    if (callback) callback(context, 4096);
    if (!e->profile->speed_verified && !e->profile->teleport_verified && !e->profile->flight_verified)
        message(e, "Персонаж найден. Доступно чтение координат и скорости; изменение движения пока отключено.",
                "Character found. Position and speed reads are available; movement changes remain disabled.");
    else if (e->profile->root_kind == HW_WINDOWS_ROOT_MIDNIGHT_68974
             || e->profile->root_kind == HW_WINDOWS_ROOT_FOREVER_70888)
        message(e, "ЭКСПЕРИМЕНТ: скорость и телепорт доступны для ручной проверки; работа записей в игре не подтверждена.",
                "EXPERIMENTAL: speed and teleport are available for manual testing; live writes are untested.");
    else message(e, "Персонаж найден. Доступны подтверждённые функции Windows-профиля.",
                 "Character found. Verified Windows-profile functions are available.");
    return 1;
}

int hw_engine_calibrate_position(HWEngine *e, float x, float y) {
    (void)x; (void)y;
    message(e, "Для Windows используется только подтверждённый профиль; калибровка по совпадению координат недоступна.",
            "Windows uses a verified profile only; coordinate-match calibration is unavailable.");
    return 0;
}

int hw_engine_calibration_stage(const HWEngine *e) { (void)e; return 0; }

static bool speed_values(HWEngine *e, HWSnapshot *s) {
    return e && e->profile && e->profile->speed_verified && bound_snapshot(e, s);
}

static bool write_speed_field(HWEngine *e, bool flight, float expected, float value, bool restoration) {
    HWSnapshot s;
    if (!speed_values(e, &s) || !same_float(flight ? s.flight : s.run, expected)) return false;
    uintptr_t address;
    uint32_t offset = flight ? e->profile->flight_speed_offset : e->profile->run_speed_offset;
    float actual;
    if (!add_address(s.movement, offset, &address)) return false;
    if (!write_exact(e, address, sizeof(value), &value, restoration)
        || !read_exact(e, address, sizeof(actual), &actual) || !same_float(actual, value)) {
        e->speed_uncertain = true;
        return false;
    }
    return true;
}

int hw_engine_set_speed(HWEngine *e, float multiplier) {
    if (!e || !isfinite(multiplier) || multiplier < HW_SPEED_MIN_MULTIPLIER
        || multiplier > HW_SPEED_MAX_MULTIPLIER) {
        message(e, "Выбери множитель скорости от 1 до 10.", "Choose a speed multiplier from 1 to 10.");
        return 0;
    }
    HWSnapshot s;
    if (cancelled(e) || !speed_values(e, &s) || e->speed_restore) {
        message(e, "Функция скорости недоступна: нужен подтверждённый Windows-профиль персонажа.",
                "Speed is unavailable: a verified Windows character profile is required.");
        return 0;
    }
    if (e->speed_active && (!same_float(s.run, e->written_run) || !same_float(s.flight, e->written_flight))) {
        (void)hw_engine_disable(e);
        message(e, "Скорость изменена игрой. Ускорение остановлено без перезаписи.",
                "The game changed the speed. The boost stopped without overwriting it.");
        return 0;
    }
    if (!e->speed_active) { e->original_run = s.run; e->original_flight = s.flight; }
    float run = e->original_run * multiplier, flight = e->original_flight * multiplier;
    if (!valid_speed(run) || !valid_speed(flight)) return 0;
    float previous_run = s.run, previous_flight = s.flight;
    e->previous_run = previous_run;
    e->previous_flight = previous_flight;
    e->written_run = run;
    e->written_flight = flight;
    e->speed_restore = true;
    if (!write_speed_field(e, false, previous_run, run, false)
        || !write_speed_field(e, true, previous_flight, flight, false)) {
        e->speed_active = true; /* Preserve the restoration obligation. */
        (void)hw_engine_disable(e);
        if (!e->speed_restore) message(e, "Не удалось включить скорость. Исходные значения восстановлены.",
                                      "Could not enable speed. Original values were restored.");
        return 0;
    }
    e->speed_restore = false;
    e->speed_uncertain = false;
    e->speed_active = true;
    /* Previous values belong only to an interrupted transaction. Once both
     * new fields are confirmed, historical multipliers are no longer owned. */
    e->previous_run = e->original_run;
    e->previous_flight = e->original_flight;
    e->multiplier = multiplier;
    message(e, "Ускорение бега и полёта включено: ×%.2g.", "Run and flight speed boost enabled: ×%.2g.", multiplier);
    return 1;
}

int hw_engine_disable(HWEngine *e) {
    if (!e) return 0;
    if (!process_alive(e)) { e->speed_active = e->speed_restore = e->speed_uncertain = false; return 1; }
    if (e->ready && (e->speed_active || e->speed_restore)) {
        HWSnapshot current;
        (void)bound_snapshot(e, &current);
    }
    if (e->recovering_scope && !recover_scope(e)) {
        if (e->speed_active) e->speed_restore = true;
        return !e->speed_active && !e->speed_restore;
    }
    if (!e->speed_active && !e->speed_restore) return 1;
    HWSnapshot s;
    if (!speed_values(e, &s)) { e->speed_restore = true; return 0; }
    bool uncertain_write = e->speed_uncertain;
    bool run_known = same_float(s.run, e->written_run) || same_float(s.run, e->original_run)
        || same_float(s.run, e->previous_run);
    bool flight_known = same_float(s.flight, e->written_flight) || same_float(s.flight, e->original_flight)
        || same_float(s.flight, e->previous_flight);
    bool run_ok = run_known ? (same_float(s.run, e->original_run)
        || write_speed_field(e, false, s.run, e->original_run, true)) : !uncertain_write;
    bool flight_ok = flight_known ? (same_float(s.flight, e->original_flight)
        || write_speed_field(e, true, s.flight, e->original_flight, true)) : !uncertain_write;
    if (!run_ok || !flight_ok) {
        e->speed_restore = true;
        message(e, "Возврат скорости не подтверждён. Повтори выключение.",
                "Speed restoration is not confirmed. Try turning it off again.");
        return 0;
    }
    e->speed_active = e->speed_restore = e->speed_uncertain = false;
    if (!run_known || !flight_known) {
        message(e, "Скорость изменена игрой. Её значения не перезаписывались; остальные собственные изменения возвращены.",
                "The game changed a speed value. Its value was not overwritten; remaining owned changes were restored.");
        return 1;
    }
    message(e, "Ускорение выключено. Исходные скорости восстановлены.",
            "Speed boost off. Original speeds were restored.");
    return 1;
}

int hw_engine_set_climb(HWEngine *e, int enabled) {
    (void)enabled;
    message(e, "Подъём по стенам пока не работает и в Windows-версии недоступен.",
            "Wall climb does not work yet and is unavailable in the Windows version.");
    return 0;
}

/* Change only the bits of `mask` inside the movement flag word. A mask that lives in a single
 * byte is written as that byte alone, built from the just-verified snapshot and read back, so
 * the game's concurrent changes to the other bytes are never replaced; otherwise the whole word
 * is rewritten from the snapshot. Returns false when the write or its readback is not confirmed. */
static bool write_flag_mask(HWEngine *e, const HWSnapshot *s, uint32_t mask, bool set) {
    const HWWindowsClientProfile *p = e->profile;
    if (!mask) return false;
    unsigned bit = 0;
    while (!(mask & (UINT32_C(1) << bit))) ++bit;
    uintptr_t address;
    if (!(mask & ~(UINT32_C(0xff) << (bit & ~7u)))) {           /* all bits inside one byte */
        uint8_t value = (uint8_t)(mask >> (bit & ~7u));
        uint8_t byte = (uint8_t)(s->flags >> (bit & ~7u));
        uint8_t after = 0;
        byte = set ? (uint8_t)(byte | value) : (uint8_t)(byte & (uint8_t)~value);
        if (!add_address(s->movement, p->flags_offset + (bit >> 3), &address)) return false;
        return write_exact(e, address, 1, &byte, !set)
            && read_exact(e, address, 1, &after) && ((after & value) != 0) == set;
    }
    uint32_t word = set ? (s->flags | mask) : (s->flags & ~mask), after = 0;
    if (!add_address(s->movement, p->flags_offset, &address)) return false;
    return write_exact(e, address, sizeof(word), &word, !set)
        && read_exact(e, address, sizeof(after), &after) && ((after & mask) != 0) == set;
}

/* True when the flight permission may be cleared: not flying, or flying but grounded and idle
 * according to the profile's landing guards. */
static bool landing_ready(const HWEngine *e, const HWSnapshot *s) {
    const HWWindowsClientProfile *p = e->profile;
    if (!(s->flags & p->airborne_mask)) return true;
    if (!p->landing_ground_mask || !(s->flags & p->landing_ground_mask)) return false;
    if (s->flags & p->landing_input_mask) return false;
    uint32_t word = 0;
    if (p->landing_busy_offset) {
        if (!read_relative(e, s->movement, p->landing_busy_offset, sizeof(word), &word) || (word & p->landing_busy_mask)) return false;
    }
    const uint32_t idle[3] = {p->landing_pitch_offset, p->landing_pitch_snapshot_offset, p->landing_cached_speed_offset};
    for (unsigned i = 0; i < 3; ++i) {
        if (!idle[i]) continue;
        if (!read_relative(e, s->movement, idle[i], sizeof(word), &word) || (word & UINT32_C(0x80000000))) return false;
    }
    return true;
}

int hw_engine_set_fly(HWEngine *e, int enabled) {
    if (!e || !e->profile || !e->profile->flight_verified || !e->profile->can_fly_mask) {
        message(e, "Полёт недоступен: Windows-профиль полёта не подтверждён.",
                "Flight is unavailable: the Windows flight profile is not verified.");
        return 0;
    }
    if (!process_alive(e)) { e->fly_active = e->fly_restore = false; return enabled ? 0 : 1; }
    if (!enabled && e->ready && (e->fly_active || e->fly_restore)) {
        HWSnapshot current;
        (void)bound_snapshot(e, &current);
    }
    if (!enabled && e->recovering_scope && !recover_scope(e)) {
        if (e->fly_active) e->fly_restore = true;
        return !e->fly_active && !e->fly_restore;
    }
    if (enabled && e->fly_restore) {
        message(e, "Сначала заверши возврат исходного разрешения полёта.",
                "Finish restoring the original flight permission first.");
        return 0;
    }
    if (!enabled && !e->fly_active && !e->fly_restore) return 1;
    HWSnapshot s;
    if ((enabled && cancelled(e)) || !bound_snapshot(e, &s)) {
        if (!enabled) e->fly_restore = true;
        return 0;
    }
    const uint32_t mask = e->profile->can_fly_mask, flying = e->profile->airborne_mask;
    if (enabled) {
        if (s.flags & flying) {
            message(e, "Полёт уже активен в игре. Сначала приземлись.", "Flight is already active in the game. Land first.");
            return 0;
        }
        if (!e->fly_active) e->fly_original = (s.flags & mask) != 0;
        if (!write_flag_mask(e, &s, mask, true)) {
            e->fly_restore = true; /* The byte may have been written; restore on the next chance. */
            message(e, "Не удалось включить полёт. Разрешение не изменено.", "Could not enable flight. The permission was not changed.");
            return 0;
        }
        e->fly_active = true;
        e->fly_restore = false;
        e->fly_withdrawn = false;
        message(e, "Полёт разрешён. Нажми прыжок для взлёта; выключай после приземления.",
                "Flight permitted. Press jump to take off; turn it off after landing.");
        return 1;
    }
    /* disable */
    if (!landing_ready(e, &s)) {
        e->fly_restore = true;
        message(e, "Приземлись и отпусти управление: полёт выключится автоматически.",
                "Land and release the controls: flight will turn off automatically.");
        return 0;
    }
    if ((s.flags & flying) && !write_flag_mask(e, &s, flying, false)) {
        e->fly_restore = true;
        return 0;
    }
    bool keep = e->fly_original;
    if (!keep && (s.flags & mask) && !write_flag_mask(e, &s, mask, false)) {
        e->fly_restore = true;
        message(e, "Выключение полёта не подтверждено. Повтори выключение.",
                "Disabling flight is not confirmed. Try turning it off again.");
        return 0;
    }
    e->fly_active = false;
    e->fly_restore = false;
    message(e, keep ? "Полёт выключен. Исходное разрешение сохранено." : "Полёт выключен. Исходное разрешение восстановлено.",
            keep ? "Flight off. The original permission is kept." : "Flight off. The original permission is restored.");
    return 1;
}

int hw_engine_read_position(HWEngine *e, HWPosition *out) {
    if (!e || !out || cancelled(e)) return 0;
    HWSnapshot first, second;
    if (!bound_snapshot(e, &first) || !bound_snapshot(e, &second)) return 0;
    if (!same_player(&first, &second) || first.map != second.map) return 0;
    if (first.transport[0] || first.transport[1] || second.transport[0] || second.transport[1]) {
        message(e, "Сначала сойди с транспорта: нужны мировые координаты персонажа.",
                "Leave the transport first: world coordinates are required.");
        return 0;
    }
    for (unsigned i = 0; i < 3; ++i) if (fabsf(first.xyz[i] - second.xyz[i]) > 0.02f) return 0;
    out->x = second.xyz[0]; out->y = second.xyz[1]; out->z = second.xyz[2];
    out->mapID = second.map; out->generation = e->generation;
    e->position_read = true;
    message(e, "Координаты прочитаны: X %.3f · Y %.3f · Z %.3f · карта %u.",
            "Coordinates read: X %.3f · Y %.3f · Z %.3f · map %u.", out->x, out->y, out->z, out->mapID);
    return 1;
}

int hw_engine_teleport(HWEngine *e, const HWPosition *target) {
    if (!e || !target || !e->profile || !e->profile->teleport_verified
        || !e->profile->moving_mask) {
        message(e, "Телепорт недоступен: Windows-профиль координат и состояния движения не подтверждён.",
                "Teleport is unavailable: the Windows position and movement-state profile is not verified.");
        return 0;
    }
    const float xyz[3] = {target->x, target->y, target->z};
    if (!valid_xyz(xyz) || cancelled(e) || !e->position_read || e->speed_restore || e->fly_restore
        || target->generation != e->generation) return 0;
    HWSnapshot first, second;
    if (!bound_snapshot(e, &first) || target->generation != e->generation
        || target->mapID != first.map
        || first.transport[0] || first.transport[1]
        || (first.flags & e->profile->moving_mask)
        || (first.path_flags & e->profile->path_active_mask)) return 0;
    if (!bound_snapshot(e, &second) || !same_player(&first, &second)
        || first.map != second.map || target->generation != e->generation
        || first.flags != second.flags || first.path_flags != second.path_flags
        || memcmp(first.transport, second.transport, sizeof(first.transport))) return 0;
    for (unsigned i = 0; i < 3; ++i) if (fabsf(first.xyz[i] - second.xyz[i]) > 0.01f) return 0;
    uintptr_t address;
    if (!add_address(second.movement, e->profile->position_offset, &address) || cancelled(e)) return 0;
    /* A coordinate write is one shot. Invalidate its token even if WPM reports
     * a partial result; never retry, roll back or write on another map. */
    invalidate_position(e);
    bool wrote = write_exact(e, address, sizeof(xyz), xyz, false);
    HWSnapshot after;
    bool confirmed = wrote && bound_snapshot(e, &after) && after.map == second.map;
    if (confirmed) for (unsigned i = 0; i < 3; ++i)
        if (fabsf(after.xyz[i] - xyz[i]) > 0.01f) confirmed = false;
    message(e, confirmed ? "Координаты изменены. Сделай шаг, чтобы клиент обновил положение."
                         : "Запись координат не подтверждена. Повторной записи и возврата не было; считай позицию заново.",
            confirmed ? "Coordinates changed. Take a step so the client updates its position."
                      : "The coordinate write is not confirmed. No retry or rollback was attempted; read the position again.");
    return confirmed ? 1 : 0;
}

int hw_engine_tick(HWEngine *e) {
    if (!e || !e->attached) return 0;
    if (!process_alive(e)) {
        e->speed_active = e->speed_restore = e->fly_active = e->fly_restore = false;
        close_connection(e);
        message(e, "Игра закрыта. Выбери запущенный клиент.", "The game closed. Select a running client.");
        return 0;
    }
    if (!process_identity(e)) {
        e->ready = false;
        invalidate_position(e);
        if (e->speed_active) e->speed_restore = true;
        if (e->fly_active) e->fly_restore = true;
        message(e, "Процесс или файл клиента изменился. Старые адреса не используются.",
                "The process or client file changed. Old addresses will not be used.");
        return 0;
    }
    if (e->recovering_scope && !recover_scope(e)) return 1;
    if (!e->ready) return 1;
    HWSnapshot s;
    if (!bound_snapshot(e, &s)) {
        if (!e->recovering_scope || !recover_scope(e) || !bound_snapshot(e, &s)) return 1;
    }
    if (e->speed_active && !e->speed_restore
        && (!same_float(s.run, e->written_run) || !same_float(s.flight, e->written_flight))) {
        (void)hw_engine_disable(e);
        message(e, "Скорость изменена игрой. Ускорение остановлено без перезаписи.",
                "The game changed the speed. The boost stopped without overwriting it.");
    }
    if (e->fly_active && !(s.flags & e->profile->can_fly_mask)) {
        e->fly_active = e->fly_restore = false;
        e->fly_withdrawn = true;
        message(e, "Игра сняла разрешение полёта. Полёт остановлен.",
                "The game revoked flight permission. Flight stopped.");
    }
    if (e->speed_restore) (void)hw_engine_disable(e);
    if (e->fly_restore && landing_ready(e, &s)) (void)hw_engine_set_fly(e, 0);
    return 1;
}

int hw_engine_detach(HWEngine *e) {
    if (!e) return 0;
    if (!e->attached) return 1;
    int speed = hw_engine_disable(e);
    int fly = (!e->fly_active && !e->fly_restore) ? 1 : hw_engine_set_fly(e, 0);
    if (!speed || !fly || e->speed_restore || e->fly_restore) {
        message(e, "Возврат настроек не подтверждён. Повтори выключение; при включённом полёте сначала приземлись.",
                "Settings restoration is not confirmed. Try disabling again; land first if flight is enabled.");
        return 0;
    }
    close_connection(e);
    message(e, "Отключено. Выбери запущенный WoW.", "Disconnected. Select a running WoW client.");
    return 1;
}

void hw_engine_destroy(HWEngine *e) {
    if (!e) return;
    /* Normal UI shutdown retries pending restoration before calling destroy.
     * A destructor cannot safely write through a lost player identity. */
    (void)hw_engine_detach(e);
    if (e->attached) close_connection(e);
    free(e);
}

void hw_engine_cancel(HWEngine *e) { if (e) atomic_store_explicit(&e->cancelled, true, memory_order_relaxed); }
void hw_engine_reset_cancel(HWEngine *e) { if (e) atomic_store_explicit(&e->cancelled, false, memory_order_relaxed); }
int hw_engine_is_attached(const HWEngine *e) { return e && e->attached; }
int hw_engine_is_ready(const HWEngine *e) { return e && e->ready; }
int32_t hw_windows_current_map(HWEngine *e, uint32_t *map_id) {
    HWSnapshot current;
    if (!map_id || !snapshot(e, &current)) return 0;
    *map_id = current.map;
    return 1;
}
int hw_engine_is_speed_ready(const HWEngine *e) { return e && e->ready && e->profile && e->profile->speed_verified; }
int hw_engine_is_active(const HWEngine *e) { return e && e->speed_active; }
int hw_engine_has_pending_restore(const HWEngine *e) { return e && (e->speed_restore || e->fly_restore); }
int hw_engine_has_speed_pending_restore(const HWEngine *e) { return e && e->speed_restore; }
int hw_engine_is_climb_ready(const HWEngine *e) { (void)e; return 0; }
int hw_engine_is_climb_active(const HWEngine *e) { (void)e; return 0; }
int hw_engine_has_climb_pending_restore(const HWEngine *e) { (void)e; return 0; }
int hw_engine_is_fly_ready(const HWEngine *e) { return e && e->ready && e->profile && e->profile->flight_verified; }
int hw_engine_is_fly_active(const HWEngine *e) { return e && e->fly_active; }
int hw_engine_has_fly_pending_restore(const HWEngine *e) { return e && e->fly_restore; }
int hw_engine_fly_was_withdrawn(const HWEngine *e) { return e && e->fly_withdrawn; }
int hw_engine_is_fly_airborne(const HWEngine *ce) {
    HWEngine *e = (HWEngine *)ce;
    HWSnapshot s;
    return e && e->profile && e->profile->flight_verified && bound_snapshot(e, &s)
        && (s.flags & e->profile->airborne_mask) != 0;
}
int hw_engine_is_teleport_ready(const HWEngine *e) {
    return e && e->ready && e->position_read && e->profile && e->profile->teleport_verified
        && !e->speed_restore && !e->fly_restore;
}
uint64_t hw_engine_position_generation(const HWEngine *e) { return e ? e->generation : 0; }
int32_t hw_engine_pid(const HWEngine *e) { return e && e->attached ? (int32_t)e->pid : 0; }
int32_t hw_engine_build(const HWEngine *e) { return e && e->profile ? (int32_t)e->profile->build : 0; }
float hw_engine_multiplier(const HWEngine *e) { return e ? e->multiplier : 1.0f; }
float hw_engine_current_speed(const HWEngine *e) { return e && e->speed_active ? e->written_run : e ? e->original_run : 0.0f; }
float hw_engine_current_flight_speed(const HWEngine *e) { return e && e->speed_active ? e->written_flight : e ? e->original_flight : 0.0f; }
const char *hw_engine_message(const HWEngine *e) { return e ? e->message : "Could not create the Windows engine."; }
