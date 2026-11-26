#include "client70938.h"

#include <mach/mach_vm.h>
#include <mach/vm_statistics.h>
#include <mach-o/loader.h>
#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define HW70938_PREFERRED_BASE UINT64_C(0x100000000)
#define HW70938_CACHE_VA UINT64_C(0x103894978)
#define HW70938_KEY_A_VA UINT64_C(0x1037981d3)
#define HW70938_KEY_K_VA UINT64_C(0x103797d21)
#define HW70938_CONTEXT_VA UINT64_C(0x1040804a0)
#define HW70938_MAX_IMAGES 4096u
#define HW70938_MAX_COMMANDS (1024u * 1024u)

static const HwClientProfile profile_70938 = {
    .build_number = 70938, .movementLayoutVerified = true,
    .preferredBase = HW70938_PREFERRED_BASE,
    .cacheVA = HW70938_CACHE_VA, .keyAVA = HW70938_KEY_A_VA,
    .keyKVA = HW70938_KEY_K_VA, .contextVA = HW70938_CONTEXT_VA,
    .movementVtable = HW70938_EXPECTED_MOVEMENT_VTABLE,
    .decodeKind = HW_CLIENT_DECODE_XOR_ADD, .decodeAddend = UINT32_C(0x50c1c54b),
    .contextGUIDOffset = 0x10,
    .unitMoveOffset = 0xa8, .unitAliasOffset = 0xe0,
    .rowOffset = 0x238, .runOffset = 0x23c, .flagsOffset = 0x190,
    .climbOffset = 0x2ec, .hoverOffset = 0x260, .radiusOffset = 0x2e4,
    .modelScaleOffset = 0x170, .collisionFlagsOffset = 0x378,
    .climbLayoutVerified = true, .flyLayoutVerified = true, .flightStopLayoutVerified = true,
    .cachedSpeedOffset = 0x234, .pitchOffset = 0x34, .pitchSnapshotOffset = 0x1a8,
    .climbGateMask = 0x400, .groundedBusyOffset = 0x378, .groundedBusyMask = 0x200000,
    .advancedFlyingMask = UINT64_C(1) << 46,
    .touchingGroundMask = UINT64_C(1) << 31,
    .positionInputMask = UINT64_C(0xff) | (UINT64_C(1) << 21) | (UINT64_C(1) << 22),
    .positionForbiddenMask = (UINT64_C(1) << 11) | (UINT64_C(1) << 12),
    .flightStopInputMask = (UINT64_C(1) << 6) | (UINT64_C(1) << 7) | (UINT64_C(1) << 21) | (UINT64_C(1) << 22),
    .positionLayoutVerified = true, .positionOffset = 0x20,
    .parentGUIDOffset = 0x10, .contextMapOffset = 0x20, .splineOffset = 0x2b0,
    .splineFlagsOffset = 0x20, .splineInactiveMask = 0x80
};

/* Static evidence: 70888 getter 0x101727404, decode 0x10172772c..754,
 * inverse cache store 0x101727924..954. The movement methods, flag semantics,
 * and Unit +0xa8/+0xe0 constructor alias were independently verified. */
static const HwClientProfile profile_70888 = {
    .build_number = 70888, .movementLayoutVerified = true,
    .preferredBase = UINT64_C(0x100000000),
    .cacheVA = UINT64_C(0x103888718), .keyAVA = UINT64_C(0x10378c308),
    .keyKVA = UINT64_C(0x10378c0e1), .contextVA = UINT64_C(0x1040741e0),
    .movementVtable = UINT64_C(0x103524858),
    .decodeKind = HW_CLIENT_DECODE_ROT1_SUM_XOR, .decodeAddend = UINT32_C(0xcd2db437),
    .contextGUIDOffset = 0x10,
    .unitMoveOffset = 0xa8, .unitAliasOffset = 0xe0,
    .rowOffset = 0x238, .runOffset = 0x23c, .flagsOffset = 0x190,
    .climbOffset = 0x2ec, .hoverOffset = 0x260, .radiusOffset = 0x2e4,
    .modelScaleOffset = 0x170, .collisionFlagsOffset = 0x378,
    .climbLayoutVerified = true, .flyLayoutVerified = true, .flightStopLayoutVerified = true,
    .cachedSpeedOffset = 0x234, .pitchOffset = 0x34, .pitchSnapshotOffset = 0x1a8,
    .climbGateMask = 0x400, .groundedBusyOffset = 0x378, .groundedBusyMask = 0x200000,
    .advancedFlyingMask = UINT64_C(1) << 46,
    .touchingGroundMask = UINT64_C(1) << 31,
    .positionInputMask = UINT64_C(0xff) | (UINT64_C(1) << 21) | (UINT64_C(1) << 22),
    .positionForbiddenMask = (UINT64_C(1) << 11) | (UINT64_C(1) << 12),
    .flightStopInputMask = (UINT64_C(1) << 6) | (UINT64_C(1) << 7) | (UINT64_C(1) << 21) | (UINT64_C(1) << 22),
    .positionLayoutVerified = true, .positionOffset = 0x20,
    .parentGUIDOffset = 0x10, .contextMapOffset = 0x20, .splineOffset = 0x2b0,
    .splineFlagsOffset = 0x20, .splineInactiveMask = 0x80
};

/* 12.0.7.68974 ARM64: getter 0x1016a91f8; inverse cache store
 * 0x1016a95c8..9648. Unit ctor 0x10199958c establishes +a8/+e0
 * aliases and a movement back-pointer to Unit+8, rather than a vtable. */
