#ifndef HWOW_CLIENT_PROFILE_WINDOWS_H
#define HWOW_CLIENT_PROFILE_WINDOWS_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    HW_WINDOWS_ROOT_PLAIN = 0,
    HW_WINDOWS_ROOT_MIDNIGHT_68974 = 1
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

#undef HW_WINDOWS_EXPERIMENTAL_CAPABILITY

#endif
