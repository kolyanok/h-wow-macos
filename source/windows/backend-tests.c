#define HW_WINDOWS_ENGINE_TEST 1
#include "engine_windows.c"
#include <assert.h>

static const HWWindowsClientProfile fixture_profile = {
    .build = 68974, .sha256 = "synthetic-fixture-only",
    .read_layout_verified = true, .speed_verified = true,
    .teleport_verified = true, .flight_verified = true,
    .position_offset = 0x40, .run_speed_offset = 0x100,
    .flight_speed_offset = 0x104, .flags_offset = 0x108,
    .transport_offset = 0x110, .transport_size = 16,
    .path_flags_offset = 0x120, .path_active_mask = 1,
    .moving_mask = 1, .airborne_mask = 2, .can_fly_mask = 4
};

static HWEngine *fixture(HWTestMemory *memory) {
    memset(memory, 0, sizeof(*memory));
    memory->alive = true;
    memory->identity = 42;
    memory->snapshot.player = UINT64_C(0x200000);
    memory->snapshot.movement = UINT64_C(0x300000);
    memory->snapshot.guid[0] = UINT64_C(0x123456789);
    memory->snapshot.guid[1] = UINT64_C(0xdeadbeef);
    memory->snapshot.map = 1;
    memory->snapshot.xyz[0] = 100;
    memory->snapshot.xyz[1] = 200;
    memory->snapshot.xyz[2] = 30;
    memory->snapshot.run = 7;
    memory->snapshot.flight = 7;
    HWEngine *e = hw_engine_create();
    assert(e);
    hw_engine_set_language(e, 1);
    e->test = memory;
    e->test_identity = memory->identity;
    e->process = (HANDLE)(uintptr_t)1;
    e->pid = 123;
    e->profile = &fixture_profile;
    e->attached = true;
    assert(hw_engine_discover(e, NULL, NULL));
    return e;
}

static void profile_and_bounds(void) {
    assert(!hw_windows_midnight_68974.read_layout_verified);
    assert(!hw_windows_midnight_68974.speed_verified);
    assert(!hw_windows_midnight_68974.flight_verified);
    assert(!hw_windows_midnight_68974.teleport_verified);
    assert(!strcmp(hw_windows_midnight_68974.sha256,
                   "8cbbbe902617cb75ecd51b8dbe05bfdd029a586dfa9cf66aeb5704b55588151e"));
    HWTestMemory memory;
    HWEngine *e = fixture(&memory);
    e->ready = false;
    e->profile = &hw_windows_midnight_68974;
    assert(!hw_engine_discover(e, NULL, NULL));
    assert(strstr(hw_engine_message(e), "not verified"));
    assert(!hw_engine_set_speed(e, 2));
    assert(!hw_engine_set_fly(e, 1));
    HWPosition position = {1, 2, 3, 1, e->generation};
    assert(!hw_engine_read_position(e, &position));
    assert(!hw_engine_teleport(e, &position));
    assert(memory.writes == 0);
    hw_engine_destroy(e);

    e = fixture(&memory);
    uintptr_t address = 0;
    assert(!add_address(0, 100, &address));
    assert(!add_address(UINTPTR_MAX - 3, 10, &address));
    assert(!region_access(e, UINTPTR_MAX - 3, 10, true));
    assert(!region_access(e, memory.snapshot.movement + 4090, 12, true));
    assert(!hw_engine_set_speed(e, NAN));
    assert(!hw_engine_set_speed(e, 0.99f));
    assert(!hw_engine_set_speed(e, 10.01f));
    assert(memory.writes == 0);
    hw_engine_destroy(e);
}