static const HwClientProfile profile_68974 = {
    .build_number = 68974, .movementLayoutVerified = true,
    .preferredBase = UINT64_C(0x100000000),
    .cacheVA = UINT64_C(0x103652e38), .keyAVA = UINT64_C(0x1035601e4),
    .keyKVA = UINT64_C(0x103560105), .contextVA = UINT64_C(0x103e4dd98),
    .movementIdentityKind = HW_MOVEMENT_IDENTITY_OWNER, .movementOwnerUnitOffset = 8,
    .decodeKind = HW_CLIENT_DECODE_MIDNIGHT_68974, .decodeAddend = UINT32_C(0x69d04406),
    .contextGUIDOffset = 0x10,
    .unitMoveOffset = 0xa8, .unitAliasOffset = 0xe0,
    .rowOffset = 0x23c, .runOffset = 0x240, .flagsOffset = 0x190,
    .flagsExtraOffset = 0x198, .advancedFlyingExtraMask = 4,
    .climbOffset = 0x2ec, .hoverOffset = 0x264, .radiusOffset = 0x2e4,
    .modelScaleOffset = 0x170, .collisionFlagsOffset = 0x194, .climbGateMask = 0x02000000,
    .climbLayoutVerified = true, .flyLayoutVerified = true, .flightStopLayoutVerified = true,
    .cachedSpeedOffset = 0x238, .pitchOffset = 0x2c, .pitchSnapshotOffset = 0x1ac,
    .groundedBusyOffset = 0x198, .groundedBusyMask = 0x80,
    .touchingGroundMask = UINT64_C(1) << 41,
    .positionInputMask = UINT64_C(0xff) | (UINT64_C(1) << 21) | (UINT64_C(1) << 22),
    .positionForbiddenMask = (UINT64_C(1) << 11) | (UINT64_C(1) << 12),
    .flightStopInputMask = (UINT64_C(1) << 6) | (UINT64_C(1) << 7) | (UINT64_C(1) << 21) | (UINT64_C(1) << 22),
    .positionLayoutVerified = true, .positionOffset = 0x18, .parentGUIDOffset = 8, .contextMapOffset = 0x20,
    .splineOffset = 0x2b0, .splineFlagsOffset = 0x18, .splineInactiveMask = 0x80
};

const HwClientProfile *hw_client_profile_for_build(uint32_t build) {
    if (build == profile_70938.build_number) return &profile_70938;
    if (build == profile_70888.build_number) return &profile_70888;
    if (build == profile_68974.build_number) return &profile_68974;
    return NULL;
}

typedef struct {
    uint32_t version, count;
    uint64_t array;
} HwDyldImages64;

typedef struct {
    uint64_t address, path, modification;
} HwDyldImage64;

typedef struct {
    uint64_t encoded, key_a, context;
    uint32_t key_k;
    Hw70938Player player;
} Hw70938Snapshot;

static int last_probe_stage = HW70938_STAGE_OK;

int hw70938_last_probe_stage(void) { return last_probe_stage; }

const char *hw70938_probe_stage_name(int stage) {
    switch (stage) {
        case HW70938_STAGE_OK: return "ok";
        case HW70938_STAGE_ARGUMENT: return "argument";
        case HW70938_STAGE_TASK_PID: return "task-pid";
        case HW70938_STAGE_DYLD_INFO: return "dyld-info";
        case HW70938_STAGE_DYLD_ARRAY: return "dyld-array";
        case HW70938_STAGE_IMAGE_HEADER: return "image-header";
        case HW70938_STAGE_LOAD_COMMANDS: return "load-commands";
        case HW70938_STAGE_GLOBALS: return "globals";
        case HW70938_STAGE_CONTEXT: return "object-context";
        case HW70938_STAGE_PLAYER: return "player";
        case HW70938_STAGE_MOVEMENT_ALIAS: return "movement-alias";
        case HW70938_STAGE_MOVEMENT_REGION: return "movement-region";
        case HW70938_STAGE_VTABLE: return "vtable";
        case HW70938_STAGE_SPEED_ROW: return "speed-row";
        case HW70938_STAGE_METADATA: return "metadata";
        case HW70938_STAGE_UNSTABLE: return "unstable-snapshot";
        case HW70938_STAGE_PROFILE: return "unverified-profile";
        default: return "unknown-stage";
    }
}

static bool read_exact(task_t task, uint64_t address, size_t size, void *out) {
    mach_vm_size_t actual = 0;
    return address && size && address <= UINT64_MAX - size
        && mach_vm_read_overwrite(task, address, size,
            (mach_vm_address_t)(uintptr_t)out, &actual) == KERN_SUCCESS
        && actual == size;
}

static bool aligned_pointer(uint64_t address) {
    return address >= 4096 && !(address & 7u);
}

static bool slid_address(uint64_t slide, uint64_t preferred, uint64_t *out) {
    if (slide > UINT64_MAX - preferred) return false;
    *out = slide + preferred;
    return true;
}

