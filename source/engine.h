#ifndef HWOW_LOCAL_ENGINE_H
#define HWOW_LOCAL_ENGINE_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct HWEngine HWEngine;

#define HW_SPEED_MIN_MULTIPLIER 1.0f
#define HW_SPEED_MAX_MULTIPLIER 10.0f

typedef struct {
    int32_t pid;
    int32_t supported;
    char name[128];
    char path[1024];
} HWProcess;

typedef struct {
    float x, y, z;
    uint32_t mapID;
    uint64_t generation;
} HWPosition;

typedef void (*HWProgressCallback)(void *context, uint64_t scanned_bytes);

/* Every engine API except cancel must be called on one serial worker queue.
 * Call tick about every 100 ms while attached. No API launches the game.
 * reset_cancel/cancel are atomic and may be called from the UI thread. Reset
 * immediately before queuing an explicit new connection/search request. */
int hw_list_processes(HWProcess *out, int capacity);
HWEngine *hw_engine_create(void);
/* Called on the same serial engine queue. Russian is the default; nonzero
 * selects English. A disconnected engine receives a localized initial prompt. */
void hw_engine_set_language(HWEngine *engine, int32_t english);
void hw_engine_destroy(HWEngine *engine);
int hw_engine_attach(HWEngine *engine, int32_t pid);
int hw_engine_discover(HWEngine *engine, HWProgressCallback callback, void *context);
/* Read-only two-position calibration when discovery finds several rows.
 * A successful first call advances stage 1 -> 2; a successful second call
 * makes the uniquely matched row ready. Neither call enables speed. */
int hw_engine_calibrate_position(HWEngine *engine, float x, float y);
int hw_engine_calibration_stage(const HWEngine *engine);
int hw_engine_set_speed(HWEngine *engine, float multiplier);
int hw_engine_disable(HWEngine *engine);
int hw_engine_set_climb(HWEngine *engine, int enabled);
int hw_engine_set_fly(HWEngine *engine, int enabled);
/* Position operations require the current verified player and world scope.
 * generation/mapID must come from a successful explicit read in this session.
 * Teleport is one shot: it is never retried or restored during shutdown. */
int hw_engine_read_position(HWEngine *engine, HWPosition *out);
int hw_engine_teleport(HWEngine *engine, const HWPosition *target);
int hw_engine_is_teleport_ready(const HWEngine *engine);
uint64_t hw_engine_position_generation(const HWEngine *engine);
int hw_engine_tick(HWEngine *engine);
int hw_engine_detach(HWEngine *engine);
void hw_engine_cancel(HWEngine *engine);
void hw_engine_reset_cancel(HWEngine *engine);

int hw_engine_is_attached(const HWEngine *engine);
int hw_engine_is_ready(const HWEngine *engine);
int hw_engine_is_speed_ready(const HWEngine *engine);
int hw_engine_is_active(const HWEngine *engine);
int hw_engine_has_pending_restore(const HWEngine *engine);
int hw_engine_has_speed_pending_restore(const HWEngine *engine);
int hw_engine_is_climb_ready(const HWEngine *engine);
int hw_engine_is_climb_active(const HWEngine *engine);
int hw_engine_has_climb_pending_restore(const HWEngine *engine);
int hw_engine_is_fly_ready(const HWEngine *engine);
int hw_engine_is_fly_active(const HWEngine *engine);
int hw_engine_is_fly_airborne(const HWEngine *engine);
int hw_engine_fly_was_withdrawn(const HWEngine *engine);
int hw_engine_has_fly_pending_restore(const HWEngine *engine);
int32_t hw_engine_pid(const HWEngine *engine);
int32_t hw_engine_build(const HWEngine *engine);
float hw_engine_multiplier(const HWEngine *engine);
float hw_engine_current_speed(const HWEngine *engine);
float hw_engine_current_flight_speed(const HWEngine *engine);
const char *hw_engine_message(const HWEngine *engine);
/* Diagnostics for the Windows engine: the stage name of the last failed character snapshot (NULL
 * after a successful one) and a text dump of the current root pointers for the attached client. */
const char *hw_engine_last_failure(const HWEngine *engine);
void hw_engine_debug_text(HWEngine *engine, char *out, size_t capacity);

#ifdef __cplusplus
}
#endif
#endif
