#ifndef HWOW_CLIENT_PROFILE_WINDOWS_H
#define HWOW_CLIENT_PROFILE_WINDOWS_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    HW_WINDOWS_ROOT_PLAIN = 0,
    HW_WINDOWS_ROOT_MIDNIGHT_68974 = 1,
    /* Forever 1.60.1.70888 Win64: the world context (.data -> World; GUID at +0x10, map at +0x20) and a
     * .data-rooted vector of 16-byte records whose +8 is an object pointer. The record whose object carries
     * the world's active GUID is the player. Verified live under CrossOver: two probes, one session. */
    HW_WINDOWS_ROOT_FOREVER_70888 = 2
} HWWindowsRootKind;

/* A hash identifies a distribution; it does not prove a memory layout. Each
 * capability stays disabled until its Windows layout is independently verified.
 * No address from the ARM64/macOS profiles is used by this backend. */
typedef struct HWWindowsClientProfile {
    uint32_t build;
    const char *sha256;
    uint64_t preferred_image_base;
    uint32_t image_size;
    bool read_layout_verified;
    bool speed_verified;
    bool teleport_verified;
    bool flight_verified;
    bool read_speed_values;
    HWWindowsRootKind root_kind;
    uint32_t world_context_rva, object_manager_rva;
    uint32_t encoded_player_rva, key_pointer_rva;
    uint32_t movement_alias_offset, movement_owner_bias;

    /* Plain roots retain explicit pointer paths. The Midnight resolver uses
     * a current world GUID, generation-checked manager handle and cache cross-
     * check; none of its current pointers or GUID values are stored here. */
    uint32_t player_root_rva;
    /* FOREVER_70888: player_root_rva is the .data slot pointing at a pool of element_size-byte
     * {tag, Object*} records; the record whose object carries the active GUID is the player.
     * scan_records records are examined. player_root_end_rva, when set, is an optional bound that
     * only widens the scan (it is ignored unless it is a plausible multiple of element_size). */
    uint32_t player_root_end_rva;
    uint32_t element_size;
    uint32_t element_object_offset;
    uint32_t scan_records;
    uint32_t player_path[6];
    uint32_t player_path_depth;
    uint32_t movement_offset;
    bool movement_is_inline;
    uint32_t guid_offset;
    bool map_is_global;
    uint32_t map_rva_or_offset;
    uint32_t position_offset;
    uint32_t run_speed_offset;
    uint32_t flight_speed_offset;
    uint32_t flags_offset;
    uint32_t transport_offset;
    uint32_t transport_size;
    uint32_t path_flags_offset;
    uint32_t path_active_mask;
    /* Landing guards for clearing a flight permission while the flying bit is set. A profile that
     * models them (Forever) requires the ground bit set, the input bits clear, a busy word clear
     * and three idle words with their sign bit clear; a profile without them (Midnight) only waits
     * for the flying bit to clear. Offsets are relative to the movement object, 0 disables a check. */
    uint32_t landing_ground_mask, landing_input_mask;
    uint32_t landing_busy_offset, landing_busy_mask;
    uint32_t landing_pitch_offset, landing_pitch_snapshot_offset, landing_cached_speed_offset;
    uint32_t moving_mask;
    uint32_t airborne_mask;
    uint32_t can_fly_mask;
    uint32_t movement_vtable_rva;
} HWWindowsClientProfile;

/* Compile-only opt-in for a separately labelled manual-test package. The memory
 * layout was read-validated; live movement writes have not been tested. */
#if defined(HW_WINDOWS_EXPERIMENTAL_WRITES) && HW_WINDOWS_EXPERIMENTAL_WRITES
#define HW_WINDOWS_EXPERIMENTAL_CAPABILITY true
#else
#define HW_WINDOWS_EXPERIMENTAL_CAPABILITY false
#endif

