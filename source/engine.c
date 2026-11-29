#include "engine.h"
#include "client70938.h"
#include "engine_localization.h"

#include <CommonCrypto/CommonDigest.h>
#include <CoreFoundation/CoreFoundation.h>
#include <errno.h>
#include <float.h>
#include <fcntl.h>
#include <libproc.h>
#include <limits.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <mach/vm_statistics.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/proc_info.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define HW_CHUNK (4u * 1024u * 1024u)
#define HW_ROW_BYTES 40u
#define HW_MAX_BYTES (UINT64_C(16) * 1024u * 1024u * 1024u)
#define HW_MAX_REGIONS 100000u
#define HW_TIMEOUT 120.0
#define HW_MAX_CANDIDATES 512u
#define HW_MAX_POSITION_MATCHES 32u
#define HW_POSITION_RADIUS 0x400u
#define HW_POSITION_TOLERANCE 0.2f
#define HW_CAN_FLY (UINT64_C(1) << 23)
#define HW_FLYING (UINT64_C(1) << 24)

static const uint32_t baseline_row[10] = {
    UINT32_C(0x40200000), UINT32_C(0x40e00000), UINT32_C(0x40900000),
    UINT32_C(0x40971c71), UINT32_C(0x40200000), UINT32_C(0x3f800000),
    UINT32_C(0x40e00000), UINT32_C(0x40900000), UINT32_C(0x40490fe0),
    UINT32_C(0x4048f5c3)
};

/* The client initializes movement with these values. TrinityCore supplies
 * slightly different swim/turn/pitch floats; both are verified profiles for
 * this build. Runtime ownership checks still compare the exact captured row. */
static const uint32_t client_baseline_row[10] = {
    UINT32_C(0x40200000), UINT32_C(0x40e00000), UINT32_C(0x40900000),
    UINT32_C(0x40971c72), UINT32_C(0x40200000), UINT32_C(0x3f800000),
    UINT32_C(0x40e00000), UINT32_C(0x40900000), UINT32_C(0x40490fdb),
    UINT32_C(0x40490fdb)
};

static bool supported_baseline_row(const void *bytes) {
    uint32_t row[10];
    memcpy(row, bytes, sizeof(row));
    const size_t variable[] = {1, 6};
    for (size_t index = 0; index < sizeof(variable) / sizeof(variable[0]); ++index) {
        float value;
        memcpy(&value, &row[variable[index]], sizeof(value));
        if (!isfinite(value) || value < 0.1f || value > 200.0f) return false;
    }
    for (size_t i = 0; i < 10; ++i) {
        if (i == 1 || i == 6) continue;
        if (row[i] != baseline_row[i] && row[i] != client_baseline_row[i]) return false;
    }
    return true;
}

/* Diagnostics are opt-in and never depend on a developer's home directory.
 * Set HWOW_DIAGNOSTIC_DIR to an existing directory to enable JSON output. */
static FILE *diagnostic_file(const char *name) {
    const char *directory = getenv("HWOW_DIAGNOSTIC_DIR");
    if (!directory || !*directory) return NULL;
    char path[PATH_MAX];
    int length = snprintf(path, sizeof(path), "%s/%s", directory, name);
    if (length < 0 || (size_t)length >= sizeof(path)) return NULL;
    return fopen(path, "w");
}

#ifdef HW_DISCOVERY_DIAGNOSTICS
typedef struct { uint64_t address; uint32_t words[10]; } HWDiagnosticRow;
static bool diagnostic_speed_row(const void *bytes) {
    float values[10];
    memcpy(values, bytes, sizeof(values));
    const float anchors[5] = {2.5f, 7.0f, 4.5f, 4.722222f, 2.5f};
    for (size_t i = 0; i < 5; ++i) {
        if (!isfinite(values[i])) return false;
        if (i == 1) {
            if (values[i] < 0.1f || values[i] > 200.0f) return false;
        } else if (fabsf(values[i] - anchors[i]) > 0.001f) return false;
    }
    for (size_t i = 5; i < 10; ++i)
        if (!isfinite(values[i]) || values[i] < 0 || values[i] > 1000) return false;
    return true;
}
static void save_discovery_diagnostic(int32_t pid, uint64_t bytes, size_t exact_count,
                                      size_t count, const HWDiagnosticRow rows[64]) {
    FILE *file = diagnostic_file("speed-diagnostic.json");
    if (!file) return;
    fprintf(file, "{\"pid\":%d,\"scanned_bytes\":%llu,\"exact_count\":%zu,\"cluster_count\":%zu,\"rows\":[", pid, (unsigned long long)bytes, exact_count, count);
    size_t limit = count < 64 ? count : 64;
    for (size_t i = 0; i < limit; ++i) {
        if (i) fputc(',', file);
        fprintf(file, "{\"address\":\"0x%llx\",\"values\":[", (unsigned long long)rows[i].address);
        for (size_t j = 0; j < 10; ++j) {
            float value; memcpy(&value, &rows[i].words[j], sizeof(value));
            fprintf(file, j ? ",%.9g" : "%.9g", (double)value);
        }
        fputs("]}", file);
    }
    fputs("]}\n", file);
    fclose(file);
}
#endif

typedef struct {
    mach_vm_address_t speed, region;
    mach_vm_size_t size;
} HWLocation;

typedef struct { int32_t offset; bool swapped; } HWPositionMatch;
typedef struct {
    HWLocation location;
    uint32_t row[10];
    HWPositionMatch positions[HW_MAX_POSITION_MATCHES];
    size_t position_count;
} HWDiscoveryCandidate;

enum { HW_SPEED_RUN, HW_SPEED_FLIGHT, HW_SPEED_WORD_COUNT };
static const size_t speed_row_indices[HW_SPEED_WORD_COUNT] = {1, 6};

typedef struct {
    uint32_t original, own, previous;
    bool owns, pending_previous;
} HWSpeedWord;

struct HWEngine {
    pid_t pid;
    struct proc_bsdinfo identity;
    char executable_path[PROC_PIDPATHINFO_MAXSIZE];
    char executable_hash[CC_SHA256_DIGEST_LENGTH * 2 + 1];
    task_t task;
    uint32_t build_number;
    const HwClientProfile *profile;
    bool attached, ready, active, owns_write, speed_external;
    HWLocation location;
    Hw70938Player player;
    bool player_bound;
    bool climb_ready, climb_active, climb_owns_write;
    bool fly_ready, fly_active, fly_owns_write, fly_airborne, fly_withdrawn;
    unsigned missing_context_ticks;
    bool world_recovery;
    bool reads_suspended;
    bool suspended_speed_ready, suspended_climb_ready, suspended_fly_ready;
    bool observed_world_scope;
    uint32_t observed_map;
    uint64_t observed_parent[2];
    uint32_t climb_original, climb_own;
    uint32_t row[10];
    HWSpeedWord speed_words[HW_SPEED_WORD_COUNT];
    float multiplier, current_speed, current_flight_speed;
    uint64_t position_generation;
    uint32_t position_map;
    bool position_scope_valid, teleport_ready;
    unsigned position_missing_ticks;
    HWDiscoveryCandidate *candidates;
    size_t candidate_count;
    int calibration_stage;
    float first_x, first_y;
    atomic_bool cancelled;
    bool english;
    char message[768];
};

#ifdef HW_ENGINE_TEST
typedef struct {
    unsigned char bytes[4096];
    Hw70938Player player;
    bool valid, ended, unstable, hash_changed, fail_speed_write, fail_flight_speed_write;
    bool fail_run_readback, fail_flight_speed_readback, fail_climb_write, fail_fly_write, fail_fly_readback;
    bool fail_position_write, partial_position_write, fail_position_readback, move_after_position_write;
    bool change_map_on_position_read;
    unsigned change_context_identity_read;
    bool cancel_position_after_settle, move_position_during_settle, change_map_during_settle;
    unsigned identity_reads, inject_flags_identity_read;
    uint64_t inject_identity_flags;
    uint32_t inject_identity_extra_flags;
    uint32_t mapID;
    unsigned position_writes;
    unsigned speed_writes, run_writes, flight_speed_writes, climb_writes, fly_writes;
} HWTestTarget;
static HWTestTarget *test_target;
#define HW_TEST_BASE UINT64_C(0x10000)

static uint32_t fixture_build_number = 70938;
static const HwClientProfile *fixture_profile_override;
static const HwClientProfile *fixture_profile(void) {
    return fixture_profile_override ? fixture_profile_override
        : hw_client_profile_for_build(fixture_build_number);
}

/* Existing lifecycle cases describe fields in the original fixture layout.
 * Translate them to the selected profile so the complete suite can also run
 * against deliberately shifted layouts and catch stale production offsets. */
static size_t fixture_offset(size_t legacy) {
    const HwClientProfile *p = fixture_profile();
    if (!p) return legacy;
    if (legacy >= 0x238 && legacy < 0x260) return p->rowOffset + legacy - 0x238;
    if (legacy >= 0x190 && legacy < 0x198) return p->flagsOffset + legacy - 0x190;
    if (legacy >= 0x20 && legacy < 0x2c) return p->positionOffset + legacy - 0x20;
    if (legacy >= 0x10 && legacy < 0x20) return p->parentGUIDOffset + legacy - 0x10;
    switch (legacy) {
        case 0x34: return p->pitchOffset;
        case 0x1a8: return p->pitchSnapshotOffset;
        case 0x234: return p->cachedSpeedOffset;
        case 0x2ec: return p->climbOffset;
        case 0x378: return p->collisionFlagsOffset;
        case 0x520: return 0x500 + p->splineFlagsOffset;
        default: return legacy;
    }
}
#endif

static void clear_candidates(HWEngine *e) {
    if (e->candidates) {
        memset(e->candidates, 0, HW_MAX_CANDIDATES * sizeof(*e->candidates));
        free(e->candidates);
    }
    e->candidates = NULL;
    e->candidate_count = 0;
    e->calibration_stage = 0;
    e->first_x = e->first_y = 0;
}

static bool valid_position(float x, float y) {
    return isfinite(x) && isfinite(y) && fabsf(x) <= 1000000.0f && fabsf(y) <= 1000000.0f;
}

static bool position_pair_matches(const float pair[2], float x, float y, bool swapped) {
    return isfinite(pair[0]) && isfinite(pair[1])
        && fabsf(pair[0] - (swapped ? y : x)) <= HW_POSITION_TOLERANCE
        && fabsf(pair[1] - (swapped ? x : y)) <= HW_POSITION_TOLERANCE;
}

static bool moved_enough(float x1, float y1, float x2, float y2) {
    double dx = (double)x2 - x1, dy = (double)y2 - y1;
    return dx * dx + dy * dy >= 9.0;
}

static size_t find_position_matches(const unsigned char *bytes, size_t size, int32_t base_offset,
                                   float x, float y, HWPositionMatch matches[HW_MAX_POSITION_MATCHES],
                                   bool *overflow) {
    size_t found = 0;
    *overflow = false;
    for (size_t i = 0; i + 2 * sizeof(float) <= size; i += sizeof(float)) {
        float pair[2];
        memcpy(pair, bytes + i, sizeof(pair));
        for (unsigned order = 0; order < 2; ++order) {
            if (!position_pair_matches(pair, x, y, order != 0)) continue;
            if (found == HW_MAX_POSITION_MATCHES) { *overflow = true; return 0; }
            matches[found++] = (HWPositionMatch){base_offset + (int32_t)i, order != 0};
        }
    }
    return found;
}

static int message(HWEngine *e, const char *format, ...) {
    va_list args;
    va_start(args, format);
    vsnprintf(e->message, sizeof(e->message), hw_engine_translate_format(e->english, format), args);
    va_end(args);
    return 0;
}

static double seconds_now(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts)) return -1.0;
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static uint32_t float_word(float value) {
    uint32_t word;
    memcpy(&word, &value, sizeof(word));
    return word;
}

static float word_float(uint32_t word) {
    float value;
    memcpy(&value, &word, sizeof(value));
    return value;
}

static bool is_wow_executable(const char *path) {
    if (!path) return false;
    const char *name = strrchr(path, '/');
    return name && strcmp(name + 1, "World of Warcraft") == 0;
}

static uint32_t client_build(const char *path) {
    static const char suffix[] = "/Contents/MacOS/World of Warcraft";
    if (!is_wow_executable(path)) return false;
    size_t length = strlen(path), suffix_length = sizeof(suffix) - 1;
    if (length <= suffix_length || strcmp(path + length - suffix_length, suffix)) return false;
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(kCFAllocatorDefault,
        (const UInt8 *)path, (CFIndex)(length - suffix_length), true);
    if (!url) return false;
    CFBundleRef bundle = CFBundleCreate(kCFAllocatorDefault, url);
    CFRelease(url);
    if (!bundle) return false;
    CFTypeRef version = CFBundleGetValueForInfoDictionaryKey(bundle, kCFBundleVersionKey);
    uint32_t build = 0;
    if (version && CFGetTypeID(version) == CFStringGetTypeID()) {
        if (CFEqual(version, CFSTR("1.60.1.70938"))) build = 70938;
        else if (CFEqual(version, CFSTR("1.60.1.70888"))) build = 70888;
        else if (CFEqual(version, CFSTR("12.0.7.68974"))) build = 68974;
    }
    CFRelease(bundle);
    return build;
}

/* A build string alone cannot authorize static offsets. Pin the inspected
 * executable as well; the per-session hash is rechecked before any write. */
static const HwClientProfile *profile_for_binary(uint32_t build, const char *hash) {
    static const struct { uint32_t build; const char *hash; } known[] = {
        {70938, "b656832ec257c63c355734fc52092f56075bc3d0ee9b8832bc33d911eb49f5e3"},
        {70888, "0cd8f4a25e252b0cf0a997c110d28d62c9a5ad9a183281574278ecea7be25130"},
        {70888, "7c5a108c2221a3bcd9351516fea823743e71a4f03c2332ae45ca07910bb51bdf"},
        {68974, "5f637d4b516e01aeac1296d0f941e567330541c8a3273b5d1d21611f15b63d69"},
        /* Firestorm launcher universal client, ARM64 movement profile. */
        {68974, "396ff42bcbf92a1948fda372e7eb1e8dadc7931e215906b0791f318b660219fb"}
    };
    if (!hash) return NULL;
    for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); ++i) {
        if (build != known[i].build || strcmp(hash, known[i].hash)) continue;
        const HwClientProfile *p = hw_client_profile_for_build(build);
        /* Hash admission pins the independently inspected profile. Each effect
         * separately requires its verified layout; different clients need not
         * share offsets or a movement-object identity strategy. */
        if (p && p->build_number == build && p->movementLayoutVerified) return p;
        return NULL;
    }
    return NULL;
}

static bool identity_matches(const HWEngine *e) {
    char path[PROC_PIDPATHINFO_MAXSIZE] = {0};
    struct proc_bsdinfo bsd = {0};
    return e->pid > 1
        && proc_pidpath(e->pid, path, sizeof(path)) > 0
        && strcmp(path, e->executable_path) == 0
        && proc_pidinfo(e->pid, PROC_PIDTBSDINFO, 0, &bsd, sizeof(bsd)) == sizeof(bsd)
        && bsd.pbi_uid == getuid()
        && bsd.pbi_start_tvsec == e->identity.pbi_start_tvsec
        && bsd.pbi_start_tvusec == e->identity.pbi_start_tvusec;
}

static bool file_hash(const char *path, char hex[CC_SHA256_DIGEST_LENGTH * 2 + 1]) {
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return false;
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0
        || (uint64_t)st.st_size > UINT32_MAX) {
        close(fd);
        return false;
    }
    void *bytes = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (bytes == MAP_FAILED) { close(fd); return false; }
    unsigned char digest[CC_SHA256_DIGEST_LENGTH];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    CC_SHA256(bytes, (CC_LONG)st.st_size, digest);
#pragma clang diagnostic pop
    munmap(bytes, (size_t)st.st_size);
    close(fd);
    for (size_t i = 0; i < sizeof(digest); ++i)
        snprintf(hex + 2 * i, 3, "%02x", digest[i]);
    return true;
}

static bool hash_matches(const HWEngine *e) {
    char hex[CC_SHA256_DIGEST_LENGTH * 2 + 1];
    return file_hash(e->executable_path, hex) && strcmp(hex, e->executable_hash) == 0;
}

static bool target_guard(const HWEngine *e, bool verify_hash) {
#ifdef HW_ENGINE_TEST
    if (test_target) return e->attached && test_target->valid && (!verify_hash || !test_target->hash_changed);
#endif
    return e->attached && MACH_PORT_VALID(e->task) && identity_matches(e)
        && (!verify_hash || hash_matches(e));
}

static bool private_region(const HWEngine *e, mach_vm_address_t *address,
                           mach_vm_size_t *size, kern_return_t *result) {
#ifdef HW_ENGINE_TEST
    if (test_target) {
        *result = test_target->valid ? KERN_SUCCESS : KERN_INVALID_ADDRESS;
        if (test_target->valid && *address >= test_target->player.objectContext
            && *address - test_target->player.objectContext < 4096) {
            *address = test_target->player.objectContext; *size = 4096; return true;
        }
        if (!test_target->valid || *address < HW_TEST_BASE || *address >= HW_TEST_BASE + sizeof(test_target->bytes)) return false;
        *address = HW_TEST_BASE; *size = sizeof(test_target->bytes); return true;
    }
#endif
    vm_region_basic_info_data_64_t basic = {0};
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;
    *result = mach_vm_region(e->task, address, size, VM_REGION_BASIC_INFO_64,
                            (vm_region_info_t)&basic, &count, &object);
    if (MACH_PORT_VALID(object)) mach_port_deallocate(mach_task_self(), object);
    if (*result != KERN_SUCCESS || basic.shared
        || (basic.protection & (VM_PROT_READ | VM_PROT_WRITE)) != (VM_PROT_READ | VM_PROT_WRITE)
        || (basic.protection & VM_PROT_EXECUTE)) return false;
    mach_vm_address_t ext_address = *address;
    mach_vm_size_t ext_size = 0;
    vm_region_extended_info_data_t ext = {0};
    count = VM_REGION_EXTENDED_INFO_COUNT;
    object = MACH_PORT_NULL;
    kern_return_t kr = mach_vm_region(e->task, &ext_address, &ext_size,
        VM_REGION_EXTENDED_INFO, (vm_region_info_t)&ext, &count, &object);
    if (MACH_PORT_VALID(object)) mach_port_deallocate(mach_task_self(), object);
    return kr == KERN_SUCCESS && ext_address == *address && ext_size == *size
        && !ext.external_pager
        && (ext.share_mode == SM_PRIVATE || ext.share_mode == SM_PRIVATE_ALIASED || ext.share_mode == SM_COW)
        && ext.user_tag != VM_MEMORY_IOKIT && ext.user_tag != VM_MEMORY_IOSURFACE
        && ext.user_tag != VM_MEMORY_IOACCELERATOR
        && ext.user_tag != VM_MEMORY_COREGRAPHICS_SHARED
        && ext.user_tag != VM_MEMORY_COREGRAPHICS_FRAMEBUFFERS;
}

static bool same_region(const HWEngine *e, HWLocation location) {
    mach_vm_address_t address = location.region;
    mach_vm_size_t size = 0;
    kern_return_t kr;
    return private_region(e, &address, &size, &kr)
        && address == location.region && size == location.size
        && location.speed >= address + sizeof(uint32_t)
        && size >= HW_ROW_BYTES
        && location.speed - sizeof(uint32_t) - address <= size - HW_ROW_BYTES;
}

static bool read_exact(const HWEngine *e, mach_vm_address_t address, size_t size, void *out) {
#ifdef HW_ENGINE_TEST
    if (test_target) {
        if (test_target->valid && address == test_target->player.objectContext + e->profile->contextMapOffset
            && size == sizeof(test_target->mapID)) {
            memcpy(out, &test_target->mapID, size); return true;
        }
        if (!test_target->valid || address < HW_TEST_BASE || size > sizeof(test_target->bytes)
            || address - HW_TEST_BASE > sizeof(test_target->bytes) - size) return false;
        memcpy(out, test_target->bytes + address - HW_TEST_BASE, size);
        if (address == HW_TEST_BASE + e->profile->positionOffset && size == 3 * sizeof(float)
            && test_target->change_map_on_position_read) {
            test_target->change_map_on_position_read = false;
            ++test_target->mapID;
        }
        return true;
    }
#endif
    mach_vm_size_t got = 0;
    return mach_vm_read_overwrite(e->task, address, size,
            (mach_vm_address_t)(uintptr_t)out, &got) == KERN_SUCCESS && got == size;
}

static bool read_row(const HWEngine *e, HWLocation location, uint32_t row[10]) {
    return same_region(e, location)
        && read_exact(e, location.speed - sizeof(uint32_t), HW_ROW_BYTES, row);
}

static bool row_anchors_match(const uint32_t actual[10], const uint32_t expected[10]) {
    for (size_t i = 0; i < 10; ++i)
        if (i != 1 && i != 6 && actual[i] != expected[i]) return false;
    return true;
}

static bool row_matches(const uint32_t actual[10], const uint32_t expected[10],
                        uint32_t run, uint32_t flight) {
    return row_anchors_match(actual, expected) && actual[1] == run && actual[6] == flight;
}

static bool speed_state_matches(const HWEngine *e, const uint32_t row[10]) {
    return row_matches(row, e->row,
        e->active ? e->speed_words[HW_SPEED_RUN].own : e->speed_words[HW_SPEED_RUN].original,
        e->active ? e->speed_words[HW_SPEED_FLIGHT].own : e->speed_words[HW_SPEED_FLIGHT].original);
}

static bool player_generation_matches(const Hw70938Player *a, const Hw70938Player *b) {
    return a->slide == b->slide && a->player == b->player && a->movement == b->movement
        && a->objectContext == b->objectContext && a->vtable == b->vtable
        && !memcmp(a->activeGUID, b->activeGUID, sizeof(a->activeGUID));
}

/* World metadata can be recreated while the current physical owner survives.
 * Its existing owned fields must be restored, rather than abandoned, through
 * the newly verified metadata. A changed allocation or GUID is a new owner. */
static bool player_storage_matches(const Hw70938Player *a, const Hw70938Player *b) {
    return a->slide == b->slide && a->player == b->player && a->movement == b->movement
        && a->vtable == b->vtable
        && !memcmp(a->activeGUID, b->activeGUID, sizeof(a->activeGUID));
}