static bool profile_valid(const HwClientProfile *profile) {
    if (!profile || !profile->build_number || !profile->movementLayoutVerified
        || (profile->decodeKind != HW_CLIENT_DECODE_XOR_ADD
            && profile->decodeKind != HW_CLIENT_DECODE_ROT1_SUM_XOR
            && profile->decodeKind != HW_CLIENT_DECODE_MIDNIGHT_68974)
        || profile->preferredBase < 4096 || (profile->preferredBase & 4095u)
        || !aligned_pointer(profile->cacheVA) || !aligned_pointer(profile->contextVA)
        || !profile->keyAVA || !profile->keyKVA
        || profile->movementIdentityKind > HW_MOVEMENT_IDENTITY_OWNER
        || (profile->movementIdentityKind == HW_MOVEMENT_IDENTITY_VTABLE
            && !aligned_pointer(profile->movementVtable))
        || (profile->movementIdentityKind == HW_MOVEMENT_IDENTITY_OWNER && profile->movementVtable)
        || profile->movementOwnerUnitOffset > 0x10000u || (profile->movementOwnerUnitOffset & 7u)
        || profile->contextGUIDOffset > 0x10000u || (profile->contextGUIDOffset & 7u)
        || (profile->unitMoveOffset & 7u) || (profile->unitAliasOffset & 7u)
        || profile->unitMoveOffset > 0x10000u || profile->unitAliasOffset > 0x10000u
        || profile->rowOffset > 0x10000u || (profile->rowOffset & 3u)
        || profile->runOffset != profile->rowOffset + sizeof(uint32_t)) return false;
    const uint32_t offsets[] = {profile->flagsOffset, profile->climbOffset, profile->hoverOffset,
        profile->radiusOffset, profile->modelScaleOffset, profile->collisionFlagsOffset,
        profile->cachedSpeedOffset, profile->pitchOffset, profile->pitchSnapshotOffset,
        profile->splineFlagsOffset, profile->flagsExtraOffset, profile->groundedBusyOffset};
    for (size_t index = 0; index < sizeof(offsets) / sizeof(offsets[0]); ++index)
        if (offsets[index] > 0x10000u || (offsets[index] & 3u)) return false;
    if (profile->positionLayoutVerified
        && (profile->positionOffset > 0x10000u || (profile->positionOffset & 3u)
            || profile->parentGUIDOffset > 0x10000u || (profile->parentGUIDOffset & 7u)
            || profile->contextMapOffset > 0x10000u || (profile->contextMapOffset & 3u)
            || profile->splineOffset > 0x10000u || (profile->splineOffset & 7u)
            || !profile->splineInactiveMask)) return false;
    if (profile->climbLayoutVerified && !profile->climbGateMask) return false;
    if (profile->advancedFlyingExtraMask && !profile->flagsExtraOffset) return false;
    return !(profile->flagsOffset & 7u);
}

static size_t movement_span(const HwClientProfile *profile) {
    size_t span = (size_t)profile->rowOffset + 10 * sizeof(uint32_t);
    const size_t ends[] = {(size_t)profile->flagsOffset + sizeof(uint64_t),
        (size_t)profile->flagsExtraOffset + sizeof(uint32_t),
        profile->climbLayoutVerified ? (size_t)profile->climbOffset + sizeof(float) : 0,
        profile->climbLayoutVerified ? (size_t)profile->hoverOffset + sizeof(float) : 0,
        profile->climbLayoutVerified ? (size_t)profile->radiusOffset + sizeof(float) : 0,
        profile->climbLayoutVerified ? (size_t)profile->modelScaleOffset + sizeof(float) : 0,
        profile->climbLayoutVerified ? (size_t)profile->collisionFlagsOffset + sizeof(uint32_t) : 0,
        sizeof(uint64_t)};
    for (size_t index = 0; index < sizeof(ends) / sizeof(ends[0]); ++index)
        if (ends[index] > span) span = ends[index];
    return span;
}

static bool private_rw_span(task_t task, uint64_t address, size_t bytes) {
    mach_vm_address_t region = address;
    mach_vm_size_t size = 0;
    vm_region_basic_info_data_64_t basic = {0};
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;
    kern_return_t result = mach_vm_region(task, &region, &size, VM_REGION_BASIC_INFO_64,
        (vm_region_info_t)&basic, &count, &object);
    if (MACH_PORT_VALID(object)) mach_port_deallocate(mach_task_self(), object);
    if (result != KERN_SUCCESS || basic.shared || region > address || size < bytes
        || address - region > size - bytes
        || (basic.protection & (VM_PROT_READ | VM_PROT_WRITE)) != (VM_PROT_READ | VM_PROT_WRITE)
        || (basic.protection & VM_PROT_EXECUTE)) return false;
    mach_vm_address_t extended_region = region;
    mach_vm_size_t extended_size = 0;
    vm_region_extended_info_data_t extended = {0};
    count = VM_REGION_EXTENDED_INFO_COUNT;
    object = MACH_PORT_NULL;
    result = mach_vm_region(task, &extended_region, &extended_size, VM_REGION_EXTENDED_INFO,
        (vm_region_info_t)&extended, &count, &object);
    if (MACH_PORT_VALID(object)) mach_port_deallocate(mach_task_self(), object);
    return result == KERN_SUCCESS && extended_region == region && extended_size == size
        && !extended.external_pager
        && (extended.share_mode == SM_PRIVATE || extended.share_mode == SM_PRIVATE_ALIASED
            || extended.share_mode == SM_COW)
        && extended.user_tag != VM_MEMORY_IOKIT && extended.user_tag != VM_MEMORY_IOSURFACE
        && extended.user_tag != VM_MEMORY_IOACCELERATOR
        && extended.user_tag != VM_MEMORY_COREGRAPHICS_SHARED
        && extended.user_tag != VM_MEMORY_COREGRAPHICS_FRAMEBUFFERS;
}