static void speed_restoration(void) {
    HWTestMemory memory;
    HWEngine *e = fixture(&memory);
    assert(hw_engine_set_speed(e, 2));
    assert(memory.snapshot.run == 14 && memory.snapshot.flight == 14);
    assert(hw_engine_is_active(e));
    assert(hw_engine_disable(e));
    assert(memory.snapshot.run == 7 && memory.snapshot.flight == 7);
    assert(!hw_engine_is_active(e) && !hw_engine_has_pending_restore(e));
    assert(memory.writes == 4);
    hw_engine_destroy(e);

    e = fixture(&memory);
    memory.fail_write = 2;
    assert(!hw_engine_set_speed(e, 2));
    assert(memory.snapshot.run == 7 && memory.snapshot.flight == 7);
    assert(!hw_engine_has_pending_restore(e));
    hw_engine_destroy(e);

    e = fixture(&memory);
    assert(hw_engine_set_speed(e, 2));
    memory.fail_write = 4;
    assert(!hw_engine_set_speed(e, 3));
    assert(memory.snapshot.run == 7 && memory.snapshot.flight == 7);
    assert(!hw_engine_has_pending_restore(e));
    hw_engine_destroy(e);

    e = fixture(&memory);
    assert(hw_engine_set_speed(e, 2));
    memory.snapshot.run = 9; /* An external owner changed only this field. */
    assert(hw_engine_tick(e));
    assert(memory.snapshot.run == 9 && memory.snapshot.flight == 7);
    assert(!hw_engine_is_active(e));
    hw_engine_destroy(e);

    e = fixture(&memory);
    assert(hw_engine_set_speed(e, 2));
    HWPosition old_position;
    assert(hw_engine_read_position(e, &old_position));
    memory.snapshot.map++;
    assert(hw_engine_tick(e));
    assert(hw_engine_is_ready(e));
    assert(hw_engine_position_generation(e) != old_position.generation);
    assert(!hw_engine_is_teleport_ready(e));
    assert(hw_engine_disable(e));
    assert(memory.snapshot.run == 7 && memory.snapshot.flight == 7);
    assert(!hw_engine_has_pending_restore(e));
    hw_engine_destroy(e);

    e = fixture(&memory);
    assert(hw_engine_set_speed(e, 3));
    hw_engine_cancel(e);
    assert(hw_engine_disable(e)); /* Cancellation must not block cleanup. */
    assert(memory.snapshot.run == 7 && memory.snapshot.flight == 7);
    hw_engine_destroy(e);
}

static HWPosition destination(HWEngine *e) {
    HWPosition p;
    assert(hw_engine_read_position(e, &p));
    p.x = 130; p.y = 240; p.z = 35;
    return p;
}

static void teleport_guards(void) {
    HWTestMemory memory;
    HWEngine *e = fixture(&memory);
    HWPosition p = destination(e), invalid = p;
    invalid.mapID = 0;
    assert(!hw_engine_teleport(e, &invalid));
    invalid = p; invalid.generation--;
    assert(!hw_engine_teleport(e, &invalid));
    invalid = p; invalid.z = NAN;
    assert(!hw_engine_teleport(e, &invalid));
    invalid = p; invalid.x = 17001;
    assert(!hw_engine_teleport(e, &invalid));
    memory.snapshot.flags = fixture_profile.moving_mask;
    assert(!hw_engine_teleport(e, &p));
    memory.snapshot.flags = 0;
    memory.snapshot.transport[1] = 1;
    assert(!hw_engine_teleport(e, &p));
    memory.snapshot.transport[1] = 0;
    memory.snapshot.path_flags = fixture_profile.path_active_mask;
    assert(!hw_engine_teleport(e, &p));
    memory.snapshot.path_flags = 0;
    assert(memory.writes == 0);
    assert(hw_engine_teleport(e, &p));
    assert(memory.writes == 1 && memory.snapshot.xyz[0] == p.x);
    assert(!hw_engine_teleport(e, &p));
    assert(memory.writes == 1); /* Generation token cannot be replayed. */
    hw_engine_destroy(e);

    e = fixture(&memory);
    p = destination(e);
    memory.snapshot.map++;
    assert(!hw_engine_teleport(e, &p));
    assert(hw_engine_is_ready(e) && !hw_engine_is_teleport_ready(e) && memory.writes == 0);
    hw_engine_destroy(e);

    e = fixture(&memory);
    p = destination(e);
    memory.snapshot.guid[0]++;
    assert(!hw_engine_teleport(e, &p));
    assert(memory.writes == 0);
    hw_engine_destroy(e);

    e = fixture(&memory);
    p = destination(e);
    memory.identity++;
    assert(!hw_engine_teleport(e, &p));
    assert(memory.writes == 0);
    hw_engine_destroy(e);

    e = fixture(&memory);
    p = destination(e);
    hw_engine_cancel(e);
    assert(!hw_engine_teleport(e, &p));
    assert(memory.writes == 0);
    hw_engine_destroy(e);

    e = fixture(&memory);
    p = destination(e);
    memory.fail_write = 1;
    assert(!hw_engine_teleport(e, &p));
    assert(!hw_engine_teleport(e, &p));
    assert(memory.writes == 1); /* Even an unconfirmed write is never retried. */
    hw_engine_destroy(e);

    e = fixture(&memory);
    p = destination(e);
    memory.map_after_write = p.mapID + 1;
    assert(!hw_engine_teleport(e, &p));
    assert(memory.writes == 1 && memory.snapshot.map != p.mapID);
    assert(!hw_engine_teleport(e, &p));
    assert(memory.writes == 1); /* Zoning during confirmation is not success. */
    hw_engine_destroy(e);
}