static bool current_player(const HWEngine *e, Hw70938Player *current) {
#ifdef HW_ENGINE_TEST
    if (test_target) {
        if (!test_target->valid || test_target->unstable) return false;
        ++test_target->identity_reads;
        if (test_target->change_context_identity_read == test_target->identity_reads)
            test_target->player.objectContext += 0x1000;
        if (test_target->inject_flags_identity_read == test_target->identity_reads) {
            uint64_t flags;
            memcpy(&flags, test_target->bytes + fixture_offset(0x190), sizeof(flags));
            flags |= test_target->inject_identity_flags;
            memcpy(test_target->bytes + e->profile->flagsOffset, &flags, sizeof(flags));
            if (e->profile->flagsExtraOffset) {
                uint32_t extra;
                memcpy(&extra, test_target->bytes + e->profile->flagsExtraOffset, sizeof(extra));
                extra |= test_target->inject_identity_extra_flags;
                memcpy(test_target->bytes + e->profile->flagsExtraOffset, &extra, sizeof(extra));
            }
        }
        *current = test_target->player;
        memcpy(current->speedRow, test_target->bytes + fixture_offset(0x238), sizeof(current->speedRow));
        memcpy(&current->scalar2ec, test_target->bytes + fixture_offset(0x2ec), sizeof(current->scalar2ec));
        memcpy(&current->movementFlags190, test_target->bytes + e->profile->flagsOffset, sizeof(current->movementFlags190));
        current->movementFlagsExtra = 0;
        if (e->profile->flagsExtraOffset)
            memcpy(&current->movementFlagsExtra, test_target->bytes + e->profile->flagsExtraOffset, sizeof(current->movementFlagsExtra));
        return e->player_bound;
    }
#endif
    return e->player_bound && e->profile
        && hw_client_identity_at_slide(e->task, e->pid, e->player.slide, e->profile, current);
}

static bool bound_player(const HWEngine *e, Hw70938Player *current) {
    return current_player(e, current) && player_generation_matches(&e->player, current);
}

static bool bound_identity_matches(const HWEngine *e) {
    Hw70938Player current;
    return !e->player_bound || bound_player(e, &current);
}

typedef struct {
    bool known;
    uint32_t map;
    uint64_t parent[2];
} HWWorldScope;

static bool world_scope(const HWEngine *e, const Hw70938Player *player, HWWorldScope *out) {
    memset(out, 0, sizeof(*out));
    if (!e->profile || !e->profile->positionLayoutVerified) return true;
    if (player->objectContext > UINT64_MAX - e->profile->contextMapOffset
        || player->movement > UINT64_MAX - e->profile->parentGUIDOffset
        || !read_exact(e, player->objectContext + e->profile->contextMapOffset,
                       sizeof(out->map), &out->map) || out->map > 100000
        || !read_exact(e, player->movement + e->profile->parentGUIDOffset,
                       sizeof(out->parent), out->parent)) return false;
    out->known = true;
    return true;
}

static bool world_scope_matches(const HWWorldScope *a, const HWWorldScope *b) {
    return a->known == b->known && (!a->known
        || (a->map == b->map && !memcmp(a->parent, b->parent, sizeof(a->parent))));
}

static bool observed_scope_matches(const HWEngine *e, const HWWorldScope *scope) {
    return !scope->known || (e->observed_world_scope && scope->map == e->observed_map
        && !memcmp(scope->parent, e->observed_parent, sizeof(scope->parent)));
}

static void observe_world_scope(HWEngine *e, const HWWorldScope *scope) {
    e->observed_world_scope = scope->known;
    e->observed_map = scope->map;
    memcpy(e->observed_parent, scope->parent, sizeof(scope->parent));
}

static bool context_pair_matches(const HWEngine *e, uint32_t run, uint32_t flight, bool hash) {
    uint32_t row[10];
    return e->ready && target_guard(e, hash) && bound_identity_matches(e) && read_row(e, e->location, row)
        && row_matches(row, e->row, run, flight);
}

static bool context_matches(const HWEngine *e, bool hash) {
    uint32_t row[10];
    return e->ready && target_guard(e, hash) && bound_identity_matches(e) && read_row(e, e->location, row)
        && speed_state_matches(e, row);
}

typedef enum {
    HW_POSITION_OK, HW_POSITION_UNKNOWN, HW_POSITION_UNSUPPORTED,
    HW_POSITION_CHANGED, HW_POSITION_PARENT, HW_POSITION_INVALID
} HWPositionResult;

typedef struct {
    HWPosition position;
    uint64_t flags;
    uint32_t speed_word, extra_flags;
    bool spline_known, spline_active, motion_stable;
} HWPositionObservation;

static bool advanced_flying(const HWEngine *e, uint64_t flags, uint32_t extra) {
    return e->profile && ((flags & e->profile->advancedFlyingMask)
        || (extra & e->profile->advancedFlyingExtraMask));
}

static bool player_advanced_flying(const HWEngine *e, const HwClientPlayer *player) {
    return advanced_flying(e, player->movementFlags190, player->movementFlagsExtra);
}

static bool read_extra_flags(const HWEngine *e, uint64_t movement, uint32_t *out) {
    *out = 0;
    if (!e->profile) return false;
    if (!e->profile->advancedFlyingExtraMask) return true;
    return e->profile->flagsExtraOffset && movement <= UINT64_MAX - e->profile->flagsExtraOffset
        && read_exact(e, movement + e->profile->flagsExtraOffset, sizeof(*out), out);
}

static void invalidate_position_scope(HWEngine *e) {
    if (e->position_scope_valid || e->teleport_ready) {
        if (e->position_generation != UINT64_MAX) ++e->position_generation;
    }
    e->position_scope_valid = e->teleport_ready = false;
    e->position_missing_ticks = 0;
}

static bool field_span(const HWEngine *e, uint64_t address, size_t bytes,
                       bool movement_allocation) {
    mach_vm_address_t region = movement_allocation ? e->location.region : address;
    mach_vm_size_t size = 0;
    kern_return_t result;
    return private_region(e, &region, &size, &result) && size >= bytes && region <= address
        && address - region <= size - bytes
        && (!movement_allocation || (region == e->location.region && size == e->location.size));
}

static bool position_values_valid(const HWPosition *position, float xy_bound, float z_bound) {
    return isfinite(position->x) && isfinite(position->y) && isfinite(position->z)
        && fabsf(position->x) <= xy_bound && fabsf(position->y) <= xy_bound
        && fabsf(position->z) <= z_bound;
}

static bool read_spline_state(const HWEngine *e, uint64_t movement, uint64_t *pointer, bool *active) {
    *pointer = 0; *active = false;
    if (!read_exact(e, movement + e->profile->splineOffset, sizeof(*pointer), pointer)) return false;
    if (!*pointer) return true;
    uint32_t flags = 0;
    uint32_t offset = e->profile->splineFlagsOffset;
    if (!e->profile->splineInactiveMask || *pointer > UINT64_MAX - offset
        || !field_span(e, *pointer + offset, sizeof(flags), false)
        || !read_exact(e, *pointer + offset, sizeof(flags), &flags)) return false;
    *active = !(flags & e->profile->splineInactiveMask);
    return true;
}

/* Verified native world getters return the profile's position field directly
 * only when the transform's parent GUID is zero. The context map getter
 * supplies the actual map ID; zero is valid, not a missing sentinel. */
static HWPositionResult observe_position(const HWEngine *e, HWPositionObservation *out) {
    memset(out, 0, sizeof(*out));
    const HwClientProfile *profile = e->profile;
    if (!profile || !profile->positionLayoutVerified || !e->player_bound)
        return HW_POSITION_UNSUPPORTED;
    Hw70938Player before = {0}, after = {0};
    if (!target_guard(e, false) || !current_player(e, &before)) return HW_POSITION_UNKNOWN;
    if (!player_generation_matches(&e->player, &before)) return HW_POSITION_CHANGED;
    uint64_t vector = before.movement + profile->positionOffset;
    uint64_t parent = before.movement + profile->parentGUIDOffset;
    uint64_t map_address = before.objectContext + profile->contextMapOffset;
    uint64_t parent_guid[2] = {0}, parent_after[2] = {0};
    uint32_t map_after = 0;
    float xyz[3];
    if (vector < before.movement || parent < before.movement || map_address < before.objectContext
        || !field_span(e, vector, sizeof(xyz), true)
        || !field_span(e, parent, sizeof(parent_guid), true)
        || !field_span(e, map_address, sizeof(out->position.mapID), false)
        || !read_exact(e, map_address, sizeof(out->position.mapID), &out->position.mapID)
        || !read_exact(e, parent, sizeof(parent_guid), parent_guid)
        || !read_exact(e, vector, sizeof(xyz), xyz)
        || !read_exact(e, before.movement + profile->flagsOffset, sizeof(out->flags), &out->flags)
        || !read_exact(e, before.movement + profile->cachedSpeedOffset, sizeof(out->speed_word), &out->speed_word)
        || !read_extra_flags(e, before.movement, &out->extra_flags))
        return HW_POSITION_UNKNOWN;
    out->position.x = xyz[0]; out->position.y = xyz[1]; out->position.z = xyz[2];
    uint64_t spline = 0;
    out->spline_known = read_spline_state(e, before.movement, &spline, &out->spline_active);
    uint64_t flags_before = out->flags;
    uint32_t speed_before = out->speed_word, extra_before = out->extra_flags;
    bool spline_known_before = out->spline_known, spline_active_before = out->spline_active;
    if (!read_exact(e, parent, sizeof(parent_after), parent_after)
        || !read_exact(e, map_address, sizeof(map_after), &map_after)
        || !target_guard(e, false) || !current_player(e, &after)) return HW_POSITION_UNKNOWN;
    if (!player_generation_matches(&before, &after) || out->position.mapID != map_after)
        return HW_POSITION_CHANGED;
    /* The final identity read may span a native movement update. Use its
     * newer flags, then refresh all eligibility data and XYZ near the end of
     * this observation instead of accepting an earlier idle sample. */
    out->flags = after.movementFlags190;
    uint64_t spline_after = 0;
    if (!read_exact(e, vector, sizeof(xyz), xyz)
        || !read_exact(e, map_address, sizeof(map_after), &map_after)
        || !read_exact(e, parent, sizeof(parent_after), parent_after)
        || !read_exact(e, before.movement + profile->flagsOffset, sizeof(out->flags), &out->flags)
        || !read_exact(e, before.movement + profile->cachedSpeedOffset, sizeof(out->speed_word), &out->speed_word)
        || !read_extra_flags(e, before.movement, &out->extra_flags))
        return HW_POSITION_UNKNOWN;
    out->spline_known = read_spline_state(e, before.movement, &spline_after, &out->spline_active);
    if (out->position.mapID != map_after) return HW_POSITION_CHANGED;
    out->position.x = xyz[0]; out->position.y = xyz[1]; out->position.z = xyz[2];
    uint64_t eligibility = profile->positionInputMask | profile->positionForbiddenMask
        | profile->touchingGroundMask | HW_FLYING | profile->advancedFlyingMask;
    bool speeds_same = speed_before == out->speed_word
        || (!(speed_before & 0x7fffffffu) && !(out->speed_word & 0x7fffffffu));
    out->motion_stable = !(((flags_before ^ after.movementFlags190)
        | (after.movementFlags190 ^ out->flags)) & eligibility)
        && !(((extra_before ^ after.movementFlagsExtra) | (after.movementFlagsExtra ^ out->extra_flags))
            & profile->advancedFlyingExtraMask) && speeds_same
        && spline_known_before == out->spline_known && spline_active_before == out->spline_active
        && spline == spline_after;
    if (parent_guid[0] || parent_guid[1] || parent_after[0] || parent_after[1]) return HW_POSITION_PARENT;
    if (!position_values_valid(&out->position, 17066.667f, FLT_MAX)) return HW_POSITION_INVALID;
    return HW_POSITION_OK;
}

static bool position_motion_idle(const HWEngine *e, const HWPositionObservation *current) {
    return e->profile && current->motion_stable
        && !(current->flags & (e->profile->positionInputMask | e->profile->positionForbiddenMask))
        && !advanced_flying(e, current->flags, current->extra_flags)
        && (current->flags & (e->profile->touchingGroundMask | HW_FLYING))
        && !(current->speed_word & 0x7fffffffu)
        && current->spline_known && !current->spline_active;
}

static void refresh_position_scope_tick(HWEngine *e) {
    if (!e->position_scope_valid) return;
    HWPositionObservation current;
    HWPositionResult result = observe_position(e, &current);
    if (result == HW_POSITION_UNKNOWN) {
        e->teleport_ready = false;
        if (++e->position_missing_ticks >= 3) invalidate_position_scope(e);
        return;
    }
    e->position_missing_ticks = 0;
    if (result == HW_POSITION_CHANGED
        || ((result == HW_POSITION_OK || result == HW_POSITION_PARENT || result == HW_POSITION_INVALID)
            && current.position.mapID != e->position_map)) {
        invalidate_position_scope(e);
        return;
    }
    e->teleport_ready = result == HW_POSITION_OK && position_motion_idle(e, &current)
        && !hw_engine_has_pending_restore(e) && !atomic_load(&e->cancelled);
}

int hw_engine_read_position(HWEngine *e, HWPosition *out) {
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (!e) return 0;
    e->teleport_ready = false;
    if (atomic_load(&e->cancelled)) return message(e, "Чтение координат отменено.");
    HWPositionObservation current;
    HWPositionResult result = observe_position(e, &current);
    if (result == HW_POSITION_CHANGED) invalidate_position_scope(e);
    if (result != HW_POSITION_OK)
        return message(e, result == HW_POSITION_PARENT ? "Сначала сойди с транспорта: нужны мировые координаты персонажа."
            : result == HW_POSITION_UNSUPPORTED ? "Сначала подключись и определи персонажа в поддерживаемом клиенте."
            : result == HW_POSITION_CHANGED ? "Мир или персонаж изменился. Повтори поиск и чтение координат."
            : "Не удалось подтвердить мировые координаты. Остановись и повтори чтение.");
    if (!e->position_scope_valid || e->position_map != current.position.mapID) {
        if (e->position_generation == UINT64_MAX) return message(e, "Обнови подключение перед чтением координат.");
        ++e->position_generation;
        e->position_scope_valid = true;
        e->position_map = current.position.mapID;
    }
    e->position_missing_ticks = 0;
    current.position.generation = e->position_generation;
    *out = current.position;
    e->teleport_ready = position_motion_idle(e, &current) && !hw_engine_has_pending_restore(e);
    message(e, "Координаты прочитаны: X %.3f · Y %.3f · Z %.3f · карта %u.",
        (double)out->x, (double)out->y, (double)out->z, out->mapID);
    return 1;
}

int hw_engine_is_teleport_ready(const HWEngine *e) {
    return e && e->attached && e->player_bound && e->position_scope_valid && e->teleport_ready
        && !hw_engine_has_pending_restore(e) && !atomic_load(&e->cancelled);
}

uint64_t hw_engine_position_generation(const HWEngine *e) { return e ? e->position_generation : 0; }

static bool position_scope_matches(HWEngine *e, const HWPosition *target,
                                    const HWPositionObservation *current) {
    if (current->position.mapID != e->position_map) invalidate_position_scope(e);
    return e->position_scope_valid && target->generation != 0
        && target->generation == e->position_generation
        && target->mapID == e->position_map && target->mapID == current->position.mapID;
}

static bool same_xyz(const HWPosition *a, const HWPosition *b) {
    return float_word(a->x) == float_word(b->x) && float_word(a->y) == float_word(b->y)
        && float_word(a->z) == float_word(b->z);
}

static bool write_position_once(const HWEngine *e, const HWPosition *target) {
    float xyz[3] = {target->x, target->y, target->z};
#ifdef HW_ENGINE_TEST
    if (test_target) {
        ++test_target->position_writes;
        if (test_target->fail_position_write) return false;
        if (test_target->partial_position_write) {
            memcpy(test_target->bytes + fixture_offset(0x20), xyz, sizeof(float)); return false;
        }
        memcpy(test_target->bytes + fixture_offset(0x20), xyz, sizeof(xyz));
        if (test_target->fail_position_readback) test_target->unstable = true;
        if (test_target->move_after_position_write) {
            xyz[0] += 0.5f;
            memcpy(test_target->bytes + fixture_offset(0x20), xyz, sizeof(xyz));
        }
        return true;
    }
#endif
    return mach_vm_write(e->task, e->player.movement + e->profile->positionOffset,
        (vm_offset_t)(uintptr_t)xyz, sizeof(xyz)) == KERN_SUCCESS;
}

int hw_engine_teleport(HWEngine *e, const HWPosition *target) {
    if (!e) return 0;
    if (!target || !position_values_valid(target, 17000.0f, 17000.0f))
        return message(e, "Введи конечные X, Y и Z в пределах от −17000 до 17000.");
    if (atomic_load(&e->cancelled)) return message(e, "Телепорт отменён.");
    if (!e->position_scope_valid || !e->player_bound || !e->profile
        || !e->profile->positionLayoutVerified || hw_engine_has_pending_restore(e))
        return message(e, "Сначала считай позицию текущего персонажа и заверши возврат настроек движения.");
    HWPositionObservation before, settled, after;
    HWPositionResult result = observe_position(e, &before);
    if (result == HW_POSITION_CHANGED) invalidate_position_scope(e);
    if (result != HW_POSITION_OK || !position_scope_matches(e, target, &before)) {
        e->teleport_ready = false;
        return message(e, "Карта, персонаж или точка изменились. Считай текущую позицию заново.");
    }
    if (!position_motion_idle(e, &before)) {
        e->teleport_ready = false;
        return message(e, "Остановись и отпусти кнопки движения. Нужна неподвижность на земле или в обычном полёте, без транспорта и активного маршрута.");
    }
    struct timespec settle = {.tv_sec = 0, .tv_nsec = 100000000L};
    nanosleep(&settle, NULL);
#ifdef HW_ENGINE_TEST
    if (test_target) {
        if (test_target->cancel_position_after_settle) atomic_store(&e->cancelled, true);
        if (test_target->change_map_during_settle) ++test_target->mapID;
        if (test_target->move_position_during_settle) {
            float moved;
            memcpy(&moved, test_target->bytes + fixture_offset(0x20), sizeof(moved));
            moved += 0.25f;
            memcpy(test_target->bytes + fixture_offset(0x20), &moved, sizeof(moved));
        }
    }
#endif
    if (atomic_load(&e->cancelled)) return message(e, "Телепорт отменён.");
    /* Recheck the executable before the last fresh observation, so hashing
     * cannot leave an old position/flags sample directly before the write. */
    if (!target_guard(e, true)) return message(e, "Клиент изменился. Телепорт не выполнен.");
    result = observe_position(e, &settled);
    if (result == HW_POSITION_CHANGED) invalidate_position_scope(e);
    if (result != HW_POSITION_OK || !position_scope_matches(e, target, &settled)
        || !position_motion_idle(e, &settled) || !same_xyz(&before.position, &settled.position)
        || atomic_load(&e->cancelled)) {
        e->teleport_ready = false;
        return message(e, "Положение или мир изменились во время проверки. Телепорт не выполнен; остановись и считай позицию заново.");
    }
    /* This is the only position write in the operation. No rollback, retry,
     * or shutdown restoration may send the character back after moving. */
    bool written = write_position_once(e, target);
    result = observe_position(e, &after);
    if (result == HW_POSITION_CHANGED) invalidate_position_scope(e);
    if (result != HW_POSITION_OK || !position_scope_matches(e, target, &after)) {
        e->teleport_ready = false;
        return message(e, "Не удалось подтвердить результат записи координат. Повторной записи не было; считай текущую позицию.");
    }
    e->teleport_ready = position_motion_idle(e, &after);
    if (!written || !same_xyz(target, &after.position))
        return message(e, "Переход не подтверждён. Сейчас X %.3f · Y %.3f · Z %.3f. Повторной записи и возврата не было.",
            (double)after.position.x, (double)after.position.y, (double)after.position.z);
    message(e, "Координаты изменены: X %.3f · Y %.3f · Z %.3f. Сделай шаг, чтобы клиент обновил положение.",
        (double)target->x, (double)target->y, (double)target->z);
    return 1;
}

/* The scalar belongs to the same derived collision movement object as the
 * speed table. This checks its allocation independently of the table's span. */
static bool climb_span_matches(const HWEngine *e) {
    if (!e->profile || !e->profile->climbLayoutVerified || !e->player_bound
        || e->player.movement > UINT64_MAX - e->profile->climbOffset) return false;
    mach_vm_address_t address = e->location.region;
    mach_vm_size_t size = 0;
    kern_return_t kr;
    uint64_t scalar = e->player.movement + e->profile->climbOffset;
    return private_region(e, &address, &size, &kr) && address == e->location.region
        && size == e->location.size && size >= sizeof(uint32_t)
        && scalar >= address && scalar - address <= size - sizeof(uint32_t);
}

static bool fly_span_matches(const HWEngine *e) {
    if (!e->profile || !e->profile->flyLayoutVerified || !e->player_bound
        || e->player.movement > UINT64_MAX - e->profile->flagsOffset) return false;
    mach_vm_address_t address = e->location.region;
    mach_vm_size_t size = 0;
    kern_return_t kr;
    uint64_t flags = e->player.movement + e->profile->flagsOffset;
    return private_region(e, &address, &size, &kr) && address == e->location.region
        && size == e->location.size && size >= sizeof(uint64_t)
        && flags >= address && flags - address <= size - sizeof(uint64_t);
}

static bool fly_context(const HWEngine *e, bool hash, Hw70938Player *current) {
    return target_guard(e, hash) && fly_span_matches(e) && bound_player(e, current)
        && e->profile && current->preferredVtable == e->profile->movementVtable;
}

static bool write_fly_flags(const HWEngine *e, uint64_t flags) {
    /* Only the permission byte is written. Preserve its seven unrelated bits
     * from the latest snapshot; never replace a captured movement flag word. */
    if (!e->profile || !e->profile->flyLayoutVerified) return false;
    uint64_t address = e->player.movement + e->profile->flagsOffset + 2u;
    uint8_t byte;
    if (!read_exact(e, address, sizeof(byte), &byte)) return false;
    byte = (flags & HW_CAN_FLY) ? (uint8_t)(byte | 0x80u) : (uint8_t)(byte & 0x7fu);
#ifdef HW_ENGINE_TEST
    if (test_target) {
        ++test_target->fly_writes;
        if (test_target->fail_fly_write) return false;
        memcpy(test_target->bytes + fixture_offset(0x192), &byte, sizeof(byte));
        if (test_target->fail_fly_readback) {
            test_target->fail_fly_readback = false;
            test_target->unstable = true;
        }
        return true;
    }
#endif
    return mach_vm_write(e->task, address,
        (vm_offset_t)(uintptr_t)&byte, sizeof(byte)) == KERN_SUCCESS;
}