static bool image_slide(task_t task, const HwClientProfile *profile, uint64_t *slide) {
    task_dyld_info_data_t dyld = {0};
    mach_msg_type_number_t count = TASK_DYLD_INFO_COUNT;
    last_probe_stage = HW70938_STAGE_DYLD_INFO;
    if (task_info(task, TASK_DYLD_INFO, (task_info_t)&dyld, &count) != KERN_SUCCESS
        || dyld.all_image_info_format != TASK_DYLD_ALL_IMAGE_INFO_64) return false;
    HwDyldImages64 images = {0}, after = {0};
    last_probe_stage = HW70938_STAGE_DYLD_ARRAY;
    if (!read_exact(task, dyld.all_image_info_addr, sizeof(images), &images)
        || !images.version || !images.count || images.count > HW70938_MAX_IMAGES
        || !aligned_pointer(images.array)) return false;
    for (uint32_t index = 0; index < images.count; ++index) {
        HwDyldImage64 record = {0};
        uint64_t record_address = images.array + (uint64_t)index * sizeof(record);
        last_probe_stage = HW70938_STAGE_DYLD_ARRAY;
        if (record_address < images.array
            || !read_exact(task, record_address, sizeof(record), &record)) return false;
        struct mach_header_64 header = {0};
        uint64_t address = record.address;
        last_probe_stage = HW70938_STAGE_IMAGE_HEADER;
        if (!aligned_pointer(address) || !read_exact(task, address, sizeof(header), &header)) return false;
        if (header.magic != MH_MAGIC_64 || header.cputype != CPU_TYPE_ARM64
            || header.filetype != MH_EXECUTE) continue;
        last_probe_stage = HW70938_STAGE_LOAD_COMMANDS;
        if (!header.ncmds || header.ncmds > 4096
            || header.sizeofcmds < sizeof(struct load_command)
            || header.sizeofcmds > HW70938_MAX_COMMANDS) return false;
        uint8_t *commands = malloc(header.sizeofcmds);
        if (!commands) return false;
        if (address > UINT64_MAX - sizeof(header)
            || !read_exact(task, address + sizeof(header), header.sizeofcmds, commands)) {
            free(commands);
            return false;
        }
        size_t cursor = 0;
        uint64_t preferred = 0;
        bool valid = true;
        for (uint32_t command = 0; command < header.ncmds; ++command) {
            if (cursor > header.sizeofcmds - sizeof(struct load_command)) { valid = false; break; }
            struct load_command load;
            memcpy(&load, commands + cursor, sizeof(load));
            if (load.cmdsize < sizeof(load) || load.cmdsize > header.sizeofcmds - cursor) {
                valid = false;
                break;
            }
            if (load.cmd == LC_SEGMENT_64) {
                struct segment_command_64 segment;
                if (load.cmdsize < sizeof(segment)) { valid = false; break; }
                memcpy(&segment, commands + cursor, sizeof(segment));
                if (!strncmp(segment.segname, "__TEXT", sizeof(segment.segname))) {
                    if (preferred || segment.fileoff || segment.filesize < sizeof(header)) {
                        valid = false;
                        break;
                    }
                    preferred = segment.vmaddr;
                }
            }
            cursor += load.cmdsize;
        }
        free(commands);
        if (!valid || cursor != header.sizeofcmds || preferred != profile->preferredBase
            || address < preferred) return false;
        *slide = address - preferred;
        last_probe_stage = HW70938_STAGE_DYLD_ARRAY;
        /* The first MH_EXECUTE is the main executable. Do not depend on every
         * later framework remaining mapped while dyld is loading/unloading. */
        return read_exact(task, dyld.all_image_info_addr, sizeof(after), &after)
            && !memcmp(&images, &after, sizeof(images));
    }
    last_probe_stage = HW70938_STAGE_IMAGE_HEADER;
    return false;
}

uint64_t hw70938_decode_player(uint64_t encoded, uint64_t key_a, uint32_t key_k) {
    return hw_client_decode_player(&profile_70938, encoded, key_a, key_k);
}

static uint32_t rotate_left_one(uint32_t value) {
    return (value << 1) | (value >> 31);
}

static uint32_t rotate_right(uint32_t value, unsigned count) {
    return (value >> count) | (value << (32u - count));
}

uint64_t hw_client_decode_player(const HwClientProfile *profile,
                               uint64_t encoded, uint64_t key_a, uint32_t key_k) {
    if (!profile) return 0;
    uint32_t low = (uint32_t)encoded;
    uint32_t high;
    switch (profile->decodeKind) {
        case HW_CLIENT_DECODE_XOR_ADD:
            high = (low + profile->decodeAddend) ^ (uint32_t)(encoded >> 32)
                ^ key_k ^ (low - (uint32_t)(key_a >> 32)) ^ (uint32_t)key_a;
            break;
        case HW_CLIENT_DECODE_ROT1_SUM_XOR:
            high = (uint32_t)(encoded >> 32) ^ (uint32_t)key_a
                ^ (low + rotate_left_one(key_k))
                ^ (low + rotate_left_one((uint32_t)(key_a >> 32))) ^ profile->decodeAddend;
            break;
        case HW_CLIENT_DECODE_MIDNIGHT_68974: {
            uint32_t twice = low << 1;
            high = (uint32_t)(encoded >> 32) ^ low ^ (profile->decodeAddend - twice)
                ^ rotate_right(key_k, 11)
                ^ ((rotate_right((uint32_t)key_a, 3) << 1) - low)
                ^ (twice - rotate_right((uint32_t)(key_a >> 32), 23));
            break;
        }
        default:
            return 0;
    }
    return ((uint64_t)high << 32) | low;
}

static bool valid_speed_row(const uint32_t row[10]) {
    static const uint32_t baseline[10] = {
        0x40200000u, 0x40e00000u, 0x40900000u, 0x40971c71u, 0x40200000u,
        0x3f800000u, 0x40e00000u, 0x40900000u, 0x40490fe0u, 0x4048f5c3u
    };
    static const uint32_t client[10] = {
        0x40200000u, 0x40e00000u, 0x40900000u, 0x40971c72u, 0x40200000u,
        0x3f800000u, 0x40e00000u, 0x40900000u, 0x40490fdbu, 0x40490fdbu
    };
    float run, flight;
    memcpy(&run, &row[1], sizeof(run));
    memcpy(&flight, &row[6], sizeof(flight));
    /* Discovery permits 200-unit originals; the shared speed control scales
     * both independently by up to 10. Identity reads keep raw feature words. */
    if (!isfinite(run) || run < 0.1f || run > 2000.0f
        || !isfinite(flight) || flight < 0.1f || flight > 2000.0f) return false;
    for (size_t index = 0; index < 10; ++index)
        if (index != 1 && index != 6 && row[index] != baseline[index] && row[index] != client[index]) return false;
    return true;
}