static const HWWindowsClientProfile hw_windows_midnight_68974 = {
    .build = 68974,
    .sha256 = "8cbbbe902617cb75ecd51b8dbe05bfdd029a586dfa9cf66aeb5704b55588151e",
    .preferred_image_base = UINT64_C(0x140000000),
    .image_size = UINT32_C(0x6c4e000),
    .read_layout_verified = true,
    .speed_verified = HW_WINDOWS_EXPERIMENTAL_CAPABILITY,
    .teleport_verified = HW_WINDOWS_EXPERIMENTAL_CAPABILITY,
    .flight_verified = false,
    .read_speed_values = true,
    .root_kind = HW_WINDOWS_ROOT_MIDNIGHT_68974,
    .world_context_rva = 0x65d30f0, .object_manager_rva = 0x65d30f8,
    .encoded_player_rva = 0x48b5960, .key_pointer_rva = 0x4405948,
    .movement_offset = 0xa8, .movement_alias_offset = 0xe0, .movement_owner_bias = 8,
    .guid_offset = 0x10, .map_rva_or_offset = 0x20,
    .position_offset = 0x18, .run_speed_offset = 0x240, .flight_speed_offset = 0x254,
    .flags_offset = 0x190, .transport_offset = 8, .transport_size = 16,
    /* Route fields are unverified. Experimental teleport requires every known
     * primary flag clear, plus the independent position/parent/map guards. */
    .moving_mask = UINT32_MAX
};

/* Forever 1.60.1.70888, Windows x64, WoW.exe SHA-256 054a166a... (official product files from the
 * realm's CDN). Structure offsets come from the verified ARM64 70888 profile (same build, the
 * Midnight Windows profile confirms that these member offsets are shared across platforms);
 * the .data roots and the movement vtable were read from the live Win64 process:
 *   .data 0x6c34978 -> World (+0x10 active GUID, +0x20 map; the client writes it at 0x2616f5)
 *   .data 0x4cce5f8 -> pool of 16-byte {tag, Object*} records; the active player is record 0 in
 *   every observed session, further records belong to other players/free slots. 0x4cce600 points
 *   inside the same pool (an allocation cursor), so it is only an optional scan bound.
 *   movement vtable = image + 0x40961e0; player vtable = image + 0x40e64f8
 * Speed row at +0x238 (run +0x23c, flight +0x250), flags at +0x190, position +0x20, transport +0x10.
 * Teleport guards use the ARM64 profile's position-input and position-forbidden bits. */
static const HWWindowsClientProfile hw_windows_forever_70888 = {
    .build = 70888,
    .sha256 = "054a166a86c2ab79f49366d319458a77c0653f0410c6add534385796f1dc32a9",
    .preferred_image_base = UINT64_C(0x140000000),
    .image_size = UINT32_C(0x730d000),
    .read_layout_verified = true,
    .speed_verified = HW_WINDOWS_EXPERIMENTAL_CAPABILITY,
    .teleport_verified = HW_WINDOWS_EXPERIMENTAL_CAPABILITY,
    /* Flight: the ARM64 70888 profile's verified permission byte (flags +2 bit 7 = bit 23) and
     * flying bit (bit 24), with its ground/input/busy/idle landing guards. Experimental only. */
    .flight_verified = HW_WINDOWS_EXPERIMENTAL_CAPABILITY,
    .read_speed_values = true,
    .root_kind = HW_WINDOWS_ROOT_FOREVER_70888,
    .world_context_rva = 0x6c34978, .map_rva_or_offset = 0x20,
    .player_root_rva = 0x4cce5f8, .player_root_end_rva = 0x4cce600,
    .element_size = 16, .element_object_offset = 8, .scan_records = 64,
    .movement_offset = 0xa8, .movement_is_inline = false, .movement_alias_offset = 0xe0,
    .movement_vtable_rva = 0x40961e0,
    .guid_offset = 0x10,
    .position_offset = 0x20, .run_speed_offset = 0x23c, .flight_speed_offset = 0x250,
    .flags_offset = 0x190, .transport_offset = 0x10, .transport_size = 16,
    /* ARM64 70888: positionInputMask = 0xff | bit21 | bit22 (0x6000ff), positionForbiddenMask = bit11 | bit12 (0x1800).
     * Teleport requires all of them clear; the spline-active bit is not modelled here (mask 0). */
    .moving_mask = UINT32_C(0x6018ff),   /* 0xff | 1<<21 | 1<<22 | 1<<11 | 1<<12 */
    .can_fly_mask = UINT32_C(1) << 23, .airborne_mask = UINT32_C(1) << 24,
    .landing_ground_mask = UINT32_C(1) << 31, .landing_input_mask = UINT32_C(0x6000c0), /* 1<<6 | 1<<7 | 1<<21 | 1<<22 */
    .landing_busy_offset = 0x378, .landing_busy_mask = UINT32_C(0x200000),
    .landing_pitch_offset = 0x34, .landing_pitch_snapshot_offset = 0x1a8, .landing_cached_speed_offset = 0x234,
    .path_active_mask = 0
};

#undef HW_WINDOWS_EXPERIMENTAL_CAPABILITY

#endif