/* Speed is independent: restoring climb must not overwrite or depend on an
 * externally changed run/flight word. The other eight row words and geometry retain
 * the exact captured context. No collision-mode bits are changed. */
static bool climb_data_matches(const HWEngine *e, const Hw70938Player *current) {
    return e->profile && current->preferredVtable == e->profile->movementVtable
        && e->profile->climbLayoutVerified && e->profile->climbGateMask
        && (current->flags378 & e->profile->climbGateMask)
        && row_anchors_match(current->speedRow, e->row)
        && float_word(current->radius2e4) == float_word(e->player.radius2e4)
        && float_word(current->modelScale170) == float_word(e->player.modelScale170);
}

static bool climb_context(const HWEngine *e, bool hash, Hw70938Player *current) {
    return target_guard(e, hash) && climb_span_matches(e) && bound_player(e, current)
        && climb_data_matches(e, current);
}

static bool write_climb_word(const HWEngine *e, uint32_t word) {
    if (!e->profile || !e->profile->climbLayoutVerified) return false;
#ifdef HW_ENGINE_TEST
    if (test_target) {
        ++test_target->climb_writes;
        if (test_target->fail_climb_write) return false;
        memcpy(test_target->bytes + fixture_offset(0x2ec), &word, sizeof(word)); return true;
    }
#endif
    return mach_vm_write(e->task, e->player.movement + e->profile->climbOffset,
        (vm_offset_t)(uintptr_t)&word, sizeof(word)) == KERN_SUCCESS;
}

static bool write_speed_word(const HWEngine *e, size_t index, uint32_t word) {
    if (index >= HW_SPEED_WORD_COUNT) return false;
    size_t offset = (speed_row_indices[index] - 1) * sizeof(uint32_t);
#ifdef HW_ENGINE_TEST
    if (test_target) {
        ++test_target->speed_writes;
        if (index == HW_SPEED_RUN) {
            ++test_target->run_writes;
            if (test_target->fail_speed_write) return false;
        } else {
            ++test_target->flight_speed_writes;
            if (test_target->fail_flight_speed_write) return false;
        }
        memcpy(test_target->bytes + fixture_offset(0x23c) + offset, &word, sizeof(word));
        bool *fail_readback = index == HW_SPEED_RUN
            ? &test_target->fail_run_readback : &test_target->fail_flight_speed_readback;
        if (*fail_readback) { *fail_readback = false; test_target->unstable = true; }
        return true;
    }
#endif
    return mach_vm_write(e->task, e->location.speed + offset, (vm_offset_t)(uintptr_t)&word,
                         sizeof(word)) == KERN_SUCCESS;
}

typedef enum {
    HW_RESTORE_UNKNOWN,
    HW_RESTORE_ALREADY_ORIGINAL,
    HW_RESTORE_OWN_WORD,
    HW_RESTORE_EXTERNAL_WORD
} HWRestoreAction;

/* During an active factor change either our previous word or our attempted
 * new word may remain after an error. Both remain owned until readback commits
 * the new word. A changed neighboring word makes either value untrusted. */
static HWRestoreAction restoration_action(uint32_t actual, const HWSpeedWord *word) {
    if (actual == word->original) return HW_RESTORE_ALREADY_ORIGINAL;
    if (actual == word->own || (word->pending_previous && actual == word->previous))
        return HW_RESTORE_OWN_WORD;
    return HW_RESTORE_EXTERNAL_WORD;
}

static void clear_speed_word(HWSpeedWord *word) {
    word->owns = word->pending_previous = false;
    word->previous = 0;
    word->own = word->original;
}

static void sync_speed_ownership(HWEngine *e) {
    e->owns_write = false;
    for (size_t index = 0; index < HW_SPEED_WORD_COUNT; ++index)
        e->owns_write |= e->speed_words[index].owns;
}

static void observe_speeds(HWEngine *e, const uint32_t row[10]) {
    e->current_speed = word_float(row[1]);
    e->current_flight_speed = word_float(row[6]);
}

static void restored_state(HWEngine *e) {
    e->active = false;
    for (size_t index = 0; index < HW_SPEED_WORD_COUNT; ++index) clear_speed_word(&e->speed_words[index]);
    sync_speed_ownership(e);
    e->multiplier = 1;
    e->current_speed = word_float(e->speed_words[HW_SPEED_RUN].original);
    e->current_flight_speed = word_float(e->speed_words[HW_SPEED_FLIGHT].original);
}

/* Cleanup may undo only our exact word in the same verified process, file,
 * allocation and ten-word context. Unknown values are not overwritten. */
typedef enum {
    HW_CLEAN_UNCONFIRMED,
    HW_CLEAN_ORIGINAL,
    HW_CLEAN_EXTERNAL,
    HW_CLEAN_ENDED,
    HW_CLEAN_NONE,
    HW_CLEAN_WAIT_LANDING
} HWCleanupResult;

static bool original_process_ended(const HWEngine *e) {
#ifdef HW_ENGINE_TEST
    if (test_target) { (void)e; return test_target->ended; }
#endif
    struct proc_bsdinfo bsd = {0};
    if (proc_pidinfo(e->pid, PROC_PIDTBSDINFO, 0, &bsd, sizeof(bsd)) == sizeof(bsd)) {
        if (bsd.pbi_start_tvsec != e->identity.pbi_start_tvsec
            || bsd.pbi_start_tvusec != e->identity.pbi_start_tvusec) return true;
        char path[PROC_PIDPATHINFO_MAXSIZE] = {0};
        if (proc_pidpath(e->pid, path, sizeof(path)) > 0 && strcmp(path, e->executable_path)) return true;
        return false;
    }
    errno = 0;
    return kill(e->pid, 0) < 0 && errno == ESRCH;
}

static HWCleanupResult restore_owned(HWEngine *e) {
    if (!e->owns_write) return HW_CLEAN_NONE;
    e->active = false;
    e->multiplier = 1;
    if (original_process_ended(e)) {
        restored_state(e);
        e->ready = false;
        return HW_CLEAN_ENDED;
    }
    uint32_t row[10];
    if (!e->location.speed || !target_guard(e, true) || !bound_identity_matches(e)
        || !read_row(e, e->location, row))
        return HW_CLEAN_UNCONFIRMED;
    if (!row_anchors_match(row, e->row)) {
        e->speed_external = true;
        e->ready = false;
    }
    /* Each scalar has independent ownership. A failed restore or a foreign
     * value in one scalar must not prevent cleanup of the other scalar. */
    for (size_t index = 0; index < HW_SPEED_WORD_COUNT; ++index) {
        HWSpeedWord *word = &e->speed_words[index];
        if (!word->owns) continue;
        if (!target_guard(e, false) || !bound_identity_matches(e)
            || !read_row(e, e->location, row)) continue;
        observe_speeds(e, row);
        HWRestoreAction action = restoration_action(row[speed_row_indices[index]], word);
        if (action == HW_RESTORE_ALREADY_ORIGINAL) { clear_speed_word(word); continue; }
        if (action == HW_RESTORE_EXTERNAL_WORD) {
            e->speed_external = true;
            e->ready = false;
            clear_speed_word(word);
            continue;
        }
        /* Changed neighbors can prove neither the old write geometry nor a
         * baseline. They cannot, however, keep a vanished word owned forever.
         * The original/foreign cases above are observational and never write. */
        if (!row_anchors_match(row, e->row)) continue;
        /* Readback, rather than the write result alone, decides ownership:
         * even an error may have left the original value in remote memory. */
        (void)write_speed_word(e, index, word->original);
        if (!target_guard(e, false) || !bound_identity_matches(e)
            || !read_row(e, e->location, row)) continue;
        observe_speeds(e, row);
        action = restoration_action(row[speed_row_indices[index]], word);
        if (action == HW_RESTORE_ALREADY_ORIGINAL) clear_speed_word(word);
        else if (action == HW_RESTORE_EXTERNAL_WORD) {
            e->speed_external = true;
            e->ready = false;
            clear_speed_word(word);
        }
    }
    sync_speed_ownership(e);
    if (e->owns_write) return HW_CLEAN_UNCONFIRMED;
    return e->speed_external ? HW_CLEAN_EXTERNAL : HW_CLEAN_ORIGINAL;
}

static void climb_restored_state(HWEngine *e) {
    e->climb_active = false;
    e->climb_owns_write = false;
    e->climb_own = e->climb_original;
}

static HWCleanupResult restore_climb_owned(HWEngine *e) {
    if (!e->climb_owns_write) return HW_CLEAN_NONE;
    if (original_process_ended(e)) {
        climb_restored_state(e);
        e->climb_ready = false;
        return HW_CLEAN_ENDED;
    }
    Hw70938Player current;
    /* First recognize an already restored or externally replaced word using
     * identity alone. Model changes may invalidate the write geometry while
     * the game has already discarded our value. */
    if (!target_guard(e, true) || !climb_span_matches(e) || !bound_player(e, &current))
        return HW_CLEAN_UNCONFIRMED;
    uint32_t word = float_word(current.scalar2ec);
    if (word == e->climb_original) {
        climb_restored_state(e);
        return HW_CLEAN_ORIGINAL;
    }
    if (word != e->climb_own) {
        climb_restored_state(e);
        e->climb_ready = false;
        return HW_CLEAN_EXTERNAL;
    }
    if (!climb_context(e, false, &current) || float_word(current.scalar2ec) != e->climb_own
        || !write_climb_word(e, e->climb_original) || !climb_context(e, false, &current)
        || float_word(current.scalar2ec) != e->climb_original) return HW_CLEAN_UNCONFIRMED;
    climb_restored_state(e);
    return HW_CLEAN_ORIGINAL;
}

static void fly_restored_state(HWEngine *e) {
    e->fly_active = e->fly_owns_write = false;
    e->fly_airborne = false;
}

/* Ground-only equivalent of the flag part of StopFly. Its pitch, snapshot,
 * cached speed, and collision callback writes must already be no-ops. Normal
 * movement updates maintain the remaining motion caches. Never use in air. */
static bool grounded_idle_flight(const HWEngine *e, const Hw70938Player *current) {
    if (!e->profile || !e->profile->flightStopLayoutVerified) return false;
    if (!(current->movementFlags190 & e->profile->touchingGroundMask)
        || (current->movementFlags190 & e->profile->flightStopInputMask)
        || player_advanced_flying(e, current)) return false;
    uint32_t pitch, snapshot, speed, busy;
    return read_exact(e, e->player.movement + e->profile->groundedBusyOffset, sizeof(busy), &busy)
        && !(busy & e->profile->groundedBusyMask)
        && read_exact(e, e->player.movement + e->profile->pitchOffset, sizeof(pitch), &pitch)
        && read_exact(e, e->player.movement + e->profile->pitchSnapshotOffset, sizeof(snapshot), &snapshot)
        && read_exact(e, e->player.movement + e->profile->cachedSpeedOffset, sizeof(speed), &speed)
        && !(pitch & 0x7fffffffu) && !(snapshot & 0x7fffffffu) && !(speed & 0x7fffffffu);
}

static bool clear_grounded_flight_flag(const HWEngine *e) {
    if (!e->profile || !e->profile->flightStopLayoutVerified || !e->profile->flyLayoutVerified) return false;
    uint64_t address = e->player.movement + e->profile->flagsOffset + 3u;
    uint64_t flags;
    uint32_t extra;
    if (!read_exact(e, e->player.movement + e->profile->flagsOffset, sizeof(flags), &flags)
        || !(flags & e->profile->touchingGroundMask)
        || !read_extra_flags(e, e->player.movement, &extra)
        || advanced_flying(e, flags, extra)) return false;
    uint8_t byte;
    if (!read_exact(e, address, sizeof(byte), &byte)) return false;
    uint8_t byte_ground_mask = (uint8_t)(e->profile->touchingGroundMask >> 24);
    if (byte_ground_mask && !(byte & byte_ground_mask)) return false;
    byte &= 0xfeu;
#ifdef HW_ENGINE_TEST
    if (test_target) {
        ++test_target->fly_writes;
        if (test_target->fail_fly_write) return false;
        memcpy(test_target->bytes + address - HW_TEST_BASE, &byte, sizeof(byte)); return true;
    }
#endif
    return mach_vm_write(e->task, address,
        (vm_offset_t)(uintptr_t)&byte, sizeof(byte)) == KERN_SUCCESS;
}

static HWCleanupResult restore_fly_owned(HWEngine *e) {
    if (!e->fly_owns_write) return HW_CLEAN_NONE;
    if (original_process_ended(e)) {
        fly_restored_state(e); e->fly_ready = false;
        return HW_CLEAN_ENDED;
    }
    Hw70938Player current;
    if (!fly_context(e, false, &current)) return HW_CLEAN_UNCONFIRMED;
    e->fly_airborne = (current.movementFlags190 & HW_FLYING) != 0 || player_advanced_flying(e, &current);
    if (!(current.movementFlags190 & HW_CAN_FLY)) {
        fly_restored_state(e);
        return HW_CLEAN_ORIGINAL;
    }
    if (player_advanced_flying(e, &current)
        || ((current.movementFlags190 & HW_FLYING) && !grounded_idle_flight(e, &current)))
        return HW_CLEAN_WAIT_LANDING;
    if (!fly_context(e, true, &current)) return HW_CLEAN_UNCONFIRMED;
    if (!(current.movementFlags190 & HW_CAN_FLY)) {
        fly_restored_state(e); return HW_CLEAN_ORIGINAL;
    }
    if (player_advanced_flying(e, &current)) return HW_CLEAN_WAIT_LANDING;
    if (current.movementFlags190 & HW_FLYING) {
        if (!grounded_idle_flight(e, &current)) return HW_CLEAN_WAIT_LANDING;
        if (!clear_grounded_flight_flag(e) || !fly_context(e, false, &current)
            || (current.movementFlags190 & HW_FLYING)) return HW_CLEAN_UNCONFIRMED;
    }
    uint64_t next = current.movementFlags190 & ~HW_CAN_FLY;
    if (!write_fly_flags(e, next) || !fly_context(e, false, &current)
        || (current.movementFlags190 & HW_CAN_FLY)) return HW_CLEAN_UNCONFIRMED;
    fly_restored_state(e);
    return HW_CLEAN_ORIGINAL;
}

static void drop_connection(HWEngine *e) {
    invalidate_position_scope(e);
    clear_candidates(e);
    if (MACH_PORT_VALID(e->task)) mach_port_deallocate(mach_task_self(), e->task);
    e->task = MACH_PORT_NULL;
    e->attached = e->ready = e->active = e->owns_write = e->speed_external = false;
    e->player_bound = e->climb_ready = e->climb_active = e->climb_owns_write = false;
    e->fly_ready = e->fly_active = e->fly_owns_write = false;
    e->fly_withdrawn = false;
    e->fly_airborne = false;
    e->missing_context_ticks = 0;
    e->world_recovery = false;
    e->reads_suspended = false;
    e->observed_world_scope = false;
    e->observed_map = 0;
    memset(e->observed_parent, 0, sizeof(e->observed_parent));
    e->climb_original = e->climb_own = 0;
    memset(&e->player, 0, sizeof(e->player));
    e->pid = 0;
    e->build_number = 0;
    e->profile = NULL;
    e->multiplier = 1;
    e->current_speed = 0;
    e->current_flight_speed = 0;
    memset(&e->location, 0, sizeof(e->location));
    memset(e->row, 0, sizeof(e->row));
    memset(e->executable_path, 0, sizeof(e->executable_path));
    memset(e->executable_hash, 0, sizeof(e->executable_hash));
    memset(e->speed_words, 0, sizeof(e->speed_words));
}

int hw_list_processes(HWProcess *out, int capacity) {
    if (!out || capacity <= 0) return 0;
    if (capacity > 4096) capacity = 4096;
    int needed = proc_listpids(PROC_UID_ONLY, (uint32_t)getuid(), NULL, 0);
    if (needed <= 0 || needed > 1024 * 1024) return 0;
    size_t bytes = (size_t)needed + 128 * sizeof(pid_t);
    pid_t *pids = calloc(1, bytes);
    if (!pids) return 0;
    int got = proc_listpids(PROC_UID_ONLY, (uint32_t)getuid(), pids, (int)bytes);
    int count = 0;
    if (got > 0 && (size_t)got <= bytes) {
        for (size_t i = 0; i < (size_t)got / sizeof(*pids) && count < capacity; ++i) {
            if (pids[i] <= 1) continue;
            char path[PROC_PIDPATHINFO_MAXSIZE] = {0};
            struct proc_bsdinfo bsd = {0};
            if (proc_pidpath(pids[i], path, sizeof(path)) <= 0
                || proc_pidinfo(pids[i], PROC_PIDTBSDINFO, 0, &bsd, sizeof(bsd)) != sizeof(bsd)
                || bsd.pbi_uid != getuid()) continue;
            const char *base = strrchr(path, '/');
            if (!base || strcmp(base + 1, "World of Warcraft") != 0) continue;
            HWProcess *process = &out[count++];
            memset(process, 0, sizeof(*process));
            process->pid = pids[i];
            uint32_t build = client_build(path);
            process->supported = build != 0;
            if (build) snprintf(process->name, sizeof(process->name), "WoW %s %u", build == 68974 ? "Midnight" : "Forever", build);
            else snprintf(process->name, sizeof(process->name), "World of Warcraft");
            snprintf(process->path, sizeof(process->path), "%s", path);
        }
    }
    free(pids);
    return count;
}

HWEngine *hw_engine_create(void) {
    HWEngine *e = calloc(1, sizeof(*e));
    if (!e) return NULL;
    atomic_init(&e->cancelled, false);
    e->multiplier = 1;
    message(e, "Выбери запущенный WoW и подключись.");
    return e;
}

void hw_engine_set_language(HWEngine *e, int32_t english) {
    if (!e) return;
    e->english = english != 0;
    if (!e->attached) message(e, "Выбери запущенный WoW и подключись.");
}

void hw_engine_destroy(HWEngine *e) {
    if (!e) return;
    /* The caller must keep the engine alive to retry an unconfirmed cleanup. */
    if (!hw_engine_detach(e)) return;
    memset(e, 0, sizeof(*e));
    free(e);
}

int hw_engine_attach(HWEngine *e, int32_t pid) {
    if (!e) return 0;
    if (e->attached && !hw_engine_detach(e)) return 0;
    if (atomic_load(&e->cancelled)) return message(e, "Подключение отменено.");
    char path[PROC_PIDPATHINFO_MAXSIZE] = {0};
    char executable_hash[CC_SHA256_DIGEST_LENGTH * 2 + 1];
    struct proc_bsdinfo identity = {0};
    if (pid <= 1 || proc_pidpath(pid, path, sizeof(path)) <= 0
        || !is_wow_executable(path)
        || proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &identity, sizeof(identity)) != sizeof(identity)
        || identity.pbi_uid != getuid())
        return message(e, "Выбери запущенный процесс World of Warcraft.");
    uint32_t build_number = client_build(path);
    if (!build_number) return message(e, "Эта сборка клиента пока не поддерживается. Поддерживаются Forever 1.60.1.70888 / 70938 и Midnight 12.0.7.68974.");
    if (!file_hash(path, executable_hash)) return message(e, "Не удалось проверить файл выбранного клиента.");
    const HwClientProfile *profile = profile_for_binary(build_number, executable_hash);
    if (build_number == 68974 && !profile)
        return message(e, "Этот файл Midnight отличается от проверенной копии. Подключение не выполнено.");
    task_t task = MACH_PORT_NULL;
    kern_return_t kr = task_for_pid(mach_task_self(), pid, &task);
    if (kr != KERN_SUCCESS)
        return message(e, "macOS не дала доступ к игре (код %d). Открой приложение обычным двойным щелчком; при запросе разреши доступ к инструментам разработчика.", kr);
    e->pid = pid;
    e->build_number = build_number;
    e->profile = profile;
    e->identity = identity;
    snprintf(e->executable_path, sizeof(e->executable_path), "%s", path);
    memcpy(e->executable_hash, executable_hash, sizeof(e->executable_hash));
    e->task = task;
    e->attached = true;
    if (!target_guard(e, true)) {
        drop_connection(e);
        return message(e, "Процесс игры изменился. Подключись ещё раз.");
    }
    message(e, "Клиент подключён. Ищу поле скорости…");
    return 1;
}

static bool accept_location(HWEngine *e, HWLocation found, const uint32_t expected[10]) {
    uint32_t row[10];
    if (atomic_load(&e->cancelled) || !target_guard(e, true)
        || !read_row(e, found, row)
        || (expected && memcmp(row, expected, HW_ROW_BYTES))) return false;
    uint32_t admission_row[10];
    memcpy(admission_row, row, sizeof(admission_row));
    if (e->profile && e->profile->build_number == 68974
        && admission_row[3] == UINT32_C(0x40971c6d)) admission_row[3] = UINT32_C(0x40971c72);
    if (!supported_baseline_row(admission_row)) return false;
    struct timespec settle = {.tv_sec = 0, .tv_nsec = 100000000L};
    nanosleep(&settle, NULL);
    uint32_t stable_row[10];
    if (atomic_load(&e->cancelled) || !target_guard(e, false)
        || !read_row(e, found, stable_row) || memcmp(row, stable_row, HW_ROW_BYTES)) return false;
    e->location = found;
    memcpy(e->row, row, sizeof(row));
    for (size_t index = 0; index < HW_SPEED_WORD_COUNT; ++index) {
        e->speed_words[index] = (HWSpeedWord){.original = row[speed_row_indices[index]],
            .own = row[speed_row_indices[index]]};
    }
    e->speed_external = false;
    sync_speed_ownership(e);
    e->multiplier = 1;
    observe_speeds(e, row);
    e->ready = true;
    message(e, "Готово. Можно включать скорость.");
    return true;
}

static void pause_all_effects(HWEngine *e) {
    e->active = e->climb_active = e->fly_active = false;
    e->ready = e->climb_ready = e->fly_ready = false;
}