static bool valid_profile_speed_row(const HwClientProfile *profile, const uint32_t row[10]) {
    if (valid_speed_row(row)) return true;
    /* Silvermoon transmits the rounded decimal 4.72222, rather than the
     * constructor's full-precision swim speed. Keep the exact observed word
     * for ownership checks; normalize only this known profile's admission. */
    if (profile->build_number != 68974 || row[3] != UINT32_C(0x40971c6d)) return false;
    uint32_t normalized[10];
    memcpy(normalized, row, sizeof(normalized));
    normalized[3] = UINT32_C(0x40971c72);
    return valid_speed_row(normalized);
}

static bool snapshot(task_t task, uint64_t slide, const HwClientProfile *profile,
                     Hw70938Snapshot *out, bool strict) {
    uint64_t cache, key_a, key_k, context;
    last_probe_stage = HW70938_STAGE_GLOBALS;
    if (!slid_address(slide, profile->cacheVA, &cache)
        || !slid_address(slide, profile->keyAVA, &key_a)
        || !slid_address(slide, profile->keyKVA, &key_k)
        || !slid_address(slide, profile->contextVA, &context)
        || !read_exact(task, cache, sizeof(out->encoded), &out->encoded)
        || !read_exact(task, key_a, sizeof(out->key_a), &out->key_a)
        || !read_exact(task, key_k, sizeof(out->key_k), &out->key_k)
        || !read_exact(task, context, sizeof(out->context), &out->context)) return false;
    Hw70938Player *player = &out->player;
    player->slide = slide;
    player->objectContext = out->context;
    player->player = hw_client_decode_player(profile, out->encoded, out->key_a, out->key_k);
    last_probe_stage = HW70938_STAGE_CONTEXT;
    if (!aligned_pointer(player->objectContext)
        || !private_rw_span(task, player->objectContext,
            (size_t)profile->contextGUIDOffset + sizeof(player->activeGUID))
        || !read_exact(task, player->objectContext + profile->contextGUIDOffset,
            sizeof(player->activeGUID), player->activeGUID)) return false;
    uint8_t guid_bits = 0;
    for (size_t index = 0; index < sizeof(player->activeGUID); ++index) guid_bits |= player->activeGUID[index];
    if (!guid_bits) return false;
    last_probe_stage = HW70938_STAGE_PLAYER;
    size_t unit_span = profile->unitMoveOffset > profile->unitAliasOffset
        ? profile->unitMoveOffset : profile->unitAliasOffset;
    unit_span += sizeof(uint64_t);
    if (!aligned_pointer(player->player) || !private_rw_span(task, player->player, unit_span)
        || !read_exact(task, player->player + profile->unitMoveOffset,
            sizeof(player->movement), &player->movement)) return false;
    uint64_t alias = 0;
    last_probe_stage = HW70938_STAGE_MOVEMENT_ALIAS;
    if (!aligned_pointer(player->movement)
        || !read_exact(task, player->player + profile->unitAliasOffset, sizeof(alias), &alias)
        || alias != player->movement) return false;
    last_probe_stage = HW70938_STAGE_MOVEMENT_REGION;
    if (!private_rw_span(task, player->movement, movement_span(profile))) return false;
    last_probe_stage = HW70938_STAGE_VTABLE;
    if (!read_exact(task, player->movement, sizeof(player->vtable), &player->vtable)) return false;
    if (profile->movementIdentityKind == HW_MOVEMENT_IDENTITY_OWNER) {
        if (player->player > UINT64_MAX - profile->movementOwnerUnitOffset
            || player->vtable != player->player + profile->movementOwnerUnitOffset) return false;
        player->preferredVtable = 0;
    } else {
        if (!aligned_pointer(player->vtable) || player->vtable < slide) return false;
        player->preferredVtable = player->vtable - slide;
        uint64_t first_virtual = 0;
        if (!read_exact(task, player->vtable, sizeof(first_virtual), &first_virtual)
            || first_virtual < 4096 || (first_virtual & 3u)) return false;
    }
    last_probe_stage = HW70938_STAGE_SPEED_ROW;
    if (!read_exact(task, player->movement + profile->rowOffset, sizeof(player->speedRow), player->speedRow)
        || (strict && !valid_profile_speed_row(profile, player->speedRow))) return false;
    last_probe_stage = HW70938_STAGE_METADATA;
    if (!read_exact(task, player->movement + profile->flagsOffset, sizeof(player->movementFlags190), &player->movementFlags190)
        || (profile->flagsExtraOffset && !read_exact(task, player->movement + profile->flagsExtraOffset,
            sizeof(player->movementFlagsExtra), &player->movementFlagsExtra))) return false;
    if (profile->climbLayoutVerified && (!read_exact(task, player->movement + profile->collisionFlagsOffset, sizeof(player->flags378), &player->flags378)
        || !read_exact(task, player->movement + profile->hoverOffset, sizeof(player->hover260), &player->hover260)
        || !read_exact(task, player->movement + profile->radiusOffset, sizeof(player->radius2e4), &player->radius2e4)
        || !read_exact(task, player->movement + profile->climbOffset, sizeof(player->scalar2ec), &player->scalar2ec)
        || !read_exact(task, player->movement + profile->modelScaleOffset, sizeof(player->modelScale170), &player->modelScale170))) return false;
    if (strict && profile->climbLayoutVerified && (!isfinite(player->hover260) || !isfinite(player->radius2e4)
        || !isfinite(player->scalar2ec) || !isfinite(player->modelScale170))) return false;
    return true;
}