static void flight_and_identity(void) {
    HWTestMemory memory;
    HWEngine *e = fixture(&memory);
    memory.snapshot.flags = 8;
    assert(hw_engine_set_fly(e, 1));
    assert(memory.snapshot.flags == 12);
    memory.snapshot.flags |= fixture_profile.airborne_mask;
    assert(!hw_engine_set_fly(e, 0));
    assert(hw_engine_has_fly_pending_restore(e));
    memory.snapshot.flags &= ~fixture_profile.airborne_mask;
    assert(hw_engine_tick(e));
    assert(memory.snapshot.flags == 8);
    assert(!hw_engine_is_fly_active(e) && !hw_engine_has_fly_pending_restore(e));
    hw_engine_destroy(e);

    e = fixture(&memory);
    assert(hw_engine_set_fly(e, 1));
    unsigned writes = memory.writes;
    memory.snapshot.flags &= ~fixture_profile.can_fly_mask;
    assert(hw_engine_tick(e));
    assert(hw_engine_fly_was_withdrawn(e));
    assert(memory.writes == writes);
    hw_engine_destroy(e);

    e = fixture(&memory);
    memory.fail_read = 1; /* Can-fly write succeeds; its readback does not. */
    assert(!hw_engine_set_fly(e, 1));
    assert(hw_engine_has_fly_pending_restore(e));
    assert(!e->fly_original && memory.snapshot.flags == fixture_profile.can_fly_mask);
    writes = memory.writes;
    assert(!hw_engine_set_fly(e, 1));
    assert(!e->fly_original && memory.writes == writes);
    assert(hw_engine_tick(e));
    assert(memory.snapshot.flags == 0 && !hw_engine_has_fly_pending_restore(e));
    hw_engine_destroy(e);

    e = fixture(&memory);
    assert(hw_engine_set_speed(e, 2));
    memory.snapshot.guid[0]++;
    writes = memory.writes;
    assert(!hw_engine_tick(e));
    assert(hw_engine_has_speed_pending_restore(e));
    assert(!hw_engine_disable(e));
    assert(memory.writes == writes); /* Never restore into a new character. */
    hw_engine_destroy(e);

    e = fixture(&memory);
    assert(hw_engine_set_speed(e, 2));
    memory.alive = false;
    assert(!hw_engine_tick(e));
    assert(!hw_engine_is_attached(e) && !hw_engine_has_pending_restore(e));
    hw_engine_destroy(e);
}

int main(void) {
    profile_and_bounds();
    speed_restoration();
    teleport_guards();
    flight_and_identity();
    puts("Windows backend fixtures passed: unverified-profile gate, identity/map/generation guards, speed rollback/restoration, one-shot teleport and flight cleanup.");
    return 0;
}