static void suspend_unavailable_reads(HWEngine *e) {
    /* A missing observation does not revoke an already applied feature or
     * create cleanup ownership. Keep user intent intact until a stable scope
     * proves whether this is merely a read gap or an actual world handoff. */
    if (!e->reads_suspended) {
        e->suspended_speed_ready = e->ready;
        e->suspended_climb_ready = e->climb_ready;
        e->suspended_fly_ready = e->fly_ready;
    }
    e->reads_suspended = true;
    e->world_recovery = true;
    e->ready = e->climb_ready = e->fly_ready = false;
    invalidate_position_scope(e);
}

static bool bind_recovered_player(HWEngine *e, const Hw70938Player *player, const HWWorldScope *scope) {
    if (!e->profile || player->preferredVtable != e->profile->movementVtable
        || player->movement > UINT64_MAX - e->profile->runOffset) return false;
    mach_vm_address_t region = player->movement;
    mach_vm_size_t size = 0;
    kern_return_t result;
    HWLocation found = {player->movement + e->profile->runOffset, 0, 0};
    if (!private_region(e, &region, &size, &result)) return false;
    found.region = region; found.size = size;
    if (!accept_location(e, found, player->speedRow)) return false;
    Hw70938Player confirmed;
    HWWorldScope confirmed_scope;
    if (!current_player(e, &confirmed) || !player_generation_matches(player, &confirmed)
        || !world_scope(e, &confirmed, &confirmed_scope)
        || !world_scope_matches(scope, &confirmed_scope)) {
        e->ready = false;
        return false;
    }
    e->player = confirmed;
    e->climb_original = e->climb_own = float_word(confirmed.scalar2ec);
    e->climb_ready = e->profile->climbLayoutVerified && e->profile->climbGateMask
        && (confirmed.flags378 & e->profile->climbGateMask) && confirmed.scalar2ec >= 1.0f
        && confirmed.scalar2ec <= 4.0f && climb_span_matches(e);
    e->fly_ready = !(confirmed.movementFlags190 & (HW_CAN_FLY | HW_FLYING))
        && !player_advanced_flying(e, &confirmed) && fly_span_matches(e);
    e->fly_withdrawn = false;
    e->missing_context_ticks = 0;
    e->world_recovery = false;
    e->reads_suspended = false;
    observe_world_scope(e, &confirmed_scope);
    return true;
}

/* A missing root is not evidence that our writes disappeared. Only two stable
 * current identities plus the original process/file guard authorize a scope
 * transition. Never restore an old address after its physical owner changes.
 * Surviving owners retain their claims and use normal exact-value cleanup. */
static bool recover_world_transition(HWEngine *e) {
    Hw70938Player first, second;
    HWWorldScope first_scope, second_scope;
    if (!e || !e->attached || !e->player_bound || !e->profile) return false;
    if (!target_guard(e, false) || !current_player(e, &first)) {
        if (e->world_recovery)
            message(e, "Данные персонажа временно недоступны. Ожидаю подтверждения возврата настроек.");
        return e->world_recovery;
    }
    static const uint8_t empty_guid[16] = {0};
    if (!first.player || !first.movement || !first.objectContext
        || first.preferredVtable != e->profile->movementVtable
        || !memcmp(first.activeGUID, empty_guid, sizeof(empty_guid))) return false;
    bool same_generation = player_generation_matches(&e->player, &first);
    bool scope_read = world_scope(e, &first, &first_scope);
    bool changed = !same_generation || (scope_read && e->observed_world_scope
        && !observed_scope_matches(e, &first_scope));
    if (changed && (!e->world_recovery || e->reads_suspended)) {
        suspend_unavailable_reads(e);
    } else if (e->world_recovery && !e->reads_suspended) {
        e->world_recovery = true;
        pause_all_effects(e);
        invalidate_position_scope(e);
    }
    if (!scope_read) {
        if (e->world_recovery)
            message(e, "Данные персонажа временно недоступны. Ожидаю подтверждения возврата настроек.");
        return e->world_recovery;
    }
    if (!e->world_recovery && same_generation && observed_scope_matches(e, &first_scope)) return false;
    if (!target_guard(e, true) || !current_player(e, &second)
        || !player_generation_matches(&first, &second)
        || !world_scope(e, &second, &second_scope)
        || !world_scope_matches(&first_scope, &second_scope)) {
        if (e->world_recovery)
            message(e, "Данные персонажа временно недоступны. Ожидаю подтверждения возврата настроек.");
        return e->world_recovery;
    }
    if (!e->world_recovery && same_generation && !e->observed_world_scope) {
        observe_world_scope(e, &second_scope);
        return false;
    }
    if (e->reads_suspended && same_generation && observed_scope_matches(e, &second_scope)) {
        e->ready = e->suspended_speed_ready;
        e->climb_ready = e->suspended_climb_ready;
        e->fly_ready = e->suspended_fly_ready;
        e->reads_suspended = e->world_recovery = false;
        e->missing_context_ticks = 0;
        message(e, "Персонаж найден. Можно включать режимы движения.");
        return true;
    }
    bool retained_owner = player_storage_matches(&e->player, &second);
    e->world_recovery = true;
    e->reads_suspended = false;
    pause_all_effects(e);
    invalidate_position_scope(e);
    clear_candidates(e);
    if (retained_owner) {
        /* Preserve the captured speed anchors and collision geometry. Only
         * the metadata identity is renewed; cleanup must still prove every
         * field belongs to the original physical movement allocation. */
        e->player.objectContext = second.objectContext;
    } else {
        restored_state(e);
        climb_restored_state(e);
        fly_restored_state(e);
    }
    HWCleanupResult speed = restore_owned(e);
    HWCleanupResult climb = restore_climb_owned(e);
    HWCleanupResult fly = restore_fly_owned(e);
    if (speed == HW_CLEAN_UNCONFIRMED || climb == HW_CLEAN_UNCONFIRMED
        || fly == HW_CLEAN_UNCONFIRMED) {
        message(e, "Возврат настроек не подтверждён. Повтори выключение или перезапусти игру.");
        return true;
    }
    if (fly == HW_CLEAN_WAIT_LANDING) {
        message(e, "Приземлись: полёт выключится автоматически.");
        return true;
    }
    /* Cleanup changed feature words, so use a fresh stable read for admission
     * instead of treating our pre-cleanup speed/flag sample as a baseline. */
    Hw70938Player current, confirmation;
    HWWorldScope current_scope, confirmation_scope;
    if (current_player(e, &current) && current_player(e, &confirmation)
        && player_generation_matches(&second, &current)
        && player_generation_matches(&current, &confirmation)
        && world_scope(e, &current, &current_scope)
        && world_scope(e, &confirmation, &confirmation_scope)
        && world_scope_matches(&current_scope, &confirmation_scope)
        && bind_recovered_player(e, &confirmation, &confirmation_scope))
        message(e, "Персонаж найден. Можно включать режимы движения.");
    else message(e, "Персонаж сменился. Повтори поиск.");
    return true;
}

static void save_player_diagnostic(const HWEngine *e, int success, const Hw70938Player *p) {
    FILE *file = diagnostic_file("climb-inspect.json");
    if (!file) return;
    fprintf(file, "{\"pid\":%d,\"build\":%u,\"known_profile\":%s,\"read_only\":true,\"probe_success\":%s,\"probe_stage\":\"%s\"",
        e->pid, e->build_number, e->profile ? "true" : "false", success ? "true" : "false",
        e->profile ? hw70938_probe_stage_name(hw70938_last_probe_stage()) : "unverified-binary");
    if (success) {
        fprintf(file, ",\"slide\":\"0x%llx\",\"player\":\"0x%llx\",\"movement\":\"0x%llx\",\"context\":\"0x%llx\",\"vtable\":\"0x%llx\",\"flags378\":%u,\"hover260\":%.9g,\"radius2e4\":%.9g,\"scalar2ec\":%.9g,\"modelScale170\":%.9g,\"speedRow\":[",
            (unsigned long long)p->slide, (unsigned long long)p->player, (unsigned long long)p->movement,
            (unsigned long long)p->objectContext, (unsigned long long)p->preferredVtable, p->flags378,
            (double)p->hover260, (double)p->radius2e4, (double)p->scalar2ec, (double)p->modelScale170);
        for (size_t i = 0; i < 10; ++i) fprintf(file, i ? ",%.9g" : "%.9g", (double)word_float(p->speedRow[i]));
        fprintf(file, "],\"movementFlags190\":\"0x%llx\",\"movementFlagsExtra\":%u", (unsigned long long)p->movementFlags190, p->movementFlagsExtra);
    }
    fputs("}\n", file);
    fclose(file);
}

int hw_engine_discover(HWEngine *e, HWProgressCallback callback, void *context) {
    if (!e || !e->attached) return e ? message(e, "Сначала подключись к игре.") : 0;
    if (recover_world_transition(e)) return e->ready && !hw_engine_has_pending_restore(e);
    if (e->active || e->climb_active || e->fly_active) return message(e, "Сначала выключи эффекты движения.");
    if (e->owns_write || e->climb_owns_write || e->fly_owns_write) return message(e, "Сначала верни исходные настройки переключателями.");
    clear_candidates(e);
    if (atomic_load(&e->cancelled)) return message(e, "Поиск отменён.");
    invalidate_position_scope(e);
    e->ready = false;
    e->climb_ready = false;
    e->fly_ready = false;
    e->missing_context_ticks = 0;
    e->world_recovery = false;
    e->reads_suspended = false;
    e->player_bound = false;
    if (!target_guard(e, true)) return message(e, "Процесс игры изменился. Подключись ещё раз.");
    Hw70938Player player = {0};
    /* Static offsets were recovered from this exact signed executable. Other
     * binaries retain the previous coordinate-calibrated speed discovery. */
    int probed = e->profile && hw_client_probe(e->task, e->pid, e->profile, &player);
    save_player_diagnostic(e, probed, &player);
    if (probed && player.preferredVtable == e->profile->movementVtable) {
        mach_vm_address_t region = player.movement;
        mach_vm_size_t size = 0;
        kern_return_t kr;
        HWLocation found = {player.movement + e->profile->runOffset, 0, 0};
        if (private_region(e, &region, &size, &kr)) {
            found.region = region; found.size = size;
            if (accept_location(e, found, player.speedRow)) {
                e->player = player;
                e->player_bound = true;
                HWWorldScope scope;
                if (world_scope(e, &player, &scope)) observe_world_scope(e, &scope);
                else e->observed_world_scope = false;
                e->climb_original = e->climb_own = float_word(player.scalar2ec);
                e->climb_ready = e->profile->climbLayoutVerified && e->profile->climbGateMask
                    && (player.flags378 & e->profile->climbGateMask) && player.scalar2ec >= 1.0f
                    && player.scalar2ec <= 4.0f && climb_span_matches(e);
                e->fly_ready = !(player.movementFlags190 & (HW_CAN_FLY | HW_FLYING))
                    && !player_advanced_flying(e, &player) && fly_span_matches(e);
                message(e, "Персонаж найден. Можно включать режимы движения.");
                return 1;
            }
        }
    }
    e->player_bound = false;
    if (e->build_number == 68974)
        return message(e, "Персонаж Midnight пока не найден. Войди в мир и повтори поиск.");
    unsigned char *buffer = malloc(HW_CHUNK + HW_ROW_BYTES - sizeof(uint32_t));
    if (!buffer) return message(e, "Не удалось выделить память для поиска.");
    HWDiscoveryCandidate *candidates = calloc(HW_MAX_CANDIDATES, sizeof(*candidates));
    if (!candidates) { free(buffer); return message(e, "Не удалось подготовить список найденных полей."); }
    const double began = seconds_now();
    double guard_at = began, callback_at = began;
    if (began < 0) { free(buffer); free(candidates); return message(e, "Не удалось запустить таймер поиска."); }
    uint64_t selected_bytes = 0, scanned_bytes = 0;
    size_t regions = 0, found_count = 0;
#ifdef HW_DISCOVERY_DIAGNOSTICS
    HWDiagnosticRow diagnostic_rows[64] = {0};
    size_t diagnostic_count = 0;
#endif
    mach_vm_address_t address = 0;
    bool finished = false, failed = false;
    message(e, "Ищу поле скорости…");
    if (callback) callback(context, 0);
    while (!atomic_load(&e->cancelled) && regions < HW_MAX_REGIONS) {
        mach_vm_size_t size = 0;
        kern_return_t kr;
        bool eligible = private_region(e, &address, &size, &kr);
        if (kr == KERN_INVALID_ADDRESS) { finished = true; break; }
        if (kr != KERN_SUCCESS || !size || address + size <= address) {
            message(e, "Память игры изменилась во время поиска. Попробуй ещё раз."); failed = true; break;
        }
        ++regions;
        mach_vm_address_t base = address;
        address += size;
        if (!eligible) continue;
        if (size > HW_MAX_BYTES - selected_bytes) {
            message(e, "Поиск достиг ограничения памяти. Результат не используется."); failed = true; break;
        }
        selected_bytes += size;
        for (mach_vm_size_t offset = 0; offset < size; offset += HW_CHUNK) {
            double now = seconds_now();
            if (atomic_load(&e->cancelled)) break;
            if (now < 0 || now - began > HW_TIMEOUT) {
                message(e, "Поиск занял слишком долго. Попробуй ещё раз."); failed = true; break;
            }
            if (now - guard_at >= 2.0) {
                if (!target_guard(e, false)) {
                    message(e, "Процесс игры изменился."); failed = true; break;
                }
                guard_at = now;
            }
            mach_vm_size_t remaining = size - offset;
            size_t maximum = HW_CHUNK + HW_ROW_BYTES - sizeof(uint32_t);
            size_t want = (size_t)(remaining < maximum ? remaining : maximum);
            if (!read_exact(e, base + offset, want, buffer)) {
                message(e, "Часть памяти изменилась во время поиска. Попробуй ещё раз."); failed = true; break;
            }
            size_t starts = want >= HW_ROW_BYTES ? want - HW_ROW_BYTES + sizeof(uint32_t) : 0;
            if (starts > HW_CHUNK) starts = HW_CHUNK;
            for (size_t i = 0; i < starts; i += sizeof(uint32_t)) {
#ifdef HW_DISCOVERY_DIAGNOSTICS
                if (diagnostic_speed_row(buffer + i)) {
                    if (diagnostic_count < 64) {
                        diagnostic_rows[diagnostic_count].address = base + offset + i;
                        memcpy(diagnostic_rows[diagnostic_count].words, buffer + i, HW_ROW_BYTES);
                    }
                    ++diagnostic_count;
                }
#endif
                if (!supported_baseline_row(buffer + i)) continue;
                if (found_count == HW_MAX_CANDIDATES) {
                    message(e, "Найдено слишком много похожих полей. Результат не используется.");
                    failed = true;
                    break;
                }
                candidates[found_count].location = (HWLocation){base + offset + i + sizeof(uint32_t), base, size};
                memcpy(candidates[found_count].row, buffer + i, HW_ROW_BYTES);
                ++found_count;
            }
            if (failed) break;
            scanned_bytes += remaining < HW_CHUNK ? remaining : HW_CHUNK;
            if (callback && now - callback_at >= 0.2) {
                callback(context, scanned_bytes);
                callback_at = now;
            }
        }
        if (failed) break;
    }
    memset(buffer, 0, HW_CHUNK + HW_ROW_BYTES - sizeof(uint32_t));
    free(buffer);
    if (callback) callback(context, scanned_bytes);
    if (atomic_load(&e->cancelled)) { free(candidates); return message(e, "Поиск отменён."); }
    if (failed) { free(candidates); return 0; }
    if (!finished || regions >= HW_MAX_REGIONS) {
        free(candidates); return message(e, "Поиск не завершён. Результат не используется.");
    }
#ifdef HW_DISCOVERY_DIAGNOSTICS
    save_discovery_diagnostic(e->pid, scanned_bytes, found_count, diagnostic_count, diagnostic_rows);
#endif
    if (found_count == 0) {
        free(candidates); return message(e, "Поле скорости не найдено. Стой без маунта и ускорений, затем повтори поиск.");
    }
    if (found_count == 1) {
        bool accepted = accept_location(e, candidates[0].location, candidates[0].row);
        free(candidates);
        return accepted ? 1 : message(e, "Найденное поле изменилось. Повтори поиск.");
    }
    e->candidates = candidates;
    e->candidate_count = found_count;
    e->calibration_stage = 1;
    message(e, "Найдено несколько похожих полей. Укажи координаты персонажа для первого измерения.");
    return 1;
}

static bool candidate_stable(const HWEngine *e, const HWDiscoveryCandidate *candidate) {
    uint32_t row[10];
    return read_row(e, candidate->location, row)
        && memcmp(row, candidate->row, HW_ROW_BYTES) == 0;
}

static bool position_address(HWLocation location, int32_t offset, mach_vm_address_t *result) {
    if (location.speed < sizeof(uint32_t) || location.size < 2 * sizeof(float)) return false;
    mach_vm_address_t row = location.speed - sizeof(uint32_t), address;
    if (offset < 0) {
        uint64_t distance = (uint64_t)(-(int64_t)offset);
        if (row < distance) return false;
        address = row - distance;
    } else {
        if (row > UINT64_MAX - (uint32_t)offset) return false;
        address = row + (uint32_t)offset;
    }
    if (address < location.region || address - location.region > location.size - 2 * sizeof(float)) return false;
    *result = address;
    return true;
}

static bool candidate_position_matches(const HWEngine *e, const HWDiscoveryCandidate *candidate,
                                       float x, float y) {
    if (!candidate->position_count || !candidate_stable(e, candidate)) return false;
    for (size_t i = 0; i < candidate->position_count; ++i) {
        const HWPositionMatch match = candidate->positions[i];
        mach_vm_address_t address;
        float pair[2];
        if (position_address(candidate->location, match.offset, &address)
            && read_exact(e, address, sizeof(pair), pair)
            && position_pair_matches(pair, x, y, match.swapped)) return true;
    }
    return false;
}

int hw_engine_calibrate_position(HWEngine *e, float x, float y) {
    if (!e) return 0;
    if (e->active || e->owns_write || e->climb_active || e->climb_owns_write || e->fly_active || e->fly_owns_write)
        return message(e, "Сначала выключи эффекты движения, вернув исходные настройки.");
    if (atomic_load(&e->cancelled)) {
        clear_candidates(e);
        return message(e, "Калибровка отменена.");
    }
    if (!e->attached || !e->candidates || !e->candidate_count
        || (e->calibration_stage != 1 && e->calibration_stage != 2))
        return message(e, "Сначала выполни поиск поля скорости.");
    if (!valid_position(x, y)) return message(e, "Введи корректные числовые координаты X и Y.");
    if (!target_guard(e, true)) {
        clear_candidates(e);
        return message(e, "Процесс игры изменился. Подключись ещё раз.");
    }

    if (e->calibration_stage == 1) {
        size_t matched_rows = 0;
        bool overflowed = false;
        for (size_t i = 0; i < e->candidate_count; ++i) {
            HWDiscoveryCandidate *candidate = &e->candidates[i];
            candidate->position_count = 0;
            if (atomic_load(&e->cancelled)) break;
            if (!candidate_stable(e, candidate)) continue;
            HWLocation location = candidate->location;
            mach_vm_address_t row_start = location.speed - sizeof(uint32_t);
            uint64_t before = row_start - location.region;
            if (before > HW_POSITION_RADIUS) before = HW_POSITION_RADIUS;
            uint64_t available_after = location.size - (row_start - location.region);
            uint64_t after = HW_POSITION_RADIUS + 2 * sizeof(float);
            if (after > available_after) after = available_after;
            size_t want = (size_t)(before + after);
            unsigned char bytes[2 * HW_POSITION_RADIUS + 2 * sizeof(float)];
            if (!read_exact(e, row_start - before, want, bytes)) continue;
            bool too_many = false;
            candidate->position_count = find_position_matches(bytes, want, -(int32_t)before,
                x, y, candidate->positions, &too_many);
            memset(bytes, 0, sizeof(bytes));
            if (too_many) { overflowed = true; break; }
            if (candidate->position_count) ++matched_rows;
        }
        if (atomic_load(&e->cancelled)) {
            clear_candidates(e);
            return message(e, "Калибровка отменена.");
        }
        if (!target_guard(e, true)) {
            clear_candidates(e);
            return message(e, "Процесс игры изменился. Подключись ещё раз.");
        }
        if (overflowed) {
            for (size_t i = 0; i < e->candidate_count; ++i) e->candidates[i].position_count = 0;
            return message(e, "Слишком много совпадений координат. Смени положение и повтори первое измерение.");
        }
        if (!matched_rows)
            return message(e, "Эти координаты не найдены рядом с таблицами скорости. Проверь X и Y, стой на месте и повтори измерение.");
        e->first_x = x;
        e->first_y = y;
        e->calibration_stage = 2;
        message(e, "Первое измерение сохранено. Пройди хотя бы 3 метра, остановись и укажи новые X и Y.");
        return 1;
    }

    if (!moved_enough(e->first_x, e->first_y, x, y))
        return message(e, "Для второго измерения нужно пройти хотя бы 3 метра от первой точки.");
    size_t matching_rows = 0;
    HWDiscoveryCandidate selected = {0};
    for (size_t i = 0; i < e->candidate_count; ++i) {
        if (atomic_load(&e->cancelled)) break;
        HWDiscoveryCandidate *candidate = &e->candidates[i];
        if (!candidate_position_matches(e, candidate, x, y)) continue;
        if (!matching_rows) selected = *candidate;
        ++matching_rows;
    }
    if (atomic_load(&e->cancelled)) {
        clear_candidates(e);
        return message(e, "Калибровка отменена.");
    }
    if (!target_guard(e, true)) {
        clear_candidates(e);
        return message(e, "Процесс игры изменился. Подключись ещё раз.");
    }
    if (!matching_rows)
        return message(e, "Вторая точка не совпала. Стой на месте, проверь новые X и Y и повтори измерение. При смене персонажа повтори поиск.");
    if (matching_rows != 1)
        return message(e, "Осталось несколько похожих таблиц (%zu). Пройди ещё немного и повтори второе измерение.", matching_rows);
    if (!accept_location(e, selected.location, selected.row))
        return message(e, "Найденная таблица изменилась. Повтори поиск.");
    clear_candidates(e);
    message(e, "Персонаж определён по двум положениям. Можно включать скорость.");
    return 1;
}