static bool prepare_probe(task_t task, pid_t pid, Hw70938Player *out) {
    last_probe_stage = HW70938_STAGE_ARGUMENT;
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (!MACH_PORT_VALID(task) || pid <= 1) return false;
    int actual_pid = 0;
    last_probe_stage = HW70938_STAGE_TASK_PID;
    return pid_for_task(task, &actual_pid) == KERN_SUCCESS && actual_pid == pid;
}

static bool snapshots_stable(const Hw70938Snapshot *first, const Hw70938Snapshot *second, bool strict) {
    const Hw70938Player *a = &first->player, *b = &second->player;
    /* Both flag words are live observations, never generation identifiers.
     * Discovery also requires a stable feature sample. Identity inspection
     * returns the latest raw features; the engine checks each feature itself. */
    bool generation = first->encoded == second->encoded && first->key_a == second->key_a
        && first->key_k == second->key_k && first->context == second->context
        && a->player == b->player && a->movement == b->movement && a->vtable == b->vtable
        && !memcmp(a->activeGUID, b->activeGUID, sizeof(a->activeGUID));
    if (!generation || !strict) return generation;
    return !memcmp(a->speedRow, b->speedRow, sizeof(a->speedRow))
        && !memcmp(&a->hover260, &b->hover260, sizeof(a->hover260))
        && !memcmp(&a->radius2e4, &b->radius2e4, sizeof(a->radius2e4))
        && !memcmp(&a->scalar2ec, &b->scalar2ec, sizeof(a->scalar2ec))
        && !memcmp(&a->modelScale170, &b->modelScale170, sizeof(a->modelScale170));
}

static int probe_at_slide(task_t task, pid_t pid, uint64_t slide,
                          const HwClientProfile *profile, Hw70938Player *out, bool strict) {
    if (!prepare_probe(task, pid, out)) return 0;
    last_probe_stage = HW70938_STAGE_PROFILE;
    if (!profile_valid(profile)) return 0;
    uint64_t address;
    struct mach_header_64 header = {0};
    last_probe_stage = HW70938_STAGE_IMAGE_HEADER;
    if ((slide & 4095u) || !slid_address(slide, profile->preferredBase, &address)
        || !read_exact(task, address, sizeof(header), &header)
        || header.magic != MH_MAGIC_64 || header.cputype != CPU_TYPE_ARM64
        || header.filetype != MH_EXECUTE || !header.ncmds || header.ncmds > 4096
        || header.sizeofcmds < sizeof(struct load_command)
        || header.sizeofcmds > HW70938_MAX_COMMANDS) return 0;
    Hw70938Snapshot first = {0}, second = {0};
    if (!snapshot(task, slide, profile, &first, strict)
        || !snapshot(task, slide, profile, &second, strict)) return 0;
    last_probe_stage = HW70938_STAGE_UNSTABLE;
    if (!snapshots_stable(&first, &second, strict)) return 0;
    *out = second.player;
    last_probe_stage = HW70938_STAGE_OK;
    return 1;
}

int hw70938_probe_at_slide(task_t task, pid_t pid, uint64_t slide, Hw70938Player *out) {
    return hw_client_probe_at_slide(task, pid, slide, &profile_70938, out);
}

int hw70938_identity_at_slide(task_t task, pid_t pid, uint64_t slide, Hw70938Player *out) {
    return hw_client_identity_at_slide(task, pid, slide, &profile_70938, out);
}

int hw70938_probe(task_t task, pid_t pid, Hw70938Player *out) {
    return hw_client_probe(task, pid, &profile_70938, out);
}

int hw_client_probe_at_slide(task_t task, pid_t pid, uint64_t slide,
                             const HwClientProfile *profile, HwClientPlayer *out) {
    return probe_at_slide(task, pid, slide, profile, out, true);
}

int hw_client_identity_at_slide(task_t task, pid_t pid, uint64_t slide,
                                const HwClientProfile *profile, HwClientPlayer *out) {
    return probe_at_slide(task, pid, slide, profile, out, false);
}

int hw_client_probe(task_t task, pid_t pid, const HwClientProfile *profile, HwClientPlayer *out) {
    if (!prepare_probe(task, pid, out)) return 0;
    last_probe_stage = HW70938_STAGE_PROFILE;
    if (!profile_valid(profile)) return 0;
    uint64_t slide = 0;
    if (!image_slide(task, profile, &slide)) return 0;
    return hw_client_probe_at_slide(task, pid, slide, profile, out);
}

int hw_client_inspect(task_t task, pid_t pid, const HwClientProfile *profile, HwClientPlayer *out) {
    if (!prepare_probe(task, pid, out)) return 0;
    last_probe_stage = HW70938_STAGE_PROFILE;
    if (!profile_valid(profile)) return 0;
    uint64_t slide = 0;
    if (!image_slide(task, profile, &slide)) return 0;
    return probe_at_slide(task, pid, slide, profile, out, false);
}

#ifdef HW70938_TEST
#include <assert.h>
#include <stdio.h>

static uint64_t encode_fixture(uint64_t pointer, uint64_t key_a, uint32_t key_k) {
    uint32_t low = (uint32_t)pointer;
    uint32_t high = (uint32_t)(pointer >> 32) ^ (low + UINT32_C(0x50c1c54b))
        ^ key_k ^ (low - (uint32_t)(key_a >> 32)) ^ (uint32_t)key_a;
    return ((uint64_t)high << 32) | low;
}

