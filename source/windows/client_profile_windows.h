#ifndef HWOW_CLIENT_PROFILE_WINDOWS_H
#define HWOW_CLIENT_PROFILE_WINDOWS_H

#include <stdbool.h>
#include <stdint.h>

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

    /* The initial implementation supports a plain pointer root followed by
     * explicit pointer dereferences. An encoded root requires a separate,
     * audited decoder before read_layout_verified may be set. */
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

static const HWWindowsClientProfile hw_windows_midnight_68974 = {
    .build = 68974,
    .sha256 = "8cbbbe902617cb75ecd51b8dbe05bfdd029a586dfa9cf66aeb5704b55588151e",
    .preferred_image_base = UINT64_C(0x140000000),
    .image_size = UINT32_C(0x6c4e000),
    .read_layout_verified = false,
    .speed_verified = false,
    .teleport_verified = false,
    .flight_verified = false
};

#endif