int hw_engine_calibration_stage(const HWEngine *e) { return e ? e->calibration_stage : 0; }

int hw_engine_set_speed(HWEngine *e, float multiplier) {
    if (!e) return 0;
    if (!isfinite(multiplier) || multiplier < HW_SPEED_MIN_MULTIPLIER || multiplier > HW_SPEED_MAX_MULTIPLIER)
        return message(e, "Выбери множитель скорости от 1 до 10.");
    if (multiplier == HW_SPEED_MIN_MULTIPLIER) return hw_engine_disable(e);
    if (!e->ready || (e->owns_write && !e->active))
        return message(e, "Сначала подключись и дождись поиска скорости.");
    if (!context_matches(e, true)) {
        HWCleanupResult cleaned = restore_owned(e);
        e->active = false;
        e->ready = false;
        return message(e, cleaned != HW_CLEAN_UNCONFIRMED ? "Состояние персонажа изменилось. Повтори поиск."
                                  : "Возврат скорости не подтверждён. Повтори выключение или перезайди персонажем.");
    }
    uint32_t before[HW_SPEED_WORD_COUNT], next[HW_SPEED_WORD_COUNT];
    bool was_active = e->active;
    for (size_t index = 0; index < HW_SPEED_WORD_COUNT; ++index) {
        HWSpeedWord *word = &e->speed_words[index];
        before[index] = was_active ? word->own : word->original;
        next[index] = float_word(word_float(word->original) * multiplier);
    }
    /* Own both attempted values before either write. During a factor change,
     * the previous committed value remains independently restorable per word. */
    for (size_t index = 0; index < HW_SPEED_WORD_COUNT; ++index) {
        HWSpeedWord *word = &e->speed_words[index];
        word->pending_previous = was_active;
        word->previous = before[index];
        word->own = next[index];
        word->owns = true;
    }
    e->active = false;
    sync_speed_ownership(e);
    uint32_t expected[HW_SPEED_WORD_COUNT] = {before[HW_SPEED_RUN], before[HW_SPEED_FLIGHT]};
    bool committed = true;
    for (size_t index = 0; index < HW_SPEED_WORD_COUNT; ++index) {
        if (!context_pair_matches(e, expected[HW_SPEED_RUN], expected[HW_SPEED_FLIGHT], false)
            || !write_speed_word(e, index, next[index])) { committed = false; break; }
        expected[index] = next[index];
        if (!context_pair_matches(e, expected[HW_SPEED_RUN], expected[HW_SPEED_FLIGHT], false)) {
            committed = false;
            break;
        }
    }
    if (!committed) {
        HWCleanupResult cleaned = restore_owned(e);
        e->active = false;
        e->ready = cleaned == HW_CLEAN_ORIGINAL;
        return message(e, cleaned == HW_CLEAN_ORIGINAL ? "Не удалось включить скорость. Исходное значение восстановлено."
                         : cleaned == HW_CLEAN_EXTERNAL ? "Скорость изменена сервером. Ускорение остановлено без перезаписи."
                         : cleaned == HW_CLEAN_ENDED ? "Игра закрыта. Подключись к запущенному клиенту."
                                  : "Возврат скорости не подтверждён. Повтори выключение или перезайди персонажем.");
    }
    for (size_t index = 0; index < HW_SPEED_WORD_COUNT; ++index) {
        e->speed_words[index].pending_previous = false;
        e->speed_words[index].previous = 0;
    }
    e->active = true;
    e->multiplier = multiplier;
    e->current_speed = word_float(next[HW_SPEED_RUN]);
    e->current_flight_speed = word_float(next[HW_SPEED_FLIGHT]);
    message(e, "Ускорение бега и полёта включено: ×%.2g. Выключатель вернёт обе исходные скорости.", (double)multiplier);
    return 1;
}

int hw_engine_disable(HWEngine *e) {
    if (!e) return 0;
    if (e->reads_suspended) e->active = false;
    if (recover_world_transition(e) && e->world_recovery && e->owns_write) return 0;
    if (!e->owns_write) {
        e->active = false;
        e->multiplier = 1;
        message(e, e->ready ? "Ускорение выключено." : "Ускорение не включено.");
        return 1;
    }
    HWCleanupResult cleaned = restore_owned(e);
    if (cleaned == HW_CLEAN_UNCONFIRMED) {
        e->active = false;
        e->ready = false;
        return message(e, "Возврат скорости не подтверждён. Повтори выключение или перезайди персонажем.");
    }
    message(e, cleaned == HW_CLEAN_EXTERNAL ? "Скорость изменена сервером. Ускорение выключено без перезаписи."
             : cleaned == HW_CLEAN_ENDED ? "Игра закрыта. Ускорение выключено."
                                        : "Ускорение выключено. Исходная скорость восстановлена.");
    return 1;
}

int hw_engine_tick(HWEngine *e) {
    if (!e) return 0;
    if (!e->attached) return 1;
    if (!target_guard(e, false)) {
        invalidate_position_scope(e);
        HWCleanupResult speed = restore_owned(e);
        HWCleanupResult climb = restore_climb_owned(e);
        HWCleanupResult fly = restore_fly_owned(e);
        bool ended = original_process_ended(e);
        pause_all_effects(e);
        if (speed == HW_CLEAN_UNCONFIRMED || climb == HW_CLEAN_UNCONFIRMED || fly == HW_CLEAN_UNCONFIRMED)
            return message(e, "Возврат настроек не подтверждён. Повтори выключение или перезапусти игру.");
        if (fly == HW_CLEAN_WAIT_LANDING) return message(e, "Приземлись: полёт выключится автоматически.");
        drop_connection(e);
        return message(e, ended ? "Игра закрыта. Выбери запущенный клиент." : "Процесс игры изменился. Эффекты выключены.");
    }
    if (recover_world_transition(e) && e->world_recovery) return !hw_engine_has_pending_restore(e);
    refresh_position_scope_tick(e);
    bool speed_pending = e->owns_write && !e->active;
    bool climb_pending = e->climb_owns_write && !e->climb_active;
    bool fly_pending = e->fly_owns_write && !e->fly_active;
    bool failed = false, waiting_landing = false, restored = false;
    if (speed_pending || climb_pending || fly_pending) {
        HWCleanupResult speed = speed_pending ? restore_owned(e) : HW_CLEAN_NONE;
        HWCleanupResult climb = climb_pending ? restore_climb_owned(e) : HW_CLEAN_NONE;
        HWCleanupResult fly = fly_pending ? restore_fly_owned(e) : HW_CLEAN_NONE;
        failed = speed == HW_CLEAN_UNCONFIRMED || climb == HW_CLEAN_UNCONFIRMED || fly == HW_CLEAN_UNCONFIRMED;
        waiting_landing = fly == HW_CLEAN_WAIT_LANDING;
        if (speed_pending) e->ready = speed == HW_CLEAN_ORIGINAL;
        if (climb_pending) e->climb_ready = climb == HW_CLEAN_ORIGINAL;
        if (fly_pending) e->fly_ready = fly == HW_CLEAN_ORIGINAL;
        restored = !failed && !waiting_landing;
    }
    if (e->ready || e->climb_ready || e->fly_ready) {
        Hw70938Player current = {0};
        if (e->player_bound) {
            if (!current_player(e, &current)) {
                /* A changing cache/read is not proof of another character.
                 * Permit a short read-only retry window before pausing. */
                if (++e->missing_context_ticks < 3) return 1;
                suspend_unavailable_reads(e);
                return message(e, "Данные персонажа временно недоступны. Ожидаю подтверждения возврата настроек.");
            }
            e->missing_context_ticks = 0;
            if (!player_generation_matches(&e->player, &current)) {
                HWCleanupResult speed = restore_owned(e);
                HWCleanupResult climb = restore_climb_owned(e);
                HWCleanupResult fly = restore_fly_owned(e);
                pause_all_effects(e);
                return message(e, speed == HW_CLEAN_UNCONFIRMED || climb == HW_CLEAN_UNCONFIRMED || fly == HW_CLEAN_UNCONFIRMED
                    ? "Персонаж сменился. Старые адреса не используются; возврат настроек не подтверждён."
                    : "Персонаж сменился. Повтори поиск.");
            }
            e->fly_airborne = (current.movementFlags190 & HW_FLYING) != 0 || player_advanced_flying(e, &current);
        }
        uint32_t row[10];
        if (e->ready && (!read_row(e, e->location, row) || !speed_state_matches(e, row))) {
            HWCleanupResult speed = restore_owned(e);
            e->active = e->ready = false;
            failed |= speed == HW_CLEAN_UNCONFIRMED;
            message(e, "Скорость изменилась. Ускорение остановлено.");
        }
        if (e->climb_ready && (!climb_span_matches(e) || !climb_data_matches(e, &current)
            || float_word(current.scalar2ec) != (e->climb_active ? e->climb_own : e->climb_original))) {
            HWCleanupResult climb = restore_climb_owned(e);
            e->climb_active = e->climb_ready = false;
            failed |= climb == HW_CLEAN_UNCONFIRMED;
            message(e, "Параметр подъёма изменился. Подъём остановлен.");
        }
        if (e->fly_ready) {
            bool permission = (current.movementFlags190 & HW_CAN_FLY) != 0;
            if (!fly_span_matches(e) || permission != e->fly_active) {
                bool withdrawn = e->fly_active && !permission;
                HWCleanupResult fly = restore_fly_owned(e);
                e->fly_active = e->fly_ready = false;
                e->fly_withdrawn = withdrawn;
                failed |= fly == HW_CLEAN_UNCONFIRMED;
                waiting_landing |= fly == HW_CLEAN_WAIT_LANDING;
                message(e, withdrawn ? "Игра сняла разрешение полёта. Полёт остановлен."
                                     : "Разрешение полёта изменилось в игре. Полёт остановлен.");
            }
        }
        /* Re-enable only the manual control after a withdrawn permission.
         * No flag is re-applied by tick; every new attempt is an explicit
         * user action with a fresh identity/hash check. */
        if (e->fly_withdrawn && e->ready && !e->fly_active && !e->fly_owns_write
            && e->profile && e->profile->flyLayoutVerified && e->profile->flightStopLayoutVerified
            && !(current.movementFlags190 & (HW_CAN_FLY | HW_FLYING | e->profile->positionForbiddenMask))
            && (current.movementFlags190 & e->profile->touchingGroundMask)
            && !player_advanced_flying(e, &current) && fly_span_matches(e)) e->fly_ready = true;
    }
    if (failed) return message(e, "Возврат настроек не подтверждён. Повтори выключение или перезапусти игру.");
    if (waiting_landing) message(e, "Приземлись: полёт выключится автоматически.");
    else if (restored) message(e, "Исходное значение восстановлено.");
    return 1;
}

int hw_engine_detach(HWEngine *e) {
    if (!e) return 0;
    if (e->reads_suspended) e->active = e->climb_active = e->fly_active = false;
    if (recover_world_transition(e) && e->world_recovery
        && (e->owns_write || e->climb_owns_write || e->fly_owns_write)) return 0;
    HWCleanupResult cleaned = restore_owned(e);
    HWCleanupResult climb_cleaned = restore_climb_owned(e);
    HWCleanupResult fly_cleaned = restore_fly_owned(e);
    if (cleaned == HW_CLEAN_UNCONFIRMED || climb_cleaned == HW_CLEAN_UNCONFIRMED || fly_cleaned == HW_CLEAN_UNCONFIRMED) {
        pause_all_effects(e);
        return message(e, "Возврат настроек не подтверждён. Повтори выключение или перезапусти игру.");
    }
    if (fly_cleaned == HW_CLEAN_WAIT_LANDING) {
        pause_all_effects(e);
        return message(e, "Приземлись перед закрытием: полёт ещё включён.");
    }
    drop_connection(e);
    message(e, "Отключено. Выбери запущенный WoW.");
    return 1;
}

const char *hw_engine_last_failure(const HWEngine *e) { (void)e; return NULL; }
void hw_engine_debug_text(HWEngine *e, char *out, size_t capacity) { (void)e; if (out && capacity) out[0] = 0; }
void hw_engine_cancel(HWEngine *e) { if (e) atomic_store(&e->cancelled, true); }
void hw_engine_reset_cancel(HWEngine *e) { if (e) atomic_store(&e->cancelled, false); }
int hw_engine_is_attached(const HWEngine *e) { return e && e->attached; }
int hw_engine_is_ready(const HWEngine *e) { return e && e->ready; }
int hw_engine_is_speed_ready(const HWEngine *e) { return e && e->ready; }
int hw_engine_is_active(const HWEngine *e) { return e && e->active; }
int hw_engine_has_pending_restore(const HWEngine *e) {
    return e && ((e->owns_write && !e->active) || (e->climb_owns_write && !e->climb_active)
        || (e->fly_owns_write && !e->fly_active));
}
int hw_engine_has_speed_pending_restore(const HWEngine *e) { return e && e->owns_write && !e->active; }
int hw_engine_is_climb_ready(const HWEngine *e) { return e && e->climb_ready; }
int hw_engine_is_climb_active(const HWEngine *e) { return e && e->climb_active; }
int hw_engine_has_climb_pending_restore(const HWEngine *e) { return e && e->climb_owns_write && !e->climb_active; }
int hw_engine_is_fly_ready(const HWEngine *e) { return e && e->fly_ready; }
int hw_engine_is_fly_active(const HWEngine *e) { return e && e->fly_active; }
int hw_engine_is_fly_airborne(const HWEngine *e) { return e && e->fly_airborne; }
int hw_engine_fly_was_withdrawn(const HWEngine *e) { return e && e->fly_withdrawn; }
int hw_engine_has_fly_pending_restore(const HWEngine *e) { return e && e->fly_owns_write && !e->fly_active; }
int hw_engine_set_fly(HWEngine *e, int enabled) {
    if (!e) return 0;
    if (!enabled) {
        if (e->reads_suspended) e->fly_active = false;
        if (recover_world_transition(e) && e->world_recovery && e->fly_owns_write) return 0;
        HWCleanupResult cleaned = restore_fly_owned(e);
        e->fly_active = false;
        if (cleaned == HW_CLEAN_UNCONFIRMED) {
            e->fly_ready = false;
            return message(e, "Выключение полёта не подтверждено. Повтори выключение или перезапусти игру.");
        }
        if (cleaned == HW_CLEAN_WAIT_LANDING) {
            e->fly_ready = false;
            message(e, "Приземлись: полёт выключится автоматически.");
            return 1;
        }
        message(e, "Полёт выключен. Исходное разрешение восстановлено.");
        return 1;
    }
    if (!e->fly_ready || hw_engine_has_pending_restore(e))
        return message(e, "Сначала подключись к персонажу и дождись поиска.");
    e->fly_withdrawn = false;
    Hw70938Player current;
    if (!fly_context(e, true, &current)
        || !!(current.movementFlags190 & HW_CAN_FLY) != e->fly_active
        || (!e->fly_active && ((current.movementFlags190 & HW_FLYING) || player_advanced_flying(e, &current)))) {
        HWCleanupResult cleaned = restore_fly_owned(e);
        e->fly_active = e->fly_ready = false;
        return message(e, cleaned == HW_CLEAN_UNCONFIRMED ? "Выключение полёта не подтверждено. Повтори выключение."
                 : cleaned == HW_CLEAN_WAIT_LANDING ? "Приземлись: полёт выключится автоматически."
                                                        : "Состояние персонажа изменилось. Повтори поиск.");
    }
    e->fly_active = e->fly_owns_write = true;
    if (!write_fly_flags(e, current.movementFlags190 | HW_CAN_FLY)
        || !fly_context(e, false, &current) || !(current.movementFlags190 & HW_CAN_FLY)) {
        HWCleanupResult cleaned = restore_fly_owned(e);
        e->fly_active = false;
        e->fly_ready = cleaned == HW_CLEAN_ORIGINAL;
        return message(e, cleaned == HW_CLEAN_UNCONFIRMED ? "Выключение полёта не подтверждено. Повтори выключение."
                 : cleaned == HW_CLEAN_WAIT_LANDING ? "Приземлись: полёт выключится автоматически."
                                                        : "Не удалось включить полёт. Изменение отменено.");
    }
    message(e, "Полёт разрешён. Нажми прыжок для проверки взлёта; выключай после приземления.");
    return 1;
}
int hw_engine_set_climb(HWEngine *e, int enabled) {
    if (!e) return 0;
    if (!enabled) {
        if (e->reads_suspended) e->climb_active = false;
        if (recover_world_transition(e) && e->world_recovery && e->climb_owns_write) return 0;
        HWCleanupResult cleaned = restore_climb_owned(e);
        e->climb_active = false;
        if (cleaned == HW_CLEAN_UNCONFIRMED) {
            e->climb_ready = false;
            return message(e, "Возврат подъёма не подтверждён. Повтори выключение или перезапусти игру.");
        }
        message(e, cleaned == HW_CLEAN_EXTERNAL ? "Параметр подъёма изменился извне. Перезапись не выполнялась."
                 : cleaned == HW_CLEAN_ENDED ? "Игра закрыта. Подъём выключен."
                                            : "Подъём выключен. Исходная высота шага восстановлена.");
        return 1;
    }
    if (!e->climb_ready || !e->ready || (e->owns_write && !e->active)
        || (e->climb_owns_write && !e->climb_active))
        return message(e, "Сначала подключись к персонажу и дождись поиска.");
    Hw70938Player current;
    uint32_t before = e->climb_active ? e->climb_own : e->climb_original;
    if (!context_matches(e, true)
        || !climb_context(e, false, &current) || float_word(current.scalar2ec) != before) {
        HWCleanupResult cleaned = restore_climb_owned(e);
        e->climb_active = e->climb_ready = false;
        return message(e, cleaned == HW_CLEAN_UNCONFIRMED
            ? "Возврат подъёма не подтверждён. Повтори выключение или перезапусти игру."
            : "Состояние персонажа изменилось. Повтори поиск.");
    }
    /* Modern counterpart of H-WoW's wall scalar: step allowance, not degrees.
     * Keep the prototype bounded instead of copying the old unbounded 90. */
    e->climb_own = float_word(word_float(e->climb_original) * 3.0f);
    e->climb_active = e->climb_owns_write = true;
    if (!write_climb_word(e, e->climb_own) || !climb_context(e, false, &current)
        || float_word(current.scalar2ec) != e->climb_own) {
        HWCleanupResult cleaned = restore_climb_owned(e);
        e->climb_active = false;
        e->climb_ready = cleaned == HW_CLEAN_ORIGINAL;
        return message(e, cleaned == HW_CLEAN_UNCONFIRMED
            ? "Возврат подъёма не подтверждён. Повтори выключение или перезапусти игру."
            : "Не удалось включить подъём. Изменение отменено.");
    }
    message(e, "Подъём включён: высота шага ×3. Проверь на крутом склоне; выключатель вернёт исходное значение.");
    return 1;
}
int32_t hw_engine_pid(const HWEngine *e) { return e ? e->pid : 0; }
int32_t hw_engine_build(const HWEngine *e) { return e ? (int32_t)e->build_number : 0; }
float hw_engine_multiplier(const HWEngine *e) { return e ? e->multiplier : 1; }
float hw_engine_current_speed(const HWEngine *e) { return e ? e->current_speed : 0; }
float hw_engine_current_flight_speed(const HWEngine *e) { return e ? e->current_flight_speed : 0; }
const char *hw_engine_message(const HWEngine *e) { return e ? e->message : "Не удалось создать приложение."; }

#ifdef HW_ENGINE_TEST
#include <assert.h>

static HWEngine *fixture_engine(HWTestTarget *target) {
    const HwClientProfile *profile = fixture_profile();
    assert(profile);
    memset(target, 0, sizeof(*target));
    target->valid = true;
    target->player = (Hw70938Player){.slide = 0x228000, .player = 0x120000,
        .movement = HW_TEST_BASE, .objectContext = 0x130000,
        .vtable = 0x228000 + profile->movementVtable,
        .preferredVtable = profile->movementVtable,
        .flags378 = 0x40 | profile->climbGateMask, .scalar2ec = 1, .radius2e4 = 0.30555555f,
        .modelScale170 = 2, .hover260 = 1};
    target->player.activeGUID[0] = 1;
    if (profile->collisionFlagsOffset)
        memcpy(target->bytes + profile->collisionFlagsOffset, &target->player.flags378, sizeof(target->player.flags378));
    memcpy(target->bytes + fixture_offset(0x238), client_baseline_row, HW_ROW_BYTES);
    memcpy(target->bytes + fixture_offset(0x2ec), &target->player.scalar2ec, sizeof(float));
    uint64_t grounded_flags = fixture_profile()->touchingGroundMask;
    memcpy(target->bytes + fixture_offset(0x190), &grounded_flags, sizeof(grounded_flags));
    test_target = target;
    HWEngine *e = hw_engine_create();
    assert(e);
    e->pid = 12345;
    e->build_number = fixture_build_number;
    e->profile = profile;
    e->attached = e->ready = e->player_bound = true;
    e->climb_ready = profile->climbLayoutVerified;
    e->fly_ready = profile->flyLayoutVerified;
    e->player = target->player;
    e->location = (HWLocation){HW_TEST_BASE + profile->runOffset, HW_TEST_BASE, sizeof(target->bytes)};
    memcpy(e->row, client_baseline_row, sizeof(e->row));
    for (size_t index = 0; index < HW_SPEED_WORD_COUNT; ++index) {
        uint32_t original = client_baseline_row[speed_row_indices[index]];
        e->speed_words[index] = (HWSpeedWord){.original = original, .own = original};
    }
    observe_speeds(e, e->row);
    e->climb_original = e->climb_own = float_word(1);
    HWWorldScope scope;
    assert(world_scope(e, &e->player, &scope));
    observe_world_scope(e, &scope);
    return e;
}

static uint32_t fixture_word(const HWTestTarget *target, size_t offset) {
    uint32_t word;
    memcpy(&word, target->bytes + fixture_offset(offset), sizeof(word));
    return word;
}

static uint64_t fixture_flags(const HWTestTarget *target) {
    uint64_t flags;
    memcpy(&flags, target->bytes + fixture_offset(0x190), sizeof(flags));
    return flags;
}