static uint64_t encode_70888_fixture(uint64_t pointer, uint64_t key_a, uint32_t key_k) {
    /* Independent transcription of the inverse store at 0x101727924..954. */
    uint32_t low = (uint32_t)pointer;
    uint32_t rotated_k = (uint32_t)((uint64_t)key_k * 2 + (key_k >> 31));
    uint32_t a_high = (uint32_t)(key_a >> 32);
    uint32_t rotated_a = (uint32_t)((uint64_t)a_high * 2 + (a_high >> 31));
    uint32_t high = (uint32_t)(pointer >> 32) ^ (uint32_t)key_a
        ^ (low + rotated_k) ^ (low + rotated_a) ^ UINT32_C(0xcd2db437);
    return ((uint64_t)high << 32) | low;
}

int main(void) {
    uint32_t boosted_row[10] = {0x40200000u, 0x40e00000u, 0x40900000u,
        0x40971c72u, 0x40200000u, 0x3f800000u, 0x40e00000u,
        0x40900000u, 0x40490fdbu, 0x40490fdbu};
    assert(valid_speed_row(boosted_row));
    float boosted_run = 70.0f, boosted_flight = 140.0f;
    memcpy(&boosted_row[1], &boosted_run, sizeof(boosted_run));
    memcpy(&boosted_row[6], &boosted_flight, sizeof(boosted_flight));
    assert(valid_speed_row(boosted_row));
    boosted_flight = 2000.0f;
    memcpy(&boosted_row[6], &boosted_flight, sizeof(boosted_flight));
    assert(valid_speed_row(boosted_row));
    boosted_flight = 2001.0f;
    memcpy(&boosted_row[6], &boosted_flight, sizeof(boosted_flight));
    assert(!valid_speed_row(boosted_row));
    boosted_flight = NAN;
    memcpy(&boosted_row[6], &boosted_flight, sizeof(boosted_flight));
    assert(!valid_speed_row(boosted_row));
    boosted_flight = 140.0f;
    memcpy(&boosted_row[6], &boosted_flight, sizeof(boosted_flight));
    boosted_row[7] ^= 1u;
    assert(!valid_speed_row(boosted_row));
    const HwClientProfile *registered = hw_client_profile_for_build(70938);
    assert(registered == &profile_70938 && profile_valid(registered));
    const HwClientProfile *older = hw_client_profile_for_build(70888);
    assert(older == &profile_70888 && profile_valid(older) && older != registered);
    assert(older->decodeKind == HW_CLIENT_DECODE_ROT1_SUM_XOR);
    const HwClientProfile *midnight = hw_client_profile_for_build(68974);
    assert(midnight == &profile_68974 && profile_valid(midnight));
    assert(midnight->movementIdentityKind == HW_MOVEMENT_IDENTITY_OWNER
        && midnight->movementOwnerUnitOffset == 8 && midnight->movementVtable == 0);
    assert(midnight->rowOffset == 0x23c && midnight->runOffset == 0x240);
    const uint32_t silvermoon_row[10] = {
        0x40200000u, 0x40e8f5c2u, 0x40900000u, 0x40971c6du, 0x40200000u,
        0x3f800000u, 0x40e00000u, 0x40900000u, 0x40490fdbu, 0x40490fdbu
    };
    assert(valid_profile_speed_row(midnight, silvermoon_row));
    assert(!valid_profile_speed_row(registered, silvermoon_row));
    /* Independent native inverse-store instruction model, recorded in
     * work/midnight-68974/player-decoder-vectors.json. */
    const struct { uint64_t encoded, a, pointer, null_encoded; uint32_t k; } vectors[] = {
        {UINT64_C(0x05c6cfbe161c2fa9), UINT64_C(0x7de7bdc4046e887e), UINT64_C(0x5be79a8a161c2fa9), UINT64_C(0x9ba6ab1600000000), UINT32_C(0x49d05a1f)},
        {UINT64_C(0x4990d0ad3013c6f5), UINT64_C(0x31d3c30d05d60bd9), UINT64_C(0x0cfc5db43013c6f5), UINT64_C(0xa5cb111b00000000), UINT32_C(0xb993b6a8)},
        {UINT64_C(0xdd40b2aa6d6f63f7), UINT64_C(0xee193fc0f17ab611), UINT64_C(0xe349de6b6d6f63f7), UINT64_C(0xa329eb1700000000), UINT32_C(0x3be58bd9)},
        {UINT64_C(0xc8af254a1a919a57), UINT64_C(0xafeae6624ca84377), UINT64_C(0x1c5ddd561a919a57), UINT64_C(0x8dc91aa200000000), UINT32_C(0x03a6c8e8)}
    };
    for (size_t i = 0; i < sizeof(vectors) / sizeof(vectors[0]); ++i) {
        assert(hw_client_decode_player(midnight, vectors[i].encoded, vectors[i].a, vectors[i].k) == vectors[i].pointer);
        assert(hw_client_decode_player(midnight, vectors[i].null_encoded, vectors[i].a, vectors[i].k) == 0);
    }
    assert(older->cacheVA == UINT64_C(0x103888718)
        && older->movementVtable == UINT64_C(0x103524858));
    assert(movement_span(older) == 0x37c);
    assert(older->positionLayoutVerified && older->positionOffset == 0x20
        && older->parentGUIDOffset == 0x10 && older->contextMapOffset == 0x20 && older->splineOffset == 0x2b0);
    assert(registered->positionLayoutVerified && registered->positionOffset == 0x20
        && registered->parentGUIDOffset == 0x10 && registered->contextMapOffset == 0x20 && registered->splineOffset == 0x2b0);
    assert(!hw_client_profile_for_build(UINT32_MAX));
    assert(registered->movementVtable == HW70938_EXPECTED_MOVEMENT_VTABLE);
    assert(movement_span(registered) == 0x37c);
    HwClientProfile variant = *registered;
    variant.movementLayoutVerified = false;
    assert(!profile_valid(&variant));
    variant = *registered;
    variant.decodeKind = UINT32_MAX;
    assert(!profile_valid(&variant));
    assert(!hw_client_decode_player(&variant, 1, 2, 3));
    variant = *registered;
    variant.runOffset += sizeof(float);
    assert(!profile_valid(&variant));
    variant = *registered;
    variant.flagsOffset = 0x488;
    assert(profile_valid(&variant) && movement_span(&variant) == 0x490);
    variant = *registered;
    variant.decodeAddend = UINT32_C(0x91aabbcc);
    assert(hw_client_decode_player(&variant, UINT64_C(0x3f3e2113abcdef80),
        UINT64_C(0x123456789abcdef0), UINT32_C(0x13579bdf)) == UINT64_C(0x12345678abcdef80));
    assert(rotate_left_one(UINT32_C(0x80000000)) == 1);
    assert(rotate_left_one(UINT32_MAX) == UINT32_MAX);
    assert(hw_client_decode_player(older, UINT64_C(0x47ee87f1abcdef80),
        UINT64_C(0x123456789abcdef0), UINT32_C(0x13579bdf)) == UINT64_C(0x12345678abcdef80));
    assert(hw70938_decode_player(UINT64_C(0x47ee87f1abcdef80),
        UINT64_C(0x123456789abcdef0), UINT32_C(0x13579bdf)) != UINT64_C(0x12345678abcdef80));
    /* Independent encoded-null initializer at 0x1010b3358..3380. */
    const uint64_t key_a = UINT64_C(0x123456789abcdef0);
    const uint32_t key_k = UINT32_C(0x13579bdf);
    uint32_t null_high = UINT32_C(0x50c1c54b) ^ key_k
        ^ (0u - (uint32_t)(key_a >> 32)) ^ (uint32_t)key_a;
    assert(hw70938_decode_player((uint64_t)null_high << 32, key_a, key_k) == 0);
    /* Independent 70888 reset 0x10172acc0..ad80 constructs high as
     * ROL(Ahi,1) ^ ROL(K,1) ^ Alo ^ C, then shifts that value by 32. */
    assert(hw_client_decode_player(older, UINT64_C(0x5556f18900000000), key_a, key_k) == 0);
    uint64_t state = UINT64_C(0x9e3779b97f4a7c15);
    for (size_t index = 0; index < 10000; ++index) {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        uint64_t pointer = state;
        uint64_t a = state ^ UINT64_C(0xdeadbeef13579bdf);
        uint32_t k = (uint32_t)(state >> 17);
        uint64_t encoded = encode_fixture(pointer, a, k);
        assert(hw70938_decode_player(encoded, a, k) == pointer);
        encoded = encode_70888_fixture(pointer, a, k);
        assert(hw_client_decode_player(older, encoded, a, k) == pointer);
    }
    assert(!aligned_pointer(0) && !aligned_pointer(0x1001) && aligned_pointer(0x1000));
    uint64_t address;
    assert(!slid_address(UINT64_MAX, 1, &address));
    assert(slid_address(0x1000, HW70938_CACHE_VA, &address) && address == HW70938_CACHE_VA + 0x1000);
    Hw70938Player output;
    memset(&output, 0xff, sizeof(output));
    assert(!hw70938_probe(MACH_PORT_NULL, 0, &output));
    assert(hw70938_last_probe_stage() == HW70938_STAGE_ARGUMENT);
    Hw70938Player empty = {0};
    assert(!memcmp(&output, &empty, sizeof(output)));
    assert(!hw70938_probe_at_slide(MACH_PORT_NULL, 0, 0, &output));
    assert(!memcmp(&output, &empty, sizeof(output)));
    assert(!hw70938_identity_at_slide(MACH_PORT_NULL, 0, 0, &output));
    assert(!memcmp(&output, &empty, sizeof(output)));
    /* Moving status flags cannot masquerade as object replacement. Changed
     * generation/keys fail both modes; geometry changes fail discovery only. */
    Hw70938Snapshot first = {0}, second = {0};
    first.player.player = second.player.player = 0x10000;
    first.player.movement = second.player.movement = 0x20000;
    first.player.activeGUID[0] = second.player.activeGUID[0] = 1;
    second.player.flags378 = 0x400u;
    second.player.movementFlags190 = UINT64_C(0x00800000);
    assert(snapshots_stable(&first, &second, true));
    assert(snapshots_stable(&first, &second, false));
    second.player.activeGUID[0] = 2;
    assert(!snapshots_stable(&first, &second, true));
    assert(!snapshots_stable(&first, &second, false));
    second.player.activeGUID[0] = 1;
    second.player.scalar2ec = 90;
    assert(!snapshots_stable(&first, &second, true));
    assert(snapshots_stable(&first, &second, false));
    second.player.scalar2ec = 0;
    second.key_k = 1;
    assert(!snapshots_stable(&first, &second, true));
    assert(!snapshots_stable(&first, &second, false));
    second.key_k = 0;
    uint32_t nan_word = UINT32_C(0x7fc01234);
    memcpy(&first.player.scalar2ec, &nan_word, sizeof(nan_word));
    memcpy(&second.player.scalar2ec, &nan_word, sizeof(nan_word));
    first.player.speedRow[1] = second.player.speedRow[1] = nan_word;
    assert(snapshots_stable(&first, &second, true));
    second.player.speedRow[1] ^= 1u;
    assert(!snapshots_stable(&first, &second, true));
    assert(snapshots_stable(&first, &second, false));
    puts("68974/70888/70938 read-only decoder fixtures passed; no target process was attached or read.");
    return 0;
}
#endif
