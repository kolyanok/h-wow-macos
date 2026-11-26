#ifndef HWOW_CLIENT70938_H
#define HWOW_CLIENT70938_H

#include <mach/mach.h>
#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HW70938_EXPECTED_MOVEMENT_VTABLE UINT64_C(0x103530858)

typedef struct {
    uint64_t slide;
    uint64_t player;
    uint64_t movement;
    uint64_t objectContext;
    uint8_t activeGUID[16];
    uint64_t vtable;
    uint64_t preferredVtable;
    uint32_t speedRow[10];
    uint64_t movementFlags190;
    uint32_t movementFlagsExtra;
    uint32_t flags378;
    float hover260;
    float radius2e4;
    float scalar2ec;
    float modelScale170;
} Hw70938Player;

typedef Hw70938Player HwClientPlayer;

typedef enum {
    HW_CLIENT_DECODE_XOR_ADD = 1,
    HW_CLIENT_DECODE_ROT1_SUM_XOR = 2,
    HW_CLIENT_DECODE_MIDNIGHT_68974 = 3
} HwClientDecodeKind;

typedef enum {
    HW_MOVEMENT_IDENTITY_VTABLE = 0,
    HW_MOVEMENT_IDENTITY_OWNER = 1
} HwMovementIdentityKind;

typedef struct {
    uint32_t build_number;
    bool movementLayoutVerified;
    uint64_t preferredBase;
    uint64_t cacheVA, keyAVA, keyKVA, contextVA;
    uint64_t movementVtable;
    uint32_t movementIdentityKind;
    uint32_t movementOwnerUnitOffset;
    /* decodeAddend is the added constant for XOR_ADD and the final XOR
     * constant for ROT1_SUM_XOR. The layouts are distinct decoder contracts. */
    uint32_t decodeKind, decodeAddend;
    uint32_t contextGUIDOffset;
    uint32_t unitMoveOffset, unitAliasOffset;
    uint32_t rowOffset, runOffset, flagsOffset;
    uint32_t climbOffset, hoverOffset, radiusOffset, modelScaleOffset;
    uint32_t collisionFlagsOffset;
    bool climbLayoutVerified, flyLayoutVerified, flightStopLayoutVerified;
    uint32_t cachedSpeedOffset, pitchOffset, pitchSnapshotOffset;
    uint32_t climbGateMask, groundedBusyOffset, groundedBusyMask;
    uint32_t flagsExtraOffset;
    uint64_t advancedFlyingMask;
    uint32_t advancedFlyingExtraMask;
    uint64_t touchingGroundMask, positionInputMask, positionForbiddenMask, flightStopInputMask;
    bool positionLayoutVerified;
    uint32_t positionOffset, parentGUIDOffset, contextMapOffset, splineOffset;
    uint32_t splineFlagsOffset, splineInactiveMask;
} HwClientProfile;

/* Registry entries exist only after static layout/decoder verification. The
 * engine must additionally pin the selected build to its full executable hash
 * before using a profile. Build numbers alone do not establish compatibility. */
const HwClientProfile *hw_client_profile_for_build(uint32_t build);
int hw_client_probe(task_t task, pid_t pid, const HwClientProfile *profile, HwClientPlayer *out);
/* Diagnostic only: same process, owner and allocation identity checks, with
 * raw feature words instead of discovery value ranges. No remote writes. */
int hw_client_inspect(task_t task, pid_t pid, const HwClientProfile *profile, HwClientPlayer *out);
int hw_client_probe_at_slide(task_t task, pid_t pid, uint64_t slide,
    const HwClientProfile *profile, HwClientPlayer *out);
int hw_client_identity_at_slide(task_t task, pid_t pid, uint64_t slide,
    const HwClientProfile *profile, HwClientPlayer *out);
uint64_t hw_client_decode_player(const HwClientProfile *profile,
    uint64_t encoded, uint64_t key_a, uint32_t key_k);

/* Read-only inspection of an already-owned task port. This API never attaches,
 * calls client code, changes protections, or writes remote memory. An unknown,
 * changing, or unavailable state returns zero and clears the output. */
int hw70938_probe(task_t task, pid_t pid, Hw70938Player *out);

/* Reuses a slide returned by a successful full probe, rechecking the main
 * executable header and task PID before inspecting the same globals. */
int hw70938_probe_at_slide(task_t task, pid_t pid, uint64_t slide, Hw70938Player *out);

/* Same stable generation/allocation checks, returning raw feature words even
 * when they are outside discovery ranges or contain non-finite floats. Feature
 * words may change between the identity samples and are not generation keys. This
 * lets the owner distinguish its own/original words from external changes.
 * It does not authorize a remote write; feature-specific guards still apply. */
int hw70938_identity_at_slide(task_t task, pid_t pid, uint64_t slide, Hw70938Player *out);

typedef enum {
    HW70938_STAGE_OK = 0,
    HW70938_STAGE_ARGUMENT,
    HW70938_STAGE_TASK_PID,
    HW70938_STAGE_DYLD_INFO,
    HW70938_STAGE_DYLD_ARRAY,
    HW70938_STAGE_IMAGE_HEADER,
    HW70938_STAGE_LOAD_COMMANDS,
    HW70938_STAGE_GLOBALS,
    HW70938_STAGE_CONTEXT,
    HW70938_STAGE_PLAYER,
    HW70938_STAGE_MOVEMENT_ALIAS,
    HW70938_STAGE_MOVEMENT_REGION,
    HW70938_STAGE_VTABLE,
    HW70938_STAGE_SPEED_ROW,
    HW70938_STAGE_METADATA,
    HW70938_STAGE_UNSTABLE,
    HW70938_STAGE_PROFILE
} Hw70938ProbeStage;

/* Probe calls and this diagnostic getter must share one serial worker queue. */
int hw70938_last_probe_stage(void);
const char *hw70938_probe_stage_name(int stage);

/* Pure translation of the active-player getter's protected cache format. */
uint64_t hw70938_decode_player(uint64_t encoded, uint64_t key_a, uint32_t key_k);

#ifdef __cplusplus
}
#endif
#endif