static void fixture_set_advanced(HWTestTarget *target) {
    const HwClientProfile *p = fixture_profile();
    uint64_t flags = fixture_flags(target) | p->advancedFlyingMask;
    memcpy(target->bytes + p->flagsOffset, &flags, sizeof(flags));
    if (p->advancedFlyingExtraMask) {
        uint32_t extra = p->advancedFlyingExtraMask;
        memcpy(target->bytes + p->flagsExtraOffset, &extra, sizeof(extra));
    }
}

static void fixture_speeds(HWEngine *e, HWTestTarget *target, float run, float flight);

static void flight_lifecycle_fixtures(void) {
    HWTestTarget target;
    HWEngine *e = fixture_engine(&target);
    assert(hw_engine_set_fly(e, 1));
    assert(fixture_flags(&target) == (fixture_profile()->touchingGroundMask | HW_CAN_FLY));
    uint64_t game_flags = fixture_flags(&target) | UINT64_C(0x100004);
    memcpy(target.bytes + fixture_offset(0x190), &game_flags, sizeof(game_flags));
    assert(hw_engine_tick(e) && hw_engine_is_fly_active(e));
    assert(hw_engine_set_speed(e, 2) && hw_engine_set_climb(e, 1));
    assert(hw_engine_set_fly(e, 0));
    assert(hw_engine_is_active(e) && hw_engine_is_climb_active(e));
    assert(fixture_flags(&target) == (game_flags & ~HW_CAN_FLY));
    assert(hw_engine_set_fly(e, 1) && hw_engine_detach(e));
    assert(fixture_word(&target, 0x23c) == float_word(7));
    assert(fixture_word(&target, 0x2ec) == float_word(1));
    assert(fixture_flags(&target) == (game_flags & ~HW_CAN_FLY));
    hw_engine_destroy(e);

    /* Native ground contact may coexist with active flight. Idle ground exit
     * clears flight state and our permission while preserving every other bit. */
    e = fixture_engine(&target);
    assert(hw_engine_set_fly(e, 1) && hw_engine_set_speed(e, 2) && hw_engine_set_climb(e, 1));
    game_flags = fixture_flags(&target) | HW_FLYING | UINT64_C(0x100004);
    memcpy(target.bytes + fixture_offset(0x190), &game_flags, sizeof(game_flags));
    assert(hw_engine_set_fly(e, 0));
    assert(!hw_engine_has_fly_pending_restore(e));
    assert(fixture_flags(&target) == (game_flags & ~(HW_CAN_FLY | HW_FLYING)));
    assert(hw_engine_is_active(e) && hw_engine_is_climb_active(e));
    assert(hw_engine_detach(e));
    hw_engine_destroy(e);

    /* Permission first, then native flight, then factor changes: Speed owns
     * only its two scalars and must not interrupt a native flying state. */
    e = fixture_engine(&target);
    fixture_speeds(e, &target, 5.5f, 8);
    assert(hw_engine_set_fly(e, 1));
    uint64_t airborne = (fixture_flags(&target) | HW_FLYING) & ~fixture_profile()->touchingGroundMask;
    memcpy(target.bytes + fixture_offset(0x190), &airborne, sizeof(airborne));
    assert(hw_engine_set_speed(e, 4) && hw_engine_tick(e));
    assert(hw_engine_is_fly_active(e) && hw_engine_is_fly_airborne(e));
    unsigned permission_writes = target.fly_writes;
    assert(hw_engine_set_speed(e, 10) && hw_engine_tick(e));
    assert(fixture_flags(&target) == airborne && target.fly_writes == permission_writes);
    assert(fixture_word(&target, 0x23c) == float_word(55)
        && fixture_word(&target, 0x250) == float_word(80));
    assert(hw_engine_disable(e));
    assert(hw_engine_is_fly_active(e) && fixture_flags(&target) == airborne);
    assert(fixture_word(&target, 0x23c) == float_word(5.5f)
        && fixture_word(&target, 0x250) == float_word(8));
    assert(hw_engine_set_speed(e, 2) && hw_engine_set_fly(e, 0));
    assert(hw_engine_is_active(e) && hw_engine_has_fly_pending_restore(e));
    assert(hw_engine_tick(e) && hw_engine_is_active(e));
    airborne = (airborne & ~HW_FLYING) | fixture_profile()->touchingGroundMask;
    memcpy(target.bytes + fixture_offset(0x190), &airborne, sizeof(airborne));
    assert(hw_engine_tick(e) && !hw_engine_has_fly_pending_restore(e));
    assert(hw_engine_is_active(e) && !(fixture_flags(&target) & HW_CAN_FLY));
    assert(fixture_word(&target, 0x23c) == float_word(11)
        && fixture_word(&target, 0x250) == float_word(16));
    assert(hw_engine_disable(e) && hw_engine_detach(e));
    hw_engine_destroy(e);

    /* The app owns only permission: native flight is never forcibly cleared. */
    e = fixture_engine(&target);
    assert(hw_engine_set_fly(e, 1) && hw_engine_set_speed(e, 2));
    game_flags = fixture_flags(&target) | HW_FLYING | (UINT64_C(1) << 21);
    memcpy(target.bytes + fixture_offset(0x190), &game_flags, sizeof(game_flags));
    unsigned writes = target.fly_writes;
    assert(hw_engine_set_fly(e, 0));
    assert(hw_engine_has_fly_pending_restore(e) && !hw_engine_is_fly_active(e));
    assert(hw_engine_is_active(e) && target.fly_writes == writes);
    assert(hw_engine_tick(e) && hw_engine_is_active(e));
    assert(fixture_flags(&target) == game_flags && target.fly_writes == writes);
    assert(!hw_engine_detach(e));
    assert(fixture_word(&target, 0x23c) == float_word(7));
    assert(hw_engine_has_fly_pending_restore(e) && hw_engine_is_attached(e));
    game_flags &= ~(HW_FLYING | (UINT64_C(1) << 21));
    memcpy(target.bytes + fixture_offset(0x190), &game_flags, sizeof(game_flags));
    assert(hw_engine_tick(e) && !hw_engine_has_pending_restore(e));
    assert(fixture_flags(&target) == (game_flags & ~HW_CAN_FLY));
    assert(hw_engine_detach(e));
    hw_engine_destroy(e);

    /* Foreign permission revocation, failure, and identity loss are separate. */
    e = fixture_engine(&target);
    target.fail_fly_write = true;
    assert(!hw_engine_set_fly(e, 1));
    assert(!hw_engine_has_fly_pending_restore(e) && !(fixture_flags(&target) & HW_CAN_FLY));
    target.fail_fly_write = false;
    assert(hw_engine_set_fly(e, 1));
    game_flags = fixture_flags(&target) & ~HW_CAN_FLY;
    memcpy(target.bytes + fixture_offset(0x190), &game_flags, sizeof(game_flags));
    writes = target.fly_writes;
    assert(hw_engine_tick(e) && !hw_engine_is_fly_active(e));
    assert(target.fly_writes == writes && !hw_engine_has_pending_restore(e));
    assert(hw_engine_detach(e));
    hw_engine_destroy(e);

    e = fixture_engine(&target);
    target.fail_fly_readback = true;
    assert(!hw_engine_set_fly(e, 1));
    assert(hw_engine_has_fly_pending_restore(e) && (fixture_flags(&target) & HW_CAN_FLY));
    target.unstable = false;
    assert(hw_engine_tick(e) && !hw_engine_has_fly_pending_restore(e));
    assert(!(fixture_flags(&target) & HW_CAN_FLY));
    assert(hw_engine_set_fly(e, 1));
    fixture_set_advanced(&target);
    game_flags = fixture_flags(&target);
    writes = target.fly_writes;
    assert(hw_engine_set_fly(e, 0) && hw_engine_has_fly_pending_restore(e));
    assert(target.fly_writes == writes && fixture_flags(&target) == game_flags);
    target.ended = true;
    assert(hw_engine_detach(e) && target.fly_writes == writes);
    hw_engine_destroy(e);

    e = fixture_engine(&target);
    assert(hw_engine_set_fly(e, 1) && hw_engine_set_speed(e, 2));
    target.unstable = true;
    assert(hw_engine_tick(e) && hw_engine_is_fly_active(e) && hw_engine_is_active(e));
    assert(hw_engine_tick(e) && hw_engine_is_fly_active(e));
    target.unstable = false;
    assert(hw_engine_tick(e) && hw_engine_is_fly_active(e));
    target.player.activeGUID[0] ^= 1u;
    writes = target.fly_writes;
    assert(!hw_engine_tick(e));
    assert(target.fly_writes == writes && hw_engine_has_fly_pending_restore(e));
    target.ended = true;
    assert(hw_engine_detach(e));
    hw_engine_destroy(e);
    test_target = NULL;
}

static void effect_lifecycle_fixtures(void) {
    HWTestTarget target;
    HWEngine *e = fixture_engine(&target);
    unsigned char original[sizeof(target.bytes)];
    memcpy(original, target.bytes, sizeof(original));
    assert(hw_engine_set_speed(e, 2) && hw_engine_set_climb(e, 1));
    assert(hw_engine_is_active(e) && hw_engine_is_climb_active(e));
    assert(fixture_word(&target, 0x23c) == float_word(14));
    assert(fixture_word(&target, 0x2ec) == float_word(3));
    assert(hw_engine_tick(e));
    assert(!hw_engine_discover(e, NULL, NULL));
    assert(!hw_engine_calibrate_position(e, 1, 2));
    assert(hw_engine_disable(e));
    assert(!hw_engine_is_active(e) && hw_engine_is_climb_active(e));
    assert(fixture_word(&target, 0x23c) == float_word(7));
    assert(fixture_word(&target, 0x2ec) == float_word(3));
    assert(hw_engine_set_speed(e, 3));
    assert(hw_engine_set_climb(e, 0));
    assert(hw_engine_is_active(e) && !hw_engine_is_climb_active(e));
    assert(fixture_word(&target, 0x23c) == float_word(21));
    assert(fixture_word(&target, 0x2ec) == float_word(1));
    assert(hw_engine_set_climb(e, 1) && hw_engine_detach(e));
    assert(!memcmp(original, target.bytes, sizeof(original)));
    hw_engine_destroy(e);

    /* One failed cleanup must not prevent the other cleanup from running. */
    e = fixture_engine(&target);
    assert(hw_engine_set_speed(e, 2) && hw_engine_set_climb(e, 1));
    target.fail_climb_write = true;
    assert(!hw_engine_detach(e));
    assert(fixture_word(&target, 0x23c) == float_word(7));
    assert(fixture_word(&target, 0x2ec) == float_word(3));
    assert(hw_engine_is_attached(e) && hw_engine_has_pending_restore(e));
    assert(!hw_engine_has_speed_pending_restore(e) && hw_engine_has_climb_pending_restore(e));
    const HwClientProfile *owned_profile = e->profile;
    pid_t owned_pid = e->pid;
    assert(!hw_engine_attach(e, 54321));
    assert(e->profile == owned_profile && e->pid == owned_pid && e->climb_owns_write);
    assert(!hw_engine_discover(e, NULL, NULL));
    target.fail_climb_write = false;
    assert(hw_engine_set_climb(e, 0) && hw_engine_detach(e));
    hw_engine_destroy(e);

    /* Foreign scalar is left untouched even after a geometry change. */
    e = fixture_engine(&target);
    assert(hw_engine_set_speed(e, 2) && hw_engine_set_climb(e, 1));
    uint32_t foreign = float_word(2);
    memcpy(target.bytes + fixture_offset(0x2ec), &foreign, sizeof(foreign));
    target.player.radius2e4 = 0.75f;
    unsigned writes = target.climb_writes;
    assert(hw_engine_set_climb(e, 0));
    assert(target.climb_writes == writes && fixture_word(&target, 0x2ec) == foreign);
    assert(hw_engine_is_active(e) && !hw_engine_has_climb_pending_restore(e));
    assert(hw_engine_detach(e));
    hw_engine_destroy(e);

    /* A replacement character is never written using old ownership. */
    e = fixture_engine(&target);
    assert(hw_engine_set_speed(e, 2) && hw_engine_set_climb(e, 1));
    target.player.activeGUID[0] = 2;
    unsigned speed_writes = target.speed_writes;
    writes = target.climb_writes;
    assert(hw_engine_detach(e));
    assert(target.speed_writes == speed_writes && target.climb_writes == writes);
    assert(!hw_engine_has_pending_restore(e) && !hw_engine_is_attached(e));
    assert(hw_engine_detach(e));
    assert(target.speed_writes == speed_writes && target.climb_writes == writes);
    hw_engine_destroy(e);

    /* Failed initial write is recognized as original and leaves speed on. */
    e = fixture_engine(&target);
    assert(hw_engine_set_speed(e, 2));
    target.fail_climb_write = true;
    assert(!hw_engine_set_climb(e, 1));
    assert(hw_engine_is_active(e) && !hw_engine_is_climb_active(e));
    assert(!hw_engine_has_climb_pending_restore(e));
    target.fail_climb_write = false;
    assert(hw_engine_detach(e));
    hw_engine_destroy(e);
    test_target = NULL;
}

static void fixture_speeds(HWEngine *e, HWTestTarget *target, float run, float flight) {
    assert(!e->owns_write && !e->active);
    e->row[1] = float_word(run);
    e->row[6] = float_word(flight);
    assert(supported_baseline_row(e->row));
    memcpy(target->bytes + fixture_offset(0x238), e->row, sizeof(e->row));
    for (size_t index = 0; index < HW_SPEED_WORD_COUNT; ++index) {
        uint32_t original = e->row[speed_row_indices[index]];
        e->speed_words[index] = (HWSpeedWord){.original = original, .own = original};
    }
    observe_speeds(e, e->row);
}

static void paired_speed_lifecycle_fixtures(void) {
    HWTestTarget target;
    HWEngine *e = fixture_engine(&target);
    fixture_speeds(e, &target, 7.14f, 12.5f);
    assert(hw_engine_set_speed(e, 10));
    assert(hw_engine_is_active(e) && e->speed_words[HW_SPEED_RUN].owns && e->speed_words[HW_SPEED_FLIGHT].owns);
    assert(fixture_word(&target, 0x23c) == float_word(7.14f * 10));
    assert(fixture_word(&target, 0x250) == float_word(125));
    assert(hw_engine_current_flight_speed(e) == 125);
    assert(!hw_engine_set_speed(e, 10.01f) && !hw_engine_set_speed(e, 0.99f));
    assert(!hw_engine_set_speed(e, NAN) && hw_engine_multiplier(e) == 10);
    assert(hw_engine_set_climb(e, 1) && hw_engine_tick(e));
    assert(hw_engine_set_fly(e, 1) && hw_engine_set_fly(e, 0));
    assert(hw_engine_is_active(e) && hw_engine_is_climb_active(e));
    assert(fixture_word(&target, 0x23c) == float_word(7.14f * 10)
        && fixture_word(&target, 0x250) == float_word(125));
    assert(hw_engine_set_speed(e, 3));
    assert(fixture_word(&target, 0x23c) == float_word(7.14f * 3)
        && fixture_word(&target, 0x250) == float_word(37.5f));
    assert(hw_engine_set_fly(e, 1) && hw_engine_disable(e));
    assert(hw_engine_is_fly_active(e) && hw_engine_is_climb_active(e));
    assert(fixture_word(&target, 0x23c) == float_word(7.14f)
        && fixture_word(&target, 0x250) == float_word(12.5f));
    assert(hw_engine_current_flight_speed(e) == 12.5f);
    assert(hw_engine_detach(e));
    hw_engine_destroy(e);

    /* The first failed write does not commit an active pair or touch flight. */
    e = fixture_engine(&target);
    target.fail_speed_write = true;
    assert(!hw_engine_set_speed(e, 2));
    assert(!hw_engine_is_active(e) && !hw_engine_has_speed_pending_restore(e));
    assert(target.run_writes == 1 && target.flight_speed_writes == 0);
    assert(fixture_word(&target, 0x23c) == float_word(7)
        && fixture_word(&target, 0x250) == float_word(7));
    target.fail_speed_write = false;
    assert(hw_engine_detach(e));
    hw_engine_destroy(e);

    /* Flight write failure rolls back the already-written run word. */
    e = fixture_engine(&target);
    target.fail_flight_speed_write = true;
    assert(!hw_engine_set_speed(e, 2));
    assert(!hw_engine_is_active(e) && !hw_engine_has_speed_pending_restore(e));
    assert(target.run_writes == 2 && target.flight_speed_writes == 1);
    assert(fixture_word(&target, 0x23c) == float_word(7)
        && fixture_word(&target, 0x250) == float_word(7));
    target.fail_flight_speed_write = false;
    assert(hw_engine_detach(e));
    hw_engine_destroy(e);

    /* Cleanup always attempts the other word after one restore fails. */
    for (size_t failed = 0; failed < HW_SPEED_WORD_COUNT; ++failed) {
        e = fixture_engine(&target);
        assert(hw_engine_set_speed(e, 2));
        target.fail_speed_write = failed == HW_SPEED_RUN;
        target.fail_flight_speed_write = failed == HW_SPEED_FLIGHT;
        assert(!hw_engine_disable(e));
        assert(hw_engine_has_speed_pending_restore(e) && !hw_engine_is_active(e));
        for (size_t index = 0; index < HW_SPEED_WORD_COUNT; ++index) {
            size_t offset = 0x238 + speed_row_indices[index] * sizeof(uint32_t);
            assert(fixture_word(&target, offset) == float_word(index == failed ? 14 : 7));
            assert(e->speed_words[index].owns == (index == failed));
        }
        unsigned restored_writes = failed == HW_SPEED_RUN ? target.flight_speed_writes : target.run_writes;
        target.fail_speed_write = target.fail_flight_speed_write = false;
        assert(hw_engine_disable(e) && !hw_engine_has_speed_pending_restore(e));
        assert((failed == HW_SPEED_RUN ? target.flight_speed_writes : target.run_writes) == restored_writes);
        assert(hw_engine_detach(e));
        hw_engine_destroy(e);
    }

    /* A failed factor change retains an old flight value as owned after the
     * new run value was successfully written and then rolled back. */
    e = fixture_engine(&target);
    assert(hw_engine_set_speed(e, 2));
    target.fail_flight_speed_write = true;
    assert(!hw_engine_set_speed(e, 3));
    assert(fixture_word(&target, 0x23c) == float_word(7)
        && fixture_word(&target, 0x250) == float_word(14));
    assert(!e->speed_words[HW_SPEED_RUN].owns && e->speed_words[HW_SPEED_FLIGHT].owns);
    assert(e->speed_words[HW_SPEED_FLIGHT].previous == float_word(14)
        && e->speed_words[HW_SPEED_FLIGHT].own == float_word(21)
        && e->speed_words[HW_SPEED_FLIGHT].pending_previous);
    target.fail_flight_speed_write = false;
    assert(hw_engine_disable(e) && fixture_word(&target, 0x250) == float_word(7));
    assert(hw_engine_detach(e));
    hw_engine_destroy(e);

    /* Readback loss after either write keeps both attempted/previous words
     * until a later verified cleanup can distinguish which write committed. */
    for (size_t failed = 0; failed < HW_SPEED_WORD_COUNT; ++failed) {
        e = fixture_engine(&target);
        assert(hw_engine_set_speed(e, 2));
        target.fail_run_readback = failed == HW_SPEED_RUN;
        target.fail_flight_speed_readback = failed == HW_SPEED_FLIGHT;
        assert(!hw_engine_set_speed(e, 3));
        assert(hw_engine_has_speed_pending_restore(e) && !hw_engine_is_active(e));
        assert(fixture_word(&target, 0x23c) == float_word(21));
        assert(fixture_word(&target, 0x250) == float_word(failed == HW_SPEED_RUN ? 14 : 21));
        for (size_t index = 0; index < HW_SPEED_WORD_COUNT; ++index) {
            assert(e->speed_words[index].owns && e->speed_words[index].pending_previous);
            assert(e->speed_words[index].own == float_word(21)
                && e->speed_words[index].previous == float_word(14));
        }
        target.unstable = false;
        assert(hw_engine_disable(e) && !hw_engine_has_speed_pending_restore(e));
        assert(fixture_word(&target, 0x23c) == float_word(7)
            && fixture_word(&target, 0x250) == float_word(7));
        assert(hw_engine_detach(e));
        hw_engine_destroy(e);
    }

    /* One externally replaced speed stops the pair, preserves that foreign
     * value, restores only the other word, and leaves Climb/Fly enabled. */
    for (size_t foreign_index = 0; foreign_index < HW_SPEED_WORD_COUNT; ++foreign_index) {
        e = fixture_engine(&target);
        fixture_speeds(e, &target, 7, 11);
        assert(hw_engine_set_speed(e, 2) && hw_engine_set_climb(e, 1) && hw_engine_set_fly(e, 1));
        uint32_t foreign = float_word(foreign_index == HW_SPEED_RUN ? 19 : 41);
        size_t offset = 0x238 + speed_row_indices[foreign_index] * sizeof(uint32_t);
        memcpy(target.bytes + fixture_offset(offset), &foreign, sizeof(foreign));
        unsigned own_writes = foreign_index == HW_SPEED_RUN ? target.run_writes : target.flight_speed_writes;
        assert(hw_engine_tick(e));
        assert(!hw_engine_is_active(e) && !hw_engine_has_speed_pending_restore(e));
        assert(hw_engine_is_climb_active(e) && hw_engine_is_fly_active(e));
        assert(fixture_word(&target, offset) == foreign);
        assert((foreign_index == HW_SPEED_RUN ? target.run_writes : target.flight_speed_writes) == own_writes);
        size_t other = 1 - foreign_index;
        assert(fixture_word(&target, 0x238 + speed_row_indices[other] * sizeof(uint32_t))
            == e->speed_words[other].original);
        assert(hw_engine_detach(e) && fixture_word(&target, offset) == foreign);
        hw_engine_destroy(e);
    }

    /* An external run value remains external even when the other restore
     * needs another attempt; a later success cannot revive stale baselines. */
    e = fixture_engine(&target);
    assert(hw_engine_set_speed(e, 2));
    uint32_t foreign_run = float_word(19);
    memcpy(target.bytes + fixture_offset(0x23c), &foreign_run, sizeof(foreign_run));
    target.fail_flight_speed_write = true;
    unsigned run_writes = target.run_writes;
    assert(!hw_engine_tick(e));
    assert(!e->speed_words[HW_SPEED_RUN].owns && e->speed_words[HW_SPEED_FLIGHT].owns);
    assert(e->speed_external && hw_engine_has_speed_pending_restore(e));
    target.fail_flight_speed_write = false;
    assert(hw_engine_disable(e) && !hw_engine_has_speed_pending_restore(e));
    assert(!hw_engine_is_ready(e) && target.run_writes == run_writes);
    assert(fixture_word(&target, 0x23c) == foreign_run
        && fixture_word(&target, 0x250) == float_word(7));
    assert(hw_engine_detach(e));
    hw_engine_destroy(e);

    /* Unknown neighboring bytes prevent both speed restores until the exact
     * captured context returns; no unknown allocation is overwritten. */
    e = fixture_engine(&target);
    assert(hw_engine_set_speed(e, 2) && hw_engine_set_fly(e, 1));
    uint32_t changed = client_baseline_row[2] ^ 1u;
    memcpy(target.bytes + fixture_offset(0x240), &changed, sizeof(changed));
    unsigned writes = target.speed_writes;
    assert(!hw_engine_tick(e));
    assert(hw_engine_has_speed_pending_restore(e) && target.speed_writes == writes);
    assert(hw_engine_is_fly_active(e));
    memcpy(target.bytes + fixture_offset(0x240), &client_baseline_row[2], sizeof(changed));
    assert(hw_engine_disable(e) && hw_engine_detach(e));
    hw_engine_destroy(e);

    e = fixture_engine(&target);
    fixture_speeds(e, &target, 200, 150);
    assert(hw_engine_set_speed(e, 10));
    assert(hw_engine_current_speed(e) == 2000 && hw_engine_current_flight_speed(e) == 1500);
    assert(hw_engine_disable(e) && hw_engine_detach(e));
    hw_engine_destroy(e);
    test_target = NULL;
}

static void fixture_xyz(HWTestTarget *target, float x, float y, float z) {
    const float xyz[3] = {x, y, z};
    memcpy(target->bytes + fixture_offset(0x20), xyz, sizeof(xyz));
}

static HWPosition fixture_read_position(HWEngine *e) {
    HWPosition position;
    assert(hw_engine_read_position(e, &position));
    assert(position.generation && position.generation == hw_engine_position_generation(e));
    return position;
}

static void world_transition_fixtures(void) {
    HWTestTarget target;
    HWEngine *e = fixture_engine(&target);
    HWPosition old = fixture_read_position(e);
    assert(hw_engine_set_speed(e, 2) && hw_engine_set_climb(e, 1) && hw_engine_set_fly(e, 1));
    target.player.objectContext += 0x1000;
    target.mapID = 571;
    assert(hw_engine_tick(e) && hw_engine_is_attached(e) && hw_engine_is_ready(e));
    assert(!hw_engine_is_active(e) && !hw_engine_is_climb_active(e) && !hw_engine_is_fly_active(e));
    assert(!hw_engine_has_pending_restore(e) && !e->world_recovery);
    assert(e->player.objectContext == target.player.objectContext && e->observed_map == 571);
    assert(fixture_word(&target, 0x23c) == float_word(7)
        && fixture_word(&target, 0x250) == float_word(7)
        && fixture_word(&target, 0x2ec) == float_word(1) && !(fixture_flags(&target) & HW_CAN_FLY));
    assert(!hw_engine_teleport(e, &old) && !target.position_writes);
    old = fixture_read_position(e);
    assert(old.mapID == 571);
    assert(hw_engine_set_speed(e, 2) && hw_engine_set_fly(e, 1));
    target.mapID = 0; /* Valid map zero; no pointer/context change. */
    assert(hw_engine_tick(e) && hw_engine_is_ready(e) && !hw_engine_has_pending_restore(e));
    assert(!hw_engine_is_active(e) && !hw_engine_is_fly_active(e) && e->observed_map == 0);
    assert(!hw_engine_teleport(e, &old) && !target.position_writes);
    assert(fixture_read_position(e).mapID == 0);
    assert(hw_engine_detach(e)); hw_engine_destroy(e);

    /* Boarding and leaving a ship/zeppelin are world-scope handoffs even when
     * map, physical allocation and root metadata remain unchanged. */
    e = fixture_engine(&target);
    assert(hw_engine_set_speed(e, 2) && hw_engine_set_fly(e, 1));
    old = fixture_read_position(e);
    uint64_t parent[2] = {0x1234, 0x5678};
    memcpy(target.bytes + fixture_profile()->parentGUIDOffset, parent, sizeof(parent));
    assert(hw_engine_tick(e) && hw_engine_is_ready(e) && !hw_engine_has_pending_restore(e));
    assert(!hw_engine_is_active(e) && !hw_engine_is_fly_active(e));
    assert(!hw_engine_read_position(e, &old));
    unsigned speed_writes = target.speed_writes, fly_writes = target.fly_writes;
    memset(target.bytes + fixture_profile()->parentGUIDOffset, 0, sizeof(parent));
    assert(hw_engine_tick(e) && hw_engine_is_ready(e) && !hw_engine_has_pending_restore(e));
    assert(target.speed_writes == speed_writes && target.fly_writes == fly_writes);
    assert(fixture_read_position(e).mapID == 0 && !target.position_writes);
    assert(hw_engine_detach(e)); hw_engine_destroy(e);

    /* A fully verified replacement actor retires old ownership without any
     * write to the reused/new current object. Its baselines are read afresh. */
    e = fixture_engine(&target);
    assert(hw_engine_set_speed(e, 2) && hw_engine_set_climb(e, 1) && hw_engine_set_fly(e, 1));
    target.player.activeGUID[0] = 2;
    target.player.player += 0x1000;
    memcpy(target.bytes + fixture_offset(0x238), client_baseline_row, sizeof(client_baseline_row));
    uint32_t scalar = float_word(1);
    memcpy(target.bytes + fixture_offset(0x2ec), &scalar, sizeof(scalar));
    uint64_t flags = fixture_profile()->touchingGroundMask;
    memcpy(target.bytes + fixture_profile()->flagsOffset, &flags, sizeof(flags));
    unsigned char replacement[sizeof(target.bytes)];
    memcpy(replacement, target.bytes, sizeof(replacement));
    speed_writes = target.speed_writes; fly_writes = target.fly_writes;
    unsigned climb_writes = target.climb_writes;
    assert(hw_engine_tick(e) && hw_engine_is_ready(e) && !hw_engine_has_pending_restore(e));
    assert(!hw_engine_is_active(e) && !hw_engine_is_climb_active(e) && !hw_engine_is_fly_active(e));
    assert(!memcmp(target.bytes, replacement, sizeof(replacement)));
    assert(target.speed_writes == speed_writes && target.fly_writes == fly_writes
        && target.climb_writes == climb_writes && e->player.player == target.player.player);
    assert(hw_engine_detach(e)); hw_engine_destroy(e);

    /* A long read gap is observation loss, not an Off request. Resuming the
     * identical world keeps all applied features and performs no writes. */
    e = fixture_engine(&target);
    assert(hw_engine_set_speed(e, 2) && hw_engine_set_fly(e, 1) && hw_engine_set_climb(e, 1));
    speed_writes = target.speed_writes; fly_writes = target.fly_writes;
    climb_writes = target.climb_writes;
    target.unstable = true;
    assert(hw_engine_tick(e) && hw_engine_tick(e));
    assert(!hw_engine_tick(e) && e->reads_suspended && !hw_engine_has_pending_restore(e));
    assert(hw_engine_tick(e) && hw_engine_tick(e) && hw_engine_tick(e));
    assert(!hw_engine_is_ready(e) && e->suspended_speed_ready && e->suspended_climb_ready
        && e->suspended_fly_ready);
    assert(target.speed_writes == speed_writes && target.fly_writes == fly_writes
        && target.climb_writes == climb_writes);
    target.unstable = false;
    assert(hw_engine_tick(e) && hw_engine_is_ready(e) && !hw_engine_has_pending_restore(e));
    assert(hw_engine_is_active(e) && hw_engine_is_fly_active(e) && hw_engine_is_climb_active(e));
    assert(target.speed_writes == speed_writes && target.fly_writes == fly_writes
        && target.climb_writes == climb_writes && !e->reads_suspended);
    assert(hw_engine_detach(e)); hw_engine_destroy(e);

    /* Off during a gap is a real pending request, never resumed as active.
     * Other features keep their intent and no boost/permission is reapplied. */
    e = fixture_engine(&target);
    assert(hw_engine_set_speed(e, 2) && hw_engine_set_fly(e, 1));
    speed_writes = target.speed_writes; fly_writes = target.fly_writes;
    target.unstable = true;
    assert(hw_engine_tick(e) && hw_engine_tick(e) && !hw_engine_tick(e));
    assert(!hw_engine_set_fly(e, 0) && hw_engine_has_fly_pending_restore(e));
    assert(hw_engine_is_active(e) && !hw_engine_is_fly_active(e));
    target.unstable = false;
    assert(hw_engine_tick(e) && hw_engine_is_active(e) && !hw_engine_is_fly_active(e));
    assert(!hw_engine_has_pending_restore(e) && target.speed_writes == speed_writes
        && target.fly_writes == fly_writes + 1 && !(fixture_flags(&target) & HW_CAN_FLY));
    assert(hw_engine_detach(e)); hw_engine_destroy(e);

    e = fixture_engine(&target);
    assert(hw_engine_set_speed(e, 2) && hw_engine_set_fly(e, 1));
    target.unstable = true;
    assert(hw_engine_tick(e) && hw_engine_tick(e) && !hw_engine_tick(e));
    assert(!hw_engine_disable(e) && hw_engine_has_speed_pending_restore(e));
    target.fail_speed_write = true;
    target.unstable = false;
    assert(!hw_engine_tick(e) && hw_engine_has_speed_pending_restore(e));
    assert(!hw_engine_is_active(e) && hw_engine_is_fly_active(e));
    target.fail_speed_write = false;
    assert(hw_engine_tick(e) && !hw_engine_has_pending_restore(e));
    assert(!hw_engine_is_active(e) && hw_engine_is_fly_active(e));
    assert(fixture_word(&target, 0x23c) == float_word(7));
    assert(hw_engine_detach(e)); hw_engine_destroy(e);

    /* One provisional changed root followed by churn is not a confirmed world
     * transition. If the original full scope returns, intent resumes unchanged. */
    e = fixture_engine(&target);
    assert(hw_engine_set_speed(e, 2) && hw_engine_set_fly(e, 1));
    uint64_t original_context = target.player.objectContext;
    target.player.objectContext += 0x1000;
    target.change_context_identity_read = target.identity_reads + 2;
    speed_writes = target.speed_writes; fly_writes = target.fly_writes;
    assert(recover_world_transition(e) && e->reads_suspended && e->owns_write
        && !hw_engine_has_pending_restore(e) && hw_engine_is_active(e));
    target.player.objectContext = original_context;
    assert(hw_engine_tick(e) && hw_engine_is_ready(e) && hw_engine_is_active(e)
        && hw_engine_is_fly_active(e) && !hw_engine_has_pending_restore(e));
    assert(target.speed_writes == speed_writes && target.fly_writes == fly_writes);
    assert(hw_engine_detach(e)); hw_engine_destroy(e);

    e = fixture_engine(&target);
    assert(hw_engine_set_speed(e, 2));
    target.player.objectContext += 0x1000;
    target.change_context_identity_read = target.identity_reads + 2;
    speed_writes = target.speed_writes;
    assert(recover_world_transition(e) && e->owns_write && e->reads_suspended
        && !hw_engine_has_pending_restore(e) && hw_engine_is_active(e)
        && target.speed_writes == speed_writes);
    assert(hw_engine_tick(e) && hw_engine_is_ready(e) && !hw_engine_has_pending_restore(e));
    assert(!hw_engine_is_active(e));
    assert(hw_engine_detach(e)); hw_engine_destroy(e);

    e = fixture_engine(&target);
    assert(hw_engine_set_speed(e, 2));
    target.player.objectContext += 0x1000;
    target.hash_changed = true;
    speed_writes = target.speed_writes;
    assert(recover_world_transition(e) && e->owns_write && e->reads_suspended
        && !hw_engine_has_pending_restore(e) && hw_engine_is_active(e)
        && target.speed_writes == speed_writes);
    target.hash_changed = false;
    assert(hw_engine_tick(e) && hw_engine_is_ready(e) && !hw_engine_has_pending_restore(e));
    assert(hw_engine_detach(e)); hw_engine_destroy(e);

    /* Server replacement of nonowned anchors and both speed values proves
     * that our old words are gone. Read-only release must not require the
     * old row geometry or keep a phantom restore pending forever. */
    e = fixture_engine(&target);
    assert(hw_engine_set_speed(e, 2));
    target.player.objectContext += 0x1000;
    uint32_t reset = float_word(7);
    memcpy(target.bytes + fixture_offset(0x23c), &reset, sizeof(reset));
    memcpy(target.bytes + fixture_offset(0x250), &reset, sizeof(reset));
    uint32_t changed_anchor = baseline_row[3];
    memcpy(target.bytes + fixture_offset(0x244), &changed_anchor, sizeof(changed_anchor));
    speed_writes = target.speed_writes;
    assert(hw_engine_tick(e) && hw_engine_is_ready(e) && !hw_engine_has_pending_restore(e));
    assert(!hw_engine_is_active(e) && target.speed_writes == speed_writes);
    assert(e->row[3] == changed_anchor && fixture_word(&target, 0x23c) == reset
        && fixture_word(&target, 0x250) == reset);
    assert(hw_engine_detach(e)); hw_engine_destroy(e);

    /* Same-owner cleanup failure remains owned and retryable through the new
     * context; it must not be mistaken for a replaced allocation. */
    e = fixture_engine(&target);
    assert(hw_engine_set_speed(e, 2) && hw_engine_set_fly(e, 1));
    target.player.objectContext += 0x1000;
    target.fail_speed_write = true;
    assert(!hw_engine_tick(e) && hw_engine_has_speed_pending_restore(e));
    assert(!hw_engine_has_fly_pending_restore(e) && !(fixture_flags(&target) & HW_CAN_FLY));
    assert(fixture_word(&target, 0x23c) == float_word(14));
    fly_writes = target.fly_writes;
    target.fail_speed_write = false;
    assert(hw_engine_tick(e) && hw_engine_is_ready(e) && !hw_engine_has_pending_restore(e));
    assert(fixture_word(&target, 0x23c) == float_word(7) && target.fly_writes == fly_writes);
    assert(hw_engine_detach(e)); hw_engine_destroy(e);

    /* Native airborne flight is never forcibly stopped during a context
     * transition. Its real ownership persists until a verified landing. */
    e = fixture_engine(&target);
    assert(hw_engine_set_speed(e, 2) && hw_engine_set_fly(e, 1));
    flags = (fixture_flags(&target) | HW_FLYING) & ~fixture_profile()->touchingGroundMask;
    memcpy(target.bytes + fixture_profile()->flagsOffset, &flags, sizeof(flags));
    target.player.objectContext += 0x1000;
    fly_writes = target.fly_writes;
    assert(!hw_engine_tick(e) && hw_engine_has_fly_pending_restore(e));
    assert(target.fly_writes == fly_writes && fixture_flags(&target) == flags);
    flags = (flags & ~HW_FLYING) | fixture_profile()->touchingGroundMask;
    memcpy(target.bytes + fixture_profile()->flagsOffset, &flags, sizeof(flags));
    assert(hw_engine_tick(e) && hw_engine_is_ready(e) && !hw_engine_has_pending_restore(e));
    assert(!hw_engine_is_fly_active(e) && !(fixture_flags(&target) & HW_CAN_FLY));
    assert(hw_engine_detach(e)); hw_engine_destroy(e);
    test_target = NULL;
}

static void position_lifecycle_fixtures(void) {
    HWTestTarget target;
    HWEngine *e = fixture_engine(&target);
    fixture_xyz(&target, -10804.1f, -1392, 52.5f);
    assert(hw_engine_set_speed(e, 10) && hw_engine_set_climb(e, 1) && hw_engine_set_fly(e, 1));
    HWPosition start = fixture_read_position(e);
    assert(start.mapID == 0 && start.x == -10804.1f && start.y == -1392 && start.z == 52.5f);
    assert(hw_engine_is_teleport_ready(e) && target.position_writes == 0);
    HWPosition destination = start;
    destination.x += 1; destination.y -= 2; destination.z += 0.5f;
    unsigned char expected[sizeof(target.bytes)];
    memcpy(expected, target.bytes, sizeof(expected));
    const float xyz[3] = {destination.x, destination.y, destination.z};
    memcpy(expected + fixture_offset(0x20), xyz, sizeof(xyz));
    assert(hw_engine_teleport(e, &destination));
    assert(target.position_writes == 1 && !memcmp(expected, target.bytes, sizeof(expected)));
    assert(hw_engine_is_active(e) && hw_engine_is_climb_active(e) && hw_engine_is_fly_active(e));
    assert(!hw_engine_has_pending_restore(e));
    /* Later ordinary movement and shutdown never restore the old point. */
    fixture_xyz(&target, destination.x + 3, destination.y + 4, destination.z);
    assert(hw_engine_tick(e) && hw_engine_detach(e));
    assert(target.position_writes == 1);
    assert(fixture_word(&target, 0x20) == float_word(destination.x + 3));
    hw_engine_destroy(e);

    /* Classical stationary hover is supported without changing permission,
     * native flight flags, pitch, or either boosted speed scalar. */
    e = fixture_engine(&target);
    assert(hw_engine_set_fly(e, 1) && hw_engine_set_speed(e, 10));
    uint64_t flags = (fixture_flags(&target) | HW_FLYING) & ~fixture_profile()->touchingGroundMask;
    memcpy(target.bytes + fixture_offset(0x190), &flags, sizeof(flags));
    uint32_t pitch = float_word(0.25f);
    memcpy(target.bytes + fixture_offset(0x34), &pitch, sizeof(pitch));
    fixture_xyz(&target, 100, 200, 300);
    destination = fixture_read_position(e);
    destination.z += 2;
    assert(hw_engine_is_teleport_ready(e) && hw_engine_teleport(e, &destination));
    assert(fixture_flags(&target) == flags && fixture_word(&target, 0x34) == pitch);
    assert(fixture_word(&target, 0x23c) == float_word(70)
        && fixture_word(&target, 0x250) == float_word(70));
    flags = (flags & ~HW_FLYING) | fixture_profile()->touchingGroundMask;
    memcpy(target.bytes + fixture_offset(0x190), &flags, sizeof(flags));
    assert(hw_engine_detach(e) && target.position_writes == 1);
    hw_engine_destroy(e);

    /* Map changes invalidate bookmarks, conditionally restore owned movement
     * changes and bind the verified destination with all effects switched off. */
    e = fixture_engine(&target);
    assert(hw_engine_set_speed(e, 2) && hw_engine_set_fly(e, 1));
    start = fixture_read_position(e);
    ++target.mapID;
    assert(hw_engine_tick(e));
    assert(hw_engine_position_generation(e) != start.generation && !hw_engine_is_teleport_ready(e));
    assert(!hw_engine_is_active(e) && !hw_engine_is_fly_active(e)
        && hw_engine_is_ready(e) && !hw_engine_has_pending_restore(e));
    assert(fixture_word(&target, 0x23c) == float_word(7) && !(fixture_flags(&target) & HW_CAN_FLY));
    assert(!hw_engine_teleport(e, &start) && !target.position_writes);
    destination = fixture_read_position(e);
    assert(destination.mapID == 1 && destination.generation > start.generation);
    destination.generation = start.generation;
    assert(!hw_engine_teleport(e, &destination) && !target.position_writes);
    assert(hw_engine_detach(e));
    hw_engine_destroy(e);

    const uint64_t blocked[] = {1, UINT64_C(1) << 6, UINT64_C(1) << 21,
        UINT64_C(1) << 22, UINT64_C(1) << 11, UINT64_C(1) << 12};
    for (size_t index = 0; index < sizeof(blocked) / sizeof(blocked[0]); ++index) {
        e = fixture_engine(&target);
        start = fixture_read_position(e);
        flags = fixture_flags(&target) | blocked[index];
        memcpy(target.bytes + fixture_offset(0x190), &flags, sizeof(flags));
        assert(!hw_engine_teleport(e, &start) && !target.position_writes);
        assert(hw_engine_detach(e));
        hw_engine_destroy(e);
    }
    e = fixture_engine(&target);
    start = fixture_read_position(e);
    fixture_set_advanced(&target);
    assert(!hw_engine_teleport(e, &start) && !target.position_writes);
    assert(hw_engine_detach(e));
    hw_engine_destroy(e);
    e = fixture_engine(&target);
    start = fixture_read_position(e);
    uint64_t parent = 1;
    memcpy(target.bytes + fixture_offset(0x10), &parent, sizeof(parent));
    assert(!hw_engine_teleport(e, &start) && !target.position_writes);
    HWPosition rejected;
    assert(!hw_engine_read_position(e, &rejected));
    parent = 0;
    memcpy(target.bytes + fixture_offset(0x10), &parent, sizeof(parent));
    uint64_t spline = HW_TEST_BASE + 0x500;
    memcpy(target.bytes + e->profile->splineOffset, &spline, sizeof(spline));
    start = fixture_read_position(e);
    assert(!hw_engine_is_teleport_ready(e));
    assert(!hw_engine_teleport(e, &start) && !target.position_writes);
    uint32_t inactive_spline = e->profile->splineInactiveMask;
    memcpy(target.bytes + fixture_offset(0x520), &inactive_spline, sizeof(inactive_spline));
    start = fixture_read_position(e);
    start.x = 1;
    assert(hw_engine_is_teleport_ready(e) && hw_engine_teleport(e, &start));
    assert(hw_engine_detach(e));
    hw_engine_destroy(e);

    e = fixture_engine(&target);
    start = fixture_read_position(e);
    destination = start; destination.x = NAN;
    assert(!hw_engine_teleport(e, &destination));
    destination = start; destination.y = INFINITY;
    assert(!hw_engine_teleport(e, &destination));
    destination = start; destination.z = 17001;
    assert(!hw_engine_teleport(e, &destination));
    destination = start; destination.mapID = 1;
    assert(!hw_engine_teleport(e, &destination));
    hw_engine_cancel(e);
    assert(!hw_engine_teleport(e, &start) && !hw_engine_read_position(e, &rejected));
    assert(!target.position_writes);
    hw_engine_reset_cancel(e);
    assert(hw_engine_detach(e));
    hw_engine_destroy(e);

    /* Cancelling, moving, or changing maps during the settle window prevents
     * the only write. Nothing is queued for a later automatic attempt. */
    for (size_t mode = 0; mode < 3; ++mode) {
        e = fixture_engine(&target);
        start = fixture_read_position(e);
        destination = start; destination.x = 10;
        target.cancel_position_after_settle = mode == 0;
        target.move_position_during_settle = mode == 1;
        target.change_map_during_settle = mode == 2;
        assert(!hw_engine_teleport(e, &destination) && !target.position_writes);
        hw_engine_reset_cancel(e);
        assert(hw_engine_tick(e) && !target.position_writes);
        assert(hw_engine_detach(e));
        hw_engine_destroy(e);
    }

    /* Input or falling that starts during the last identity read must not
     * be masked by the older idle flags from the start of the observation. */
    for (size_t phase = 0; phase < 2; ++phase) {
        const uint64_t newly_active[] = {UINT64_C(1), UINT64_C(1) << 11};
        for (size_t index = 0; index < sizeof(newly_active) / sizeof(newly_active[0]); ++index) {
            e = fixture_engine(&target);
            start = fixture_read_position(e);
            destination = start; destination.x = 10;
            target.inject_flags_identity_read = target.identity_reads + (phase ? 4 : 2);
            target.inject_identity_flags = newly_active[index];
            assert(!hw_engine_teleport(e, &destination) && !target.position_writes);
            assert(hw_engine_detach(e));
            hw_engine_destroy(e);
        }
    }

    /* The write may fail, partially apply, lose readback, or be followed by
     * native movement. Every case performs at most one position write and
     * never owns an old XYZ value for retries, disable, detach, or shutdown. */
    for (size_t mode = 0; mode < 4; ++mode) {
        e = fixture_engine(&target);
        fixture_xyz(&target, 1, 2, 3);
        start = fixture_read_position(e);
        destination = start; destination.x = 10; destination.y = 20; destination.z = 30;
        target.fail_position_write = mode == 0;
        target.partial_position_write = mode == 1;
        target.fail_position_readback = mode == 2;
        target.move_after_position_write = mode == 3;
        assert(!hw_engine_teleport(e, &destination) && target.position_writes == 1);
        assert(!hw_engine_has_pending_restore(e));
        if (mode == 1) {
            assert(fixture_word(&target, 0x20) == float_word(10)
                && fixture_word(&target, 0x24) == float_word(2)
                && fixture_word(&target, 0x28) == float_word(3));
        }
        target.unstable = false;
        assert(hw_engine_tick(e) && hw_engine_tick(e) && target.position_writes == 1);
        assert(hw_engine_detach(e) && target.position_writes == 1);
        hw_engine_destroy(e);
    }
    e = fixture_engine(&target);
    start = fixture_read_position(e);
    target.change_map_on_position_read = true;
    assert(!hw_engine_read_position(e, &rejected));
    assert(hw_engine_position_generation(e) != start.generation);
    assert(hw_engine_detach(e));
    hw_engine_destroy(e);
    test_target = NULL;
}

static void capability_and_extra_word_fixtures(void) {
    HwClientProfile partial = *fixture_profile();
    partial.climbLayoutVerified = false;
    partial.flyLayoutVerified = false;
    partial.flightStopLayoutVerified = false;
    partial.positionLayoutVerified = false;
    fixture_profile_override = &partial;
    HWTestTarget target;
    HWEngine *e = fixture_engine(&target);
    assert(hw_engine_set_speed(e, 2));
    /* Even stale UI readiness cannot authorize a disabled feature. */
    e->climb_ready = e->fly_ready = true;
    assert(!hw_engine_set_climb(e, 1) && !target.climb_writes);
    assert(!hw_engine_set_fly(e, 1) && !target.fly_writes);
    HWPosition position = {0};
    assert(!hw_engine_read_position(e, &position) && !target.position_writes);
    assert(hw_engine_disable(e) && hw_engine_detach(e));
    hw_engine_destroy(e);
    fixture_profile_override = NULL;

    HwClientProfile shifted = *hw_client_profile_for_build(70938);
    shifted.positionOffset += 0x100;
    shifted.parentGUIDOffset += 0x100;
    shifted.flagsOffset += 0x100;
    shifted.rowOffset += 0x100;
    shifted.runOffset += 0x100;
    shifted.climbOffset += 0x100;
    shifted.hoverOffset += 0x100;
    shifted.radiusOffset += 0x100;
    shifted.modelScaleOffset += 0x100;
    shifted.collisionFlagsOffset += 0x100;
    shifted.cachedSpeedOffset += 0x100;
    shifted.pitchOffset += 0x100;
    shifted.pitchSnapshotOffset += 0x100;
    shifted.splineOffset += 0x100;
    shifted.splineFlagsOffset = 0x28;
    shifted.splineInactiveMask = 0x100;
    shifted.climbGateMask = 0x800;
    shifted.groundedBusyOffset = shifted.collisionFlagsOffset + 8;
    shifted.groundedBusyMask = 0x1000000;
    shifted.touchingGroundMask = UINT64_C(1) << 41;
    shifted.advancedFlyingMask = 0;
    shifted.flagsExtraOffset = shifted.flagsOffset + 8;
    shifted.advancedFlyingExtraMask = 4;
    fixture_profile_override = &shifted;
    assert(!advanced_flying(&(HWEngine){.profile = &shifted}, UINT64_C(1) << 46, 0));
    assert(advanced_flying(&(HWEngine){.profile = &shifted}, 0, shifted.advancedFlyingExtraMask));
    effect_lifecycle_fixtures();
    flight_lifecycle_fixtures();
    paired_speed_lifecycle_fixtures();
    world_transition_fixtures();
    position_lifecycle_fixtures();

    e = fixture_engine(&target);
    HWPosition start = fixture_read_position(e);
    target.inject_flags_identity_read = target.identity_reads + 2;
    target.inject_identity_extra_flags = shifted.advancedFlyingExtraMask;
    assert(!hw_engine_teleport(e, &start) && !target.position_writes);
    assert(hw_engine_detach(e));
    hw_engine_destroy(e);

    e = fixture_engine(&target);
    assert(hw_engine_set_fly(e, 1));
    uint64_t flying = fixture_flags(&target) | HW_FLYING;
    memcpy(target.bytes + shifted.flagsOffset, &flying, sizeof(flying));
    uint32_t busy = shifted.groundedBusyMask;
    memcpy(target.bytes + shifted.groundedBusyOffset, &busy, sizeof(busy));
    unsigned writes = target.fly_writes;
    assert(hw_engine_set_fly(e, 0) && hw_engine_has_fly_pending_restore(e));
    assert(target.fly_writes == writes);
    busy = 0;
    memcpy(target.bytes + shifted.groundedBusyOffset, &busy, sizeof(busy));
    assert(hw_engine_set_fly(e, 0) && !hw_engine_has_pending_restore(e));
    assert(hw_engine_detach(e));
    hw_engine_destroy(e);
    fixture_profile_override = NULL;
    test_target = NULL;
}

static void midnight_profile_fixtures(void) {
    fixture_build_number = 68974;
    const HwClientProfile *profile = fixture_profile();
    assert(profile && profile->movementLayoutVerified);
    HWTestTarget target;
    HWEngine *e = fixture_engine(&target);
    assert(e->location.speed == HW_TEST_BASE + profile->runOffset);
    assert(hw_engine_set_speed(e, 10) && hw_engine_tick(e));
    assert(fixture_word(&target, 0x23c) == float_word(70));
    assert(fixture_word(&target, 0x250) == float_word(70));
    assert(hw_engine_disable(e));
    assert(fixture_word(&target, 0x23c) == float_word(7));
    assert(fixture_word(&target, 0x250) == float_word(7));
    if (profile->flyLayoutVerified && profile->flightStopLayoutVerified) {
        assert(hw_engine_set_fly(e, 1));
        unsigned writes = target.fly_writes;
        uint64_t dropped = (fixture_flags(&target) & ~(HW_CAN_FLY | profile->touchingGroundMask))
            | (UINT64_C(1) << 11);
        memcpy(target.bytes + profile->flagsOffset, &dropped, sizeof(dropped));
        assert(hw_engine_tick(e) && hw_engine_fly_was_withdrawn(e));
        assert(!hw_engine_is_fly_active(e) && !hw_engine_is_fly_ready(e));
        assert(hw_engine_tick(e) && target.fly_writes == writes);
        dropped = (dropped & ~(UINT64_C(1) << 11)) | profile->touchingGroundMask;
        memcpy(target.bytes + profile->flagsOffset, &dropped, sizeof(dropped));
        assert(hw_engine_tick(e) && hw_engine_is_fly_ready(e) && target.fly_writes == writes);
        assert(hw_engine_set_fly(e, 1) && !hw_engine_fly_was_withdrawn(e));
        assert(hw_engine_set_fly(e, 0));
    }
    if (!profile->climbLayoutVerified) {
        e->climb_ready = true;
        assert(!hw_engine_set_climb(e, 1) && !target.climb_writes);
    }
    if (!profile->flyLayoutVerified) {
        e->fly_ready = true;
        assert(!hw_engine_set_fly(e, 1) && !target.fly_writes);
    }
    if (!profile->positionLayoutVerified) {
        HWPosition position;
        assert(!hw_engine_read_position(e, &position) && !target.position_writes);
    }
    assert(hw_engine_detach(e));
    hw_engine_destroy(e);
    test_target = NULL;
    if (profile->climbLayoutVerified && profile->flyLayoutVerified
        && profile->flightStopLayoutVerified && profile->positionLayoutVerified) {
        effect_lifecycle_fixtures();
        flight_lifecycle_fixtures();
        paired_speed_lifecycle_fixtures();
        world_transition_fixtures();
        position_lifecycle_fixtures();
    }
}

/* Compare complete printf conversions, including precision and size modifiers,
 * so translated statuses cannot change the variadic argument contract. */
static void message_format_signature(const char *format, char out[128]) {
    size_t length = 0;
    for (const char *p = format; *p; ++p) {
        if (*p != '%') continue;
        const char *start = p;
        ++p;
        if (*p == '%') continue;
        while (*p && !strchr("diouxXfFeEgGaAcspn", *p)) ++p;
        assert(*p);
        size_t conversion_length = (size_t)(p - start) + 1;
        assert(length + conversion_length + 1 < 128);
        memcpy(out + length, start, conversion_length);
        length += conversion_length;
        out[length++] = '|';
    }
    out[length] = '\0';
}

static void localization_fixtures(void) {
    for (size_t i = 0; i < sizeof(hw_engine_translations) / sizeof(hw_engine_translations[0]); ++i) {
        const HWEngineTranslation *translation = &hw_engine_translations[i];
        assert(translation->russian[0] && translation->english[0]);
        assert(!strcmp(hw_engine_translate_format(false, translation->russian), translation->russian));
        assert(!strcmp(hw_engine_translate_format(true, translation->russian), translation->english));
        char russian_format[128], english_format[128];
        message_format_signature(translation->russian, russian_format);
        message_format_signature(translation->english, english_format);
        assert(!strcmp(russian_format, english_format));
        for (const unsigned char *p = (const unsigned char *)translation->english; *p; ++p)
            assert(*p != 0xd0 && *p != 0xd1); /* No untranslated Cyrillic. */
        for (size_t j = i + 1; j < sizeof(hw_engine_translations) / sizeof(hw_engine_translations[0]); ++j)
            assert(strcmp(translation->russian, hw_engine_translations[j].russian));
    }
    assert(!strcmp(hw_engine_translate_format(true, "diagnostic-stage"), "diagnostic-stage"));
    hw_engine_set_language(NULL, 1);
    HWEngine *russian = hw_engine_create(), *english = hw_engine_create();
    assert(russian && english);
    assert(!strcmp(hw_engine_message(russian), "Выбери запущенный WoW и подключись."));
    hw_engine_set_language(english, 1);
    assert(!strcmp(hw_engine_message(english), "Select a running WoW client and connect."));
    assert(!strcmp(hw_engine_message(russian), "Выбери запущенный WoW и подключись."));
    assert(!hw_engine_set_speed(english, NAN));
    assert(!strcmp(hw_engine_message(english), "Choose a speed multiplier from 1 to 10."));
    assert(!hw_engine_set_speed(russian, NAN));
    assert(!strcmp(hw_engine_message(russian), "Выбери множитель скорости от 1 до 10."));
    assert(!hw_engine_set_speed(english, 2));
    assert(!strcmp(hw_engine_message(english), "Connect first and wait for the speed search to finish."));
    message(english, "Координаты прочитаны: X %.3f · Y %.3f · Z %.3f · карта %u.",
        1.25, -2.5, 3.75, 2552u);
    assert(!strcmp(hw_engine_message(english), "Coordinates read: X 1.250 · Y -2.500 · Z 3.750 · map 2552."));
    message(english, "Осталось несколько похожих таблиц (%zu). Пройди ещё немного и повтори второе измерение.", (size_t)7);
    assert(!strcmp(hw_engine_message(english), "Several similar tables remain (7). Walk a little farther and repeat the second measurement."));
    message(english, "Ускорение бега и полёта включено: ×%.2g. Выключатель вернёт обе исходные скорости.", 2.5);
    assert(!strcmp(hw_engine_message(english), "Run and flight speed boost enabled: ×2.5. Turning it off will restore both original speeds."));
    message(english, "macOS не дала доступ к игре (код %d). Открой приложение обычным двойным щелчком; при запросе разреши доступ к инструментам разработчика.", 5);
    assert(strstr(hw_engine_message(english), "macOS denied access to the game (code 5)."));
    hw_engine_cancel(english);
    assert(!hw_engine_attach(english, 0));
    assert(!strcmp(hw_engine_message(english), "Connection cancelled."));
    hw_engine_reset_cancel(english);
    hw_engine_set_language(english, 0);
    assert(!strcmp(hw_engine_message(english), "Выбери запущенный WoW и подключись."));
    hw_engine_set_language(english, -1);
    assert(!strcmp(hw_engine_message(english), "Select a running WoW client and connect."));
    hw_engine_destroy(english);
    hw_engine_destroy(russian);
    puts("RU/EN engine status and printf-format fixtures passed.");
}

int main(void) {
    localization_fixtures();
    const uint32_t builds[] = {70938, 70888};
    for (size_t i = 0; i < sizeof(builds) / sizeof(builds[0]); ++i) {
        fixture_build_number = builds[i];
        effect_lifecycle_fixtures();
        flight_lifecycle_fixtures();
        paired_speed_lifecycle_fixtures();
        world_transition_fixtures();
        position_lifecycle_fixtures();
    }
    capability_and_extra_word_fixtures();
    midnight_profile_fixtures();
    const char *hash68974 = "5f637d4b516e01aeac1296d0f941e567330541c8a3273b5d1d21611f15b63d69";
    assert(profile_for_binary(68974, hash68974) == hw_client_profile_for_build(68974));
    const char *firestorm68974 = "396ff42bcbf92a1948fda372e7eb1e8dadc7931e215906b0791f318b660219fb";
    assert(profile_for_binary(68974, firestorm68974) == hw_client_profile_for_build(68974));
    assert(!profile_for_binary(70888, firestorm68974));
    assert(!profile_for_binary(70938, firestorm68974));
    assert(!profile_for_binary(68974, "unknown"));
    const char *hash70938 = "b656832ec257c63c355734fc52092f56075bc3d0ee9b8832bc33d911eb49f5e3";
    const char *hash70888 = "7c5a108c2221a3bcd9351516fea823743e71a4f03c2332ae45ca07910bb51bdf";
    assert(profile_for_binary(70938, hash70938) == hw_client_profile_for_build(70938));
    assert(profile_for_binary(70888, hash70888) == hw_client_profile_for_build(70888));
    assert(!profile_for_binary(70888, hash70938) && !profile_for_binary(70938, hash70888));
    assert(!profile_for_binary(70888, "unknown") && !profile_for_binary(70938, NULL));
    assert(!profile_for_binary(70000, hash70888));
    uint32_t row[10];
    assert(supported_baseline_row(baseline_row));
    assert(supported_baseline_row(client_baseline_row));
    memcpy(row, client_baseline_row, sizeof(row));
    row[1] = float_word(14);
    assert(supported_baseline_row(row));
    assert(row_matches(row, client_baseline_row, float_word(14), client_baseline_row[6]));
    row[8] ^= 1u;
    assert(!row_matches(row, client_baseline_row, float_word(14), client_baseline_row[6]));
    /* Real-server hybrid: TC swim rounding, client turn/pitch and a persistent
     * 2% run modifier. Discovery must accept it without weakening ownership. */
    memcpy(row, client_baseline_row, sizeof(row));
    row[3] = baseline_row[3];
    row[1] = float_word(7.14f);
    assert(supported_baseline_row(row));
    uint32_t captured[10];
    memcpy(captured, row, sizeof(row));
    assert(row_matches(row, captured, float_word(7.14f), captured[6]));
    row[8] ^= 1u;
    assert(!supported_baseline_row(row));
    assert(!row_matches(row, captured, float_word(7.14f), captured[6]));
    memcpy(row, captured, sizeof(row));
    row[1] = float_word(NAN);
    assert(!supported_baseline_row(row));

    /* The second position must match the remembered relative offset/order,
     * rather than a new coordinate pair appearing elsewhere in the window. */
    unsigned char first_window[80] = {0}, second_window[80] = {0};
    const float first_pair[2] = {-10804.099609375f, -1392.0f};
    const float second_pair[2] = {-10798.0f, -1388.0f};
    memcpy(first_window + 16, first_pair, sizeof(first_pair));
    HWPositionMatch matches[HW_MAX_POSITION_MATCHES];
    bool overflow = false;
    size_t match_count = find_position_matches(first_window, sizeof(first_window), -32,
        first_pair[0], first_pair[1], matches, &overflow);
    assert(!overflow && match_count == 1 && matches[0].offset == -16 && !matches[0].swapped);
    HWLocation fixture_location = {UINT64_C(0x1804), UINT64_C(0x1000), UINT64_C(0x1000)};
    mach_vm_address_t remembered;
    assert(position_address(fixture_location, matches[0].offset, &remembered));
    size_t remembered_index = (size_t)(remembered - (fixture_location.speed - 4 - 32));
    assert(remembered_index == 16);
    memcpy(second_window + remembered_index, second_pair, sizeof(second_pair));
    float observed_pair[2];
    memcpy(observed_pair, second_window + remembered_index, sizeof(observed_pair));
    assert(position_pair_matches(observed_pair, second_pair[0], second_pair[1], matches[0].swapped));
    memset(second_window, 0, sizeof(second_window));
    memcpy(second_window + 32, second_pair, sizeof(second_pair));
    memcpy(observed_pair, second_window + remembered_index, sizeof(observed_pair));
    assert(!position_pair_matches(observed_pair, second_pair[0], second_pair[1], matches[0].swapped));
    assert(!position_address(fixture_location, INT32_MIN, &remembered));
    assert(!position_address(fixture_location, INT32_MAX, &remembered));
    const float swapped_pair[2] = {second_pair[1], second_pair[0]};
    assert(position_pair_matches(swapped_pair, second_pair[0], second_pair[1], true));
    assert(!position_pair_matches(swapped_pair, second_pair[0], second_pair[1], false));
    assert(!moved_enough(0, 0, 2, 0) && moved_enough(0, 0, 3, 0));
    assert(valid_position(first_pair[0], first_pair[1]) && !valid_position(NAN, 0));
    float crowded[(HW_MAX_POSITION_MATCHES + 1) * 2];
    for (size_t i = 0; i < sizeof(crowded) / sizeof(crowded[0]); ++i) crowded[i] = first_pair[i % 2];
    assert(find_position_matches((const unsigned char *)crowded, sizeof(crowded), 0,
        first_pair[0], first_pair[1], matches, &overflow) == 0 && overflow);
    memcpy(row, baseline_row, sizeof(row));
    assert(row_matches(row, baseline_row, float_word(7), baseline_row[6]));
    row[1] = float_word(14);
    assert(row_matches(row, baseline_row, float_word(14), baseline_row[6]));
    assert(!row_matches(row, baseline_row, float_word(7), baseline_row[6]));
    row[2] ^= 1u;
    assert(!row_matches(row, baseline_row, float_word(14), baseline_row[6]));
    row[2] ^= 1u;
    row[1] = float_word(10);
    assert(!row_matches(row, baseline_row, float_word(14), baseline_row[6]));
    /* Failed active change 14 -> 21: old or new value may remain, and either
     * must be safely restored. External values and changed context are refused. */
    HWSpeedWord attempted = {.original = float_word(7), .own = float_word(21),
        .previous = float_word(14), .pending_previous = true, .owns = true};
    row[1] = float_word(14);
    assert(restoration_action(row[1], &attempted) == HW_RESTORE_OWN_WORD);
    row[1] = float_word(21);
    assert(restoration_action(row[1], &attempted) == HW_RESTORE_OWN_WORD);
    row[1] = float_word(10);
    assert(restoration_action(row[1], &attempted) == HW_RESTORE_EXTERNAL_WORD);
    row[1] = float_word(14);
    row[2] ^= 1u;
    assert(!row_anchors_match(row, baseline_row));
    row[2] ^= 1u;
    row[1] = float_word(7);
    assert(restoration_action(row[1], &attempted) == HW_RESTORE_ALREADY_ORIGINAL);
    assert(float_word(14) == UINT32_C(0x41600000));
    assert(word_float(baseline_row[1]) == 7);
    HWEngine *engine = hw_engine_create();
    assert(engine && !hw_engine_is_attached(engine) && !hw_engine_is_active(engine));
    assert(!hw_engine_set_speed(engine, NAN));
    assert(!hw_engine_set_speed(engine, 11));
    assert(!hw_engine_set_speed(engine, 2));
    assert(hw_engine_disable(engine));
    engine->candidates = calloc(HW_MAX_CANDIDATES, sizeof(*engine->candidates));
    assert(engine->candidates);
    engine->candidate_count = 2;
    engine->calibration_stage = 2;
    hw_engine_cancel(engine);
    assert(!hw_engine_calibrate_position(engine, first_pair[0], first_pair[1]));
    assert(!engine->candidates && !engine->candidate_count && !hw_engine_calibration_stage(engine));
    hw_engine_destroy(engine);
    puts("Forever and shifted-profile engine fixtures passed, including third-word advanced flight and capability gates; no process was attached or modified.");
    return 0;
}
#endif
