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
#if defined(HW_WINDOWS_EXPERIMENTAL_WRITES) && HW_WINDOWS_EXPERIMENTAL_WRITES
    assert(hw_windows_midnight_68974.speed_verified);
    assert(hw_windows_midnight_68974.teleport_verified);
#else
    assert(!hw_windows_midnight_68974.speed_verified);
    assert(!hw_windows_midnight_68974.teleport_verified);
#endif
    assert(!hw_windows_midnight_68974.flight_verified);
    assert(hw_windows_midnight_68974.moving_mask == UINT32_MAX);
    assert(!hw_windows_midnight_68974.path_active_mask);
    assert(!strcmp(hw_windows_midnight_68974.sha256,
                   "8cbbbe902617cb75ecd51b8dbe05bfdd029a586dfa9cf66aeb5704b55588151e"));
    /* Forever 1.60.1.70888 Win64: structure offsets shared with the ARM64 profile, live .data roots. */
    assert(hw_windows_forever_70888.build == 70888);
    assert(hw_windows_forever_70888.root_kind == HW_WINDOWS_ROOT_FOREVER_70888);
    assert(!strcmp(hw_windows_forever_70888.sha256,
                   "054a166a86c2ab79f49366d319458a77c0653f0410c6add534385796f1dc32a9"));
    assert(hw_windows_forever_70888.read_layout_verified && hw_windows_forever_70888.read_speed_values);
    assert(hw_windows_forever_70888.speed_verified == hw_windows_midnight_68974.speed_verified);
    assert(hw_windows_forever_70888.flight_verified == hw_windows_midnight_68974.speed_verified); /* experimental, like speed */
    assert(hw_windows_forever_70888.teleport_verified == hw_windows_midnight_68974.teleport_verified);
    assert(hw_windows_forever_70888.world_context_rva == 0x6c34978 && hw_windows_forever_70888.map_rva_or_offset == 0x20);
    assert(hw_windows_forever_70888.player_root_rva == 0x4cce5f8 && hw_windows_forever_70888.player_root_end_rva == 0x4cce600);
    assert(hw_windows_forever_70888.element_size == 16 && hw_windows_forever_70888.element_object_offset == 8);
    assert(hw_windows_forever_70888.scan_records == 64);
    assert(hw_windows_forever_70888.guid_offset == 0x10 && hw_windows_forever_70888.movement_offset == 0xa8
           && !hw_windows_forever_70888.movement_is_inline && hw_windows_forever_70888.movement_alias_offset == 0xe0);
    assert(hw_windows_forever_70888.movement_vtable_rva == 0x40961e0);
    assert(hw_windows_forever_70888.position_offset == 0x20 && hw_windows_forever_70888.run_speed_offset == 0x23c
           && hw_windows_forever_70888.flight_speed_offset == 0x250 && hw_windows_forever_70888.flags_offset == 0x190);
    assert(hw_windows_forever_70888.transport_offset == 0x10 && hw_windows_forever_70888.transport_size == 16);
    assert(hw_windows_forever_70888.moving_mask == UINT32_C(0x6018ff) && !hw_windows_forever_70888.path_active_mask);
    /* Flight mirrors the ARM64 70888 profile: permission bit 23, flying bit 24, landing guards. */
    assert(hw_windows_forever_70888.flight_verified == hw_windows_forever_70888.speed_verified);
    assert(hw_windows_forever_70888.can_fly_mask == (UINT32_C(1) << 23) && hw_windows_forever_70888.airborne_mask == (UINT32_C(1) << 24));
    assert(hw_windows_forever_70888.landing_ground_mask == (UINT32_C(1) << 31) && hw_windows_forever_70888.landing_input_mask == UINT32_C(0x6000c0));
    assert(hw_windows_forever_70888.landing_busy_offset == 0x378 && hw_windows_forever_70888.landing_busy_mask == UINT32_C(0x200000));
    assert(hw_windows_forever_70888.landing_pitch_offset == 0x34 && hw_windows_forever_70888.landing_pitch_snapshot_offset == 0x1a8
           && hw_windows_forever_70888.landing_cached_speed_offset == 0x234);
    assert(!hw_windows_midnight_68974.can_fly_mask && !hw_windows_midnight_68974.landing_ground_mask);
    assert(hw_windows_forever_70888.image_size == UINT32_C(0x730d000)
           && hw_windows_forever_70888.preferred_image_base == UINT64_C(0x140000000));
    assert(hw_windows_midnight_68974.image_size != hw_windows_forever_70888.image_size);
    HWTestMemory memory;
    HWEngine *e = fixture(&memory);
    HWWindowsClientProfile unverified = hw_windows_midnight_68974;
    unverified.read_layout_verified = false;
    unverified.speed_verified = unverified.teleport_verified = false;
    e->ready = false;
    e->profile = &unverified;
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

    /* A successfully superseded multiplier is historical, not still owned.
     * Preserve a game change to that old numeric value during ordinary off
     * and during a retained-owner world transition. */
    for (unsigned transition = 0; transition < 2; ++transition) {
        e = fixture(&memory);
        assert(hw_engine_set_speed(e, 2) && hw_engine_set_speed(e, 3));
        memory.snapshot.run = 14;
        if (transition) memory.snapshot.world_context = UINT64_C(0x400000);
        unsigned writes = memory.writes;
        assert(transition ? hw_engine_tick(e) : hw_engine_disable(e));
        assert(memory.snapshot.run == 14 && memory.snapshot.flight == 7);
        assert(memory.writes == writes + 1 && !hw_engine_has_pending_restore(e));
        hw_engine_destroy(e);
    }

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
    assert(hw_engine_tick(e));
    assert(hw_engine_is_ready(e) && !hw_engine_has_pending_restore(e));
    assert(!hw_engine_is_active(e));
    assert(hw_engine_disable(e));
    assert(memory.writes == writes); /* Never restore into a new character. */
    hw_engine_destroy(e);

    e = fixture(&memory);
    assert(hw_engine_set_speed(e, 2));
    memory.alive = false;
    assert(!hw_engine_tick(e));
    assert(!hw_engine_is_attached(e) && !hw_engine_has_pending_restore(e));
    hw_engine_destroy(e);
}

static void churn_recovery_snapshot(HWTestMemory *memory) {
    memory->snapshot.movement ^= UINT64_C(0x100000);
}

static unsigned transition_write_guard_visit;
static bool transition_write_guard_reset;
static void transition_at_write_guard(HWTestMemory *memory) {
    if (++transition_write_guard_visit != 2) return;
    memory->snapshot.world_context = UINT64_C(0x400000);
    if (transition_write_guard_reset) {
        memory->snapshot.run = 9;
        memory->snapshot.flight = 11;
    }
}

static void transition_recovery(void) {
    HWTestMemory memory;
    HWEngine *e;
    HWPosition before, after;
    unsigned writes;

    /* Portal metadata changes can retain the same physical movement owner.
     * Rebind only fresh identity metadata, then restore exact owned values. */
    e = fixture(&memory);
    assert(hw_engine_set_speed(e, 2) && hw_engine_set_fly(e, 1));
    assert(hw_engine_read_position(e, &before));
    memory.snapshot.world_context = UINT64_C(0x400000);
    writes = memory.writes;
    assert(!hw_engine_read_position(e, &after));
    assert(!hw_engine_is_ready(e) && hw_engine_is_active(e) && hw_engine_is_fly_active(e));
    assert(memory.writes == writes);
    assert(hw_engine_tick(e));
    assert(hw_engine_is_ready(e) && !hw_engine_is_active(e) && !hw_engine_is_fly_active(e));
    assert(!hw_engine_has_pending_restore(e));
    assert(memory.snapshot.run == 7 && memory.snapshot.flight == 7 && memory.snapshot.flags == 0);
    assert(memory.writes == writes + 3);
    assert(hw_engine_read_position(e, &after) && after.generation != before.generation);
    assert(hw_engine_discover(e, NULL, NULL));
    hw_engine_destroy(e);

    /* Loading gaps retain ownership without inventing an off request. An
     * explicit user Off during the gap must still be honored on recovery. */
    e = fixture(&memory);
    assert(hw_engine_set_speed(e, 2) && hw_engine_set_fly(e, 1));
    uintptr_t movement = memory.snapshot.movement;
    memory.snapshot.movement = 0;
    writes = memory.writes;
    assert(hw_engine_tick(e));
    uint64_t suspended_generation = e->generation;
    assert(!hw_engine_is_ready(e) && hw_engine_is_active(e) && hw_engine_is_fly_active(e));
    assert(!hw_engine_has_pending_restore(e));
    assert(hw_engine_tick(e) && e->generation == suspended_generation);
    assert(!hw_engine_discover(e, NULL, NULL));
    assert(!hw_engine_disable(e) && !hw_engine_set_fly(e, 0));
    assert(hw_engine_has_speed_pending_restore(e) && hw_engine_has_fly_pending_restore(e));
    assert(memory.writes == writes && e->recovering_scope);
    memory.snapshot.movement = movement;
    assert(hw_engine_tick(e));
    assert(hw_engine_is_ready(e) && !hw_engine_has_pending_restore(e));
    assert(!hw_engine_is_active(e) && !hw_engine_is_fly_active(e));
    assert(memory.snapshot.run == 7 && memory.snapshot.flight == 7 && memory.snapshot.flags == 0);
    hw_engine_destroy(e);

    /* A transient unavailable read followed by the same verified effect
     * scope must not switch active speed/flight off or issue any writes. */
    e = fixture(&memory);
    assert(hw_engine_set_speed(e, 2) && hw_engine_set_fly(e, 1));
    assert(hw_engine_read_position(e, &before));
    movement = memory.snapshot.movement;
    writes = memory.writes;
    memory.snapshot.movement = 0;
    assert(hw_engine_tick(e) && !hw_engine_is_ready(e));
    assert(hw_engine_is_active(e) && hw_engine_is_fly_active(e) && !hw_engine_has_pending_restore(e));
    memory.snapshot.movement = movement;
    assert(hw_engine_tick(e) && hw_engine_is_ready(e));
    assert(hw_engine_is_active(e) && hw_engine_is_fly_active(e) && !hw_engine_has_pending_restore(e));
    assert(memory.snapshot.run == 14 && memory.snapshot.flight == 14
           && memory.snapshot.flags == fixture_profile.can_fly_mask && memory.writes == writes);
    assert(!e->position_read && e->generation != before.generation);
    hw_engine_destroy(e);

    /* Turning only speed off during an unavailable read remains an explicit
     * cleanup request. It must not incidentally turn flight off on resume. */
    e = fixture(&memory);
    assert(hw_engine_set_speed(e, 2) && hw_engine_set_fly(e, 1));
    movement = memory.snapshot.movement;
    memory.snapshot.movement = 0;
    assert(hw_engine_tick(e) && !hw_engine_is_ready(e));
    assert(!hw_engine_disable(e));
    assert(hw_engine_has_speed_pending_restore(e) && !hw_engine_has_fly_pending_restore(e));
    memory.snapshot.movement = movement;
    writes = memory.writes;
    assert(hw_engine_tick(e) && hw_engine_is_ready(e));
    assert(!hw_engine_is_active(e) && !hw_engine_has_pending_restore(e) && hw_engine_is_fly_active(e));
    assert(memory.snapshot.run == 7 && memory.snapshot.flight == 7
           && memory.snapshot.flags == fixture_profile.can_fly_mask && memory.writes == writes + 2);
    hw_engine_destroy(e);

    /* Object-manager/slot storage relocation is not a new player lifetime.
     * Keep active effects only with the same known allocation generation,
     * descriptor, world, map and transport; rebind the verified containers. */
    for (unsigned container = 0; container < 3; ++container) {
        e = fixture(&memory);
        memory.snapshot.object_handle = 55; memory.snapshot.handle_flags = 77;
        memory.snapshot.descriptor = UINT64_C(0x450000);
        memory.snapshot.object_manager = UINT64_C(0x460000);
        memory.snapshot.handle_slot = UINT64_C(0x470000);
        assert(hw_engine_discover(e, NULL, NULL));
        assert(hw_engine_set_speed(e, 2) && hw_engine_set_fly(e, 1));
        writes = memory.writes;
        if (container != 1) memory.snapshot.object_manager += UINT64_C(0x10000);
        if (container != 0) memory.snapshot.handle_slot += UINT64_C(0x10000);
        assert(hw_engine_tick(e) && hw_engine_is_ready(e));
        assert(hw_engine_is_active(e) && hw_engine_is_fly_active(e) && !hw_engine_has_pending_restore(e));
        assert(e->bound.object_manager == memory.snapshot.object_manager
               && e->bound.handle_slot == memory.snapshot.handle_slot && memory.writes == writes);
        hw_engine_destroy(e);
    }

    /* Identical-scope recovery does not cancel a genuine partial-write debt,
     * and normal game revocation still wins without reapplying permission. */
    for (unsigned revoke = 0; revoke < 3; ++revoke) {
        e = fixture(&memory);
        assert(hw_engine_set_speed(e, 2) && hw_engine_set_fly(e, 1));
        if (!revoke) { e->speed_uncertain = true; e->speed_restore = true; memory.snapshot.run = 9; }
        movement = memory.snapshot.movement;
        memory.snapshot.movement = 0;
        assert(hw_engine_tick(e) && !hw_engine_is_ready(e));
        if (revoke == 1) memory.snapshot.flags &= ~fixture_profile.can_fly_mask;
        if (revoke == 2) memory.snapshot.run = 9;
        memory.snapshot.movement = movement;
        writes = memory.writes;
        assert(hw_engine_tick(e) && hw_engine_is_ready(e));
        if (!revoke) {
            assert(hw_engine_has_speed_pending_restore(e) && memory.snapshot.run == 9);
            assert(hw_engine_is_fly_active(e));
        } else if (revoke == 1) {
            assert(!hw_engine_is_fly_active(e) && hw_engine_fly_was_withdrawn(e));
            assert(hw_engine_is_active(e) && memory.writes == writes);
        } else {
            assert(!hw_engine_is_active(e) && !hw_engine_has_pending_restore(e));
            assert(hw_engine_is_fly_active(e) && memory.snapshot.run == 9 && memory.snapshot.flight == 7);
            assert(memory.writes == writes + 1); /* Restore only the remaining owned field. */
        }
        hw_engine_destroy(e);
    }

    /* A different verified current allocation never receives the previous
     * allocation's original speed or flight permission. No stale writes. */
    e = fixture(&memory);
    assert(hw_engine_set_speed(e, 2) && hw_engine_set_fly(e, 1));
    memory.snapshot.player += UINT64_C(0x100000);
    memory.snapshot.movement += UINT64_C(0x200000);
    memory.snapshot.world_context = UINT64_C(0x600000);
    memory.snapshot.map = 0;
    memory.snapshot.run = 9; memory.snapshot.flight = 11; memory.snapshot.flags = 8;
    writes = memory.writes;
    assert(hw_engine_tick(e));
    assert(hw_engine_is_ready(e) && !hw_engine_has_pending_restore(e));
    assert(!hw_engine_is_active(e) && !hw_engine_is_fly_active(e));
    assert(memory.writes == writes && memory.snapshot.run == 9 && memory.snapshot.flight == 11
           && memory.snapshot.flags == 8);
    assert(hw_engine_discover(e, NULL, NULL) && hw_engine_detach(e));
    assert(memory.writes == writes);
    hw_engine_destroy(e);

    /* A known object generation change is a new allocation even if its
     * addresses and character GUID were recycled. Never restore through it. */
    e = fixture(&memory);
    assert(hw_engine_set_speed(e, 2) && hw_engine_set_fly(e, 1));
    memory.snapshot.object_handle = 55;
    memory.snapshot.handle_flags = 77;
    memory.snapshot.run = 9; memory.snapshot.flight = 11; memory.snapshot.flags = 8;
    writes = memory.writes;
    assert(hw_engine_tick(e));
    assert(hw_engine_is_ready(e) && !hw_engine_has_pending_restore(e));
    assert(!hw_engine_is_active(e) && !hw_engine_is_fly_active(e));
    assert(memory.writes == writes && memory.snapshot.run == 9 && memory.snapshot.flight == 11
           && memory.snapshot.flags == 8);
    hw_engine_destroy(e);

    /* Map-only portals and boarding/leaving a ship/zeppelin are transitions
     * even if the player and context addresses stay exactly the same. */
    for (unsigned mode = 0; mode < 3; ++mode) {
        e = fixture(&memory);
        if (mode == 2) memory.snapshot.transport[0] = 99;
        assert(hw_engine_set_speed(e, 2) && hw_engine_set_fly(e, 1));
        if (mode == 2) assert(e->bound.transport[0] == 99);
        assert(hw_engine_read_position(e, &before) || mode == 2);
        if (mode == 0) memory.snapshot.map = 0;
        else memory.snapshot.transport[0] = mode == 1 ? 99 : 0;
        assert(hw_engine_tick(e));
        assert(hw_engine_is_ready(e) && !hw_engine_has_pending_restore(e));
        assert(!hw_engine_is_active(e) && !hw_engine_is_fly_active(e));
        assert(memory.snapshot.run == 7 && memory.snapshot.flight == 7 && memory.snapshot.flags == 0);
        assert(!e->position_read);
        hw_engine_destroy(e);
    }

    /* A client's own speed reset during a transition is not a partial WPM.
     * Keep external values instead of wedging on a false restoration debt. */
    e = fixture(&memory);
    assert(hw_engine_set_speed(e, 2) && hw_engine_set_fly(e, 1));
    memory.snapshot.world_context = UINT64_C(0x400000);
    memory.snapshot.run = 9; memory.snapshot.flight = 11; memory.snapshot.flags = 0;
    writes = memory.writes;
    assert(hw_engine_tick(e));
    assert(!hw_engine_has_pending_restore(e) && !hw_engine_is_active(e) && !hw_engine_is_fly_active(e));
    assert(memory.snapshot.run == 9 && memory.snapshot.flight == 11 && memory.writes == writes);
    hw_engine_destroy(e);

    /* A transition between the multiplier guard and the first field's write
     * is not an uncertain write. Restore a previously owned multiplier, or
     * preserve the client's fresh reset values, without a permanent debt. */
    for (unsigned reset = 0; reset < 2; ++reset) {
        e = fixture(&memory);
        assert(hw_engine_set_speed(e, 2));
        writes = memory.writes;
        transition_write_guard_visit = 0;
        transition_write_guard_reset = reset != 0;
        memory.before_snapshot = transition_at_write_guard;
        assert(!hw_engine_set_speed(e, 3));
        memory.before_snapshot = NULL;
        assert(hw_engine_is_ready(e) && !hw_engine_is_active(e) && !hw_engine_has_pending_restore(e));
        assert(!e->speed_uncertain);
        assert(memory.snapshot.run == (reset ? 9 : 7) && memory.snapshot.flight == (reset ? 11 : 7));
        assert(memory.writes == writes + (reset ? 0 : 2));
        hw_engine_destroy(e);
    }

    /* Churning roots cannot establish a replacement. Keep pending ownership
     * until two independent current snapshots agree. */
    e = fixture(&memory);
    assert(hw_engine_set_speed(e, 2) && hw_engine_set_fly(e, 1));
    memory.snapshot.world_context = UINT64_C(0x400000);
    memory.before_snapshot = churn_recovery_snapshot;
    writes = memory.writes;
    assert(hw_engine_tick(e));
    assert(!hw_engine_is_ready(e) && hw_engine_is_active(e) && hw_engine_is_fly_active(e));
    assert(memory.writes == writes);
    memory.before_snapshot = NULL;
    memory.snapshot.movement += UINT64_C(0x300000);
    assert(hw_engine_tick(e));
    assert(hw_engine_is_ready(e) && !hw_engine_has_pending_restore(e) && memory.writes == writes);
    hw_engine_destroy(e);

    /* A truly uncertain partial write remains protected for a retained owner.
     * Retirement is allowed only once a different current owner is verified. */
    e = fixture(&memory);
    assert(hw_engine_set_speed(e, 2));
    e->speed_uncertain = true; e->speed_restore = true;
    memory.snapshot.world_context = UINT64_C(0x400000);
    memory.snapshot.run = 9;
    assert(hw_engine_tick(e) && hw_engine_has_speed_pending_restore(e));
    assert(memory.snapshot.run == 9);
    memory.snapshot.movement += UINT64_C(0x200000);
    writes = memory.writes;
    assert(hw_engine_detach(e) && !hw_engine_is_attached(e));
    assert(memory.writes == writes);
    hw_engine_destroy(e);

    /* Find and Detach must also resolve a transition before refusing cleanup,
     * even if the regular UI tick has not observed it yet. */
    for (unsigned detach = 0; detach < 2; ++detach) {
        e = fixture(&memory);
        assert(hw_engine_set_speed(e, 2) && hw_engine_set_fly(e, 1));
        memory.snapshot.guid[0]++;
        writes = memory.writes;
        assert(detach ? hw_engine_detach(e) : hw_engine_discover(e, NULL, NULL));
        assert(!hw_engine_has_pending_restore(e) && memory.writes == writes);
        hw_engine_destroy(e);
    }
}

/* Sparse memory fixtures exercise the real resolver, including cache decoding,
 * GUID-table lookup and slot generations. No snapshot bypass or live-process
 * addresses, GUIDs, keys, timestamps or character counters are used here. */
typedef struct {
    HWTestMemory memory;
    HWWindowsClientProfile profile;
    HWEngine *engine;
    unsigned char globals[16], encoded[8], key_pointer[8], pool_global[8];
    unsigned char context[64], manager[128], entries[128], pool[16], slots[64];
    unsigned char descriptor[128], layout[0x500], player[256], movement[0x400], key[32];
    unsigned char context_replacement[64], manager_replacement[128];
    unsigned char rows[96], row_columns[64];
    unsigned char forever_globals[16], records[64 * 16], decoy[0x20];
    uintptr_t mutate_address;
    unsigned mutate_visit, visits;
    unsigned char *mutate_bytes;
    size_t mutate_offset, mutate_size;   /* mutate_size 0 = 8 bytes */
    uint64_t mutate_value;
} HWRawFixture;

#define RAW_BASE UINT64_C(0x180000000)
#define RAW_CONTEXT UINT64_C(0x50000000)
#define RAW_MANAGER UINT64_C(0x50001000)
#define RAW_ENTRIES UINT64_C(0x50002000)
#define RAW_POOL UINT64_C(0x50003000)
#define RAW_SLOTS UINT64_C(0x50004000)
#define RAW_DESCRIPTOR UINT64_C(0x50005000)
#define RAW_LAYOUT UINT64_C(0x50006000)
#define RAW_PLAYER UINT64_C(0x50007000)
#define RAW_MOVEMENT UINT64_C(0x50008000)
#define RAW_KEY UINT64_C(0x50009000)
#define RAW_CONTEXT_2 UINT64_C(0x5000a000)
#define RAW_MANAGER_2 UINT64_C(0x5000b000)
#define RAW_ROWS UINT64_C(0x5000c000)
#define RAW_ROW_COLUMNS UINT64_C(0x5000d000)
#define RAW_HANDLE UINT64_C(0x0212345600000002)
#define RAW_GUID_LOW UINT64_C(0x12345678aabbccdd)
#define RAW_GUID_HIGH UINT64_C(0x08001234fedcba98)
#define RAW_KEY_VALUE UINT64_C(0x0123456789abcdef)
#define RAW_ENCODED_PLAYER UINT64_C(0x56f584e52611b8af)
#define RAW_ENCODED_NULL UINT64_C(0x56f584e525f1b9cf)
#define RAW_ENCODED_OTHER UINT64_C(0x56f584e52611b89d)

static void raw_u64(unsigned char *bytes, size_t offset, uint64_t value) {
    memcpy(bytes + offset, &value, sizeof(value));
}

static void raw_u32(unsigned char *bytes, size_t offset, uint32_t value) {
    memcpy(bytes + offset, &value, sizeof(value));
}

static void raw_float(unsigned char *bytes, size_t offset, float value) {
    memcpy(bytes + offset, &value, sizeof(value));
}

static void raw_region(HWRawFixture *f, uintptr_t address, void *bytes, size_t size) {
    size_t i = f->memory.region_count++;
    assert(i < sizeof(f->memory.regions) / sizeof(f->memory.regions[0]));
    f->memory.regions[i].address = address;
    f->memory.regions[i].size = size;
    f->memory.regions[i].bytes = bytes;
}

static void raw_before_read(HWTestMemory *memory, uintptr_t address, size_t size) {
    (void)size;
    HWRawFixture *f = (HWRawFixture *)memory;
    if (address == f->mutate_address && ++f->visits == f->mutate_visit) {
        if (f->mutate_size == 1) f->mutate_bytes[f->mutate_offset] = (unsigned char)f->mutate_value;
        else raw_u64(f->mutate_bytes, f->mutate_offset, f->mutate_value);
    }
}

static void raw_fixture(HWRawFixture *f, bool encoded_null) {
    memset(f, 0, sizeof(*f));
    f->profile = hw_windows_midnight_68974;
    f->profile.read_layout_verified = true;
    f->profile.speed_verified = f->profile.teleport_verified = f->profile.flight_verified = false;
    f->memory.raw_mode = f->memory.alive = true;
    f->memory.identity = 77;
    raw_u64(f->globals, 0, RAW_CONTEXT);
    raw_u64(f->globals, 8, RAW_MANAGER);
    raw_u64(f->encoded, 0, encoded_null ? RAW_ENCODED_NULL : RAW_ENCODED_PLAYER);
    raw_u64(f->key_pointer, 0, RAW_KEY);
    raw_u64(f->key, 6, RAW_KEY_VALUE);
    raw_u64(f->context, 0x10, RAW_GUID_LOW);
    raw_u64(f->context, 0x18, RAW_GUID_HIGH);
    raw_u32(f->context, 0x20, 571); /* A legitimate map other than the live test's map. */
    raw_u64(f->manager, 0x60, 4);
    raw_u64(f->manager, 0x68, RAW_ENTRIES);
    raw_u64(f->entries, 32, RAW_GUID_LOW);
    raw_u64(f->entries, 40, RAW_GUID_HIGH);
    raw_u64(f->entries, 48, RAW_HANDLE);
    raw_u64(f->pool_global, 0, RAW_POOL);
    raw_u64(f->pool, 8, RAW_SLOTS);
    raw_u32(f->slots, 32, UINT32_C(0x80123456));
    raw_u64(f->slots, 40, RAW_DESCRIPTOR);
    raw_u64(f->descriptor, 8, RAW_LAYOUT);
    raw_u64(f->descriptor, 0x20, RAW_PLAYER);
    raw_u32(f->layout, 0x38, 0x20);
    raw_u64(f->player, 0x10, RAW_GUID_LOW);
    raw_u64(f->player, 0x18, RAW_GUID_HIGH);
    raw_u64(f->player, 0xa8, RAW_MOVEMENT);
    raw_u64(f->player, 0xe0, RAW_MOVEMENT);
    raw_u64(f->movement, 0, RAW_PLAYER + 8);
    raw_float(f->movement, 0x18, 1234.5f);
    raw_float(f->movement, 0x1c, -987.25f);
    raw_float(f->movement, 0x20, 43.75f);
    raw_float(f->movement, 0x240, 7.28f);
    raw_float(f->movement, 0x254, 7.0f);
    memcpy(f->context_replacement, f->context, sizeof(f->context));
    memcpy(f->manager_replacement, f->manager, sizeof(f->manager));
    raw_region(f, RAW_BASE + f->profile.world_context_rva, f->globals, sizeof(f->globals));
    raw_region(f, RAW_BASE + f->profile.encoded_player_rva, f->encoded, sizeof(f->encoded));
    raw_region(f, RAW_BASE + f->profile.key_pointer_rva, f->key_pointer, sizeof(f->key_pointer));
    raw_region(f, RAW_BASE + 0x411ec60 + 2 * 8, f->pool_global, sizeof(f->pool_global));
    raw_region(f, RAW_CONTEXT, f->context, sizeof(f->context));
    raw_region(f, RAW_MANAGER, f->manager, sizeof(f->manager));
    raw_region(f, RAW_ENTRIES, f->entries, sizeof(f->entries));
    raw_region(f, RAW_POOL, f->pool, sizeof(f->pool));
    raw_region(f, RAW_SLOTS, f->slots, sizeof(f->slots));
    raw_region(f, RAW_DESCRIPTOR, f->descriptor, sizeof(f->descriptor));
    raw_region(f, RAW_LAYOUT, f->layout, sizeof(f->layout));
    raw_region(f, RAW_PLAYER, f->player, sizeof(f->player));
    raw_region(f, RAW_MOVEMENT, f->movement, sizeof(f->movement));
    raw_region(f, RAW_KEY, f->key, sizeof(f->key));
    raw_region(f, RAW_CONTEXT_2, f->context_replacement, sizeof(f->context_replacement));
    raw_region(f, RAW_MANAGER_2, f->manager_replacement, sizeof(f->manager_replacement));
    raw_region(f, RAW_ROWS, f->rows, sizeof(f->rows));
    raw_region(f, RAW_ROW_COLUMNS, f->row_columns, sizeof(f->row_columns));
    f->engine = hw_engine_create();
    assert(f->engine);
    hw_engine_set_language(f->engine, 1);
    f->engine->test = &f->memory;
    f->engine->test_identity = f->memory.identity;
    f->engine->profile = &f->profile;
    f->engine->image_base = RAW_BASE;
    f->engine->process = (HANDLE)(uintptr_t)1;
    f->engine->pid = 321;
    f->engine->attached = true;
}

static void raw_must_reject(HWRawFixture *f) {
    HWSnapshot s;
    assert(!snapshot(f->engine, &s));
    assert(f->memory.writes == 0);
    hw_engine_destroy(f->engine);
}

#define RAW_RECORDS UINT64_C(0x5000e000)
#define RAW_DECOY UINT64_C(0x5000f000)

/* Forever 70888: .data world slot, .data vector {begin,end} of 16-byte {tag, Object*} records, a decoy
 * record first and the player second; the world's active GUID selects the player's record. */
static void forever_fixture(HWRawFixture *f) {
    memset(f, 0, sizeof(*f));
    f->profile = hw_windows_forever_70888;
    f->profile.read_layout_verified = true;
    f->profile.speed_verified = f->profile.teleport_verified = f->profile.flight_verified = false;
    f->memory.raw_mode = f->memory.alive = true;
    f->memory.identity = 78;
    raw_u64(f->globals, 0, RAW_CONTEXT);                      /* .data world slot -> World object */
    raw_u64(f->forever_globals, 0, RAW_RECORDS);              /* pool pointer */
    raw_u64(f->forever_globals, 8, RAW_RECORDS + 32);         /* allocation cursor inside the pool (optional bound) */
    raw_u64(f->context, 0x10, RAW_GUID_LOW);
    raw_u64(f->context, 0x18, RAW_GUID_HIGH);
    raw_u32(f->context, 0x20, 1);
    raw_u64(f->records, 0, UINT64_C(0x11));
    raw_u64(f->records, 8, RAW_DECOY);                        /* decoy object, different GUID */
    raw_u64(f->records, 16, UINT64_C(0x22));
    raw_u64(f->records, 24, RAW_PLAYER);                      /* the player */
    raw_u64(f->records, 48, RAW_DECOY);                      /* a later record: foreign object */
    raw_u64(f->records, 64, RAW_RECORDS + 0x80);              /* a free slot: pool pointer in the object word */
    raw_u64(f->decoy, 0x10, RAW_GUID_LOW ^ UINT64_C(0x55));
    raw_u64(f->decoy, 0x18, RAW_GUID_HIGH);
    raw_u64(f->player, 0x10, RAW_GUID_LOW);
    raw_u64(f->player, 0x18, RAW_GUID_HIGH);
    raw_u64(f->player, 0xa8, RAW_MOVEMENT);
    raw_u64(f->player, 0xe0, RAW_MOVEMENT);
    raw_u64(f->movement, 0, RAW_BASE + f->profile.movement_vtable_rva);
    raw_float(f->movement, 0x20, 16204.125f);
    raw_float(f->movement, 0x24, 16252.5f);
    raw_float(f->movement, 0x28, 19.875f);
    raw_float(f->movement, 0x23c, 7.0f);
    raw_float(f->movement, 0x250, 7.0f);
    raw_u32(f->movement, 0x190, UINT32_C(0x80000000));
    raw_region(f, RAW_BASE + f->profile.world_context_rva, f->globals, 8);
    raw_region(f, RAW_BASE + f->profile.player_root_rva, f->forever_globals, sizeof(f->forever_globals));
    raw_region(f, RAW_CONTEXT, f->context, sizeof(f->context));
    raw_region(f, RAW_RECORDS, f->records, sizeof(f->records));
    raw_region(f, RAW_DECOY, f->decoy, sizeof(f->decoy));
    raw_region(f, RAW_PLAYER, f->player, sizeof(f->player));
    raw_region(f, RAW_MOVEMENT, f->movement, sizeof(f->movement));
    f->engine = hw_engine_create();
    assert(f->engine);
    hw_engine_set_language(f->engine, 1);
    f->engine->test = &f->memory;
    f->engine->test_identity = f->memory.identity;
    f->engine->profile = &f->profile;
    f->engine->image_base = RAW_BASE;
    f->engine->process = (HANDLE)(uintptr_t)1;
    f->engine->pid = 322;
    f->engine->attached = true;
}

static void forever_resolver_core(void) {
    HWRawFixture f;
    forever_fixture(&f);
    assert(hw_engine_discover(f.engine, NULL, NULL));
    assert(hw_engine_is_ready(f.engine));
    HWPosition p;
    assert(hw_engine_read_position(f.engine, &p));
    assert(p.x == 16204.125f && p.y == 16252.5f && p.z == 19.875f && p.mapID == 1);
    assert(f.engine->bound.player == RAW_PLAYER && f.engine->bound.guid[0] == RAW_GUID_LOW
           && f.engine->bound.guid[1] == RAW_GUID_HIGH && f.engine->bound.movement == RAW_MOVEMENT);
    assert(fabsf(hw_engine_current_speed(f.engine) - 7.0f) < 0.0001f);
    assert(!hw_engine_is_speed_ready(f.engine) && !hw_engine_is_fly_ready(f.engine) && !hw_engine_is_teleport_ready(f.engine));
    assert(!hw_engine_set_speed(f.engine, 2) && !hw_engine_set_fly(f.engine, 1) && !hw_engine_teleport(f.engine, &p));
    assert(f.memory.writes == 0);
    assert(hw_engine_detach(f.engine));
    hw_engine_destroy(f.engine);

    forever_fixture(&f);
    raw_u64(f.records, 8, RAW_DECOY);
    raw_u64(f.records, 24, RAW_DECOY);
    raw_u64(f.records, 48, RAW_DECOY);
    raw_must_reject(&f); /* No record carries the active GUID: decoys are never accepted. */
    forever_fixture(&f);
    raw_u32(f.context, 0x20, 100001);
    raw_must_reject(&f); /* Map outside the client's range. */
    forever_fixture(&f);
    raw_u64(f.context, 0x18, RAW_GUID_HIGH ^ (UINT64_C(5) << 58));
    raw_must_reject(&f); /* Not a player-type GUID. */
    forever_fixture(&f);
    raw_u64(f.forever_globals, 8, RAW_RECORDS + 12);
    assert(hw_engine_discover(f.engine, NULL, NULL) && hw_engine_is_ready(f.engine));  /* An unaligned cursor is ignored. */
    hw_engine_destroy(f.engine);
    forever_fixture(&f);
    f.memory.regions[3].size = 16;                            /* only the first record of the pool is readable */
    raw_must_reject(&f); /* The pool window must be readable as a whole. */
    forever_fixture(&f);
    raw_u64(f.player, 0xe0, RAW_MOVEMENT + 8);
    raw_must_reject(&f); /* Movement alias mismatch. */
    forever_fixture(&f);
    raw_u64(f.movement, 0, RAW_BASE + f.profile.movement_vtable_rva + 8);
    raw_must_reject(&f); /* Movement vtable mismatch. */
    forever_fixture(&f);
    f.mutate_address = RAW_BASE + f.profile.world_context_rva;
    f.mutate_visit = 2; /* The confirmation pass re-reads the world slot and must see the same value. */
    f.mutate_bytes = f.globals;
    f.mutate_offset = 0;
    f.mutate_value = RAW_CONTEXT + 0x100;
    f.memory.before_read = raw_before_read;
    raw_must_reject(&f);
}

/* Forever flight on the raw fixture: byte writes at flags +2 (bit 23) and +3 (bit 24), landing guards. */
static uint32_t movement_u32(const HWRawFixture *f, size_t offset) { uint32_t v; memcpy(&v, f->movement + offset, 4); return v; }
static void forever_flight_core(void) {
    HWRawFixture f;
    forever_fixture(&f);
    f.profile.flight_verified = true;
    f.engine->profile = &f.profile;
    assert(hw_engine_discover(f.engine, NULL, NULL));
    assert(hw_engine_is_fly_ready(f.engine) && !hw_engine_is_fly_active(f.engine) && !hw_engine_is_fly_airborne(f.engine));
    raw_u32(f.movement, 0x190, UINT32_C(0x80000000));            /* grounded, no permission, not flying */
    assert(hw_engine_set_fly(f.engine, 1));
    assert(hw_engine_is_fly_active(f.engine));
    assert(movement_u32(&f, 0x190) == UINT32_C(0x80800000));       /* only byte +2 bit 7 changed */
    assert(f.movement[0x190] == 0 && f.movement[0x191] == 0 && f.movement[0x193] == 0x80); /* ground bit lives in byte 3 */
    unsigned writes = f.memory.writes;

    /* Airborne with input held: clearing must wait and write nothing. */
    raw_u32(f.movement, 0x190, UINT32_C(0x81800000) | UINT32_C(0x6000c0));
    assert(!hw_engine_set_fly(f.engine, 0));
    assert(hw_engine_has_fly_pending_restore(f.engine) && f.memory.writes == writes);
    assert(hw_engine_is_fly_airborne(f.engine));

    /* Airborne, idle, but the ground bit is clear: still wait. */
    raw_u32(f.movement, 0x190, UINT32_C(0x01800000));
    assert(!hw_engine_set_fly(f.engine, 0) && f.memory.writes == writes);

    /* Grounded and idle, but the busy word is set: wait. */
    raw_u32(f.movement, 0x190, UINT32_C(0x81800000));
    raw_u32(f.movement, 0x378, UINT32_C(0x200000));
    assert(!hw_engine_set_fly(f.engine, 0) && f.memory.writes == writes);

    /* Grounded idle, busy clear: the flying byte and then the permission byte are cleared. */
    raw_u32(f.movement, 0x378, 0);
    assert(hw_engine_tick(f.engine));
    assert(!hw_engine_is_fly_active(f.engine) && !hw_engine_has_fly_pending_restore(f.engine));
    assert(movement_u32(&f, 0x190) == UINT32_C(0x80000000));
    assert(f.memory.writes == writes + 2);
    hw_engine_destroy(f.engine);

    /* Enable is refused while the game reports flying; nothing is written. */
    forever_fixture(&f);
    f.profile.flight_verified = true;
    raw_u32(f.movement, 0x190, UINT32_C(0x81000000));
    assert(hw_engine_discover(f.engine, NULL, NULL));
    writes = f.memory.writes;
    assert(!hw_engine_set_fly(f.engine, 1) && f.memory.writes == writes && !hw_engine_is_fly_active(f.engine));
    hw_engine_destroy(f.engine);

    /* The game revoking the permission is reported as withdrawn without any write. */
    forever_fixture(&f);
    f.profile.flight_verified = true;
    raw_u32(f.movement, 0x190, UINT32_C(0x80000000));
    assert(hw_engine_discover(f.engine, NULL, NULL));
    assert(hw_engine_set_fly(f.engine, 1));
    writes = f.memory.writes;
    raw_u32(f.movement, 0x190, UINT32_C(0x80000000));
    assert(hw_engine_tick(f.engine));
    assert(hw_engine_fly_was_withdrawn(f.engine) && !hw_engine_is_fly_active(f.engine) && f.memory.writes == writes);
    hw_engine_destroy(f.engine);

    /* The game clears the permission byte between the write and its readback: the engine keeps a
     * restoration obligation and the next grounded tick confirms the original state without writing. */
    forever_fixture(&f);
    f.profile.flight_verified = true;
    raw_u32(f.movement, 0x190, UINT32_C(0x80000000));
    assert(hw_engine_discover(f.engine, NULL, NULL));
    f.mutate_address = RAW_MOVEMENT + 0x192;                      /* only the 1-byte readback touches this address */
    f.mutate_visit = 1;
    f.mutate_bytes = f.movement;
    f.mutate_offset = 0x192;
    f.mutate_size = 1;                                             /* only the permission byte */
    f.mutate_value = 0;
    f.memory.before_read = raw_before_read;
    writes = f.memory.writes;
    assert(!hw_engine_set_fly(f.engine, 1));
    assert(f.memory.writes == writes + 1 && hw_engine_has_fly_pending_restore(f.engine) && !hw_engine_is_fly_active(f.engine));
    assert(movement_u32(&f, 0x190) == UINT32_C(0x80000000));
    f.memory.before_read = NULL;
    assert(hw_engine_tick(f.engine));
    assert(!hw_engine_has_fly_pending_restore(f.engine) && f.memory.writes == writes + 1);
    hw_engine_destroy(f.engine);
}

static void raw_row_layout(HWRawFixture *f) {
    raw_u32(f->layout, 0x38, UINT32_C(0x80000003)); /* Negative offset; column 3. */
    raw_u64(f->layout, 0x450, RAW_ROWS);
    raw_u32(f->descriptor, 0x10, 1);
    raw_u64(f->rows, 48 + 0x18, RAW_ROW_COLUMNS);
    raw_u64(f->row_columns, 3 * 16, RAW_PLAYER);
}

static void midnight_resolver_core(void) {
    /* Golden tuples generated independently by inverting the documented cache
     * transform, rather than calculating expected results with the decoder. */
    assert(midnight_decode_player(RAW_ENCODED_PLAYER, RAW_KEY_VALUE) == RAW_PLAYER);
    assert(midnight_decode_player(RAW_ENCODED_NULL, RAW_KEY_VALUE) == 0);
    HWRawFixture f;
    for (unsigned null_cache = 0; null_cache < 2; ++null_cache) {
        raw_fixture(&f, null_cache != 0);
        assert(hw_engine_discover(f.engine, NULL, NULL));
        assert(hw_engine_is_ready(f.engine));
        HWPosition p;
        assert(hw_engine_read_position(f.engine, &p));
        assert(p.x == 1234.5f && p.y == -987.25f && p.z == 43.75f && p.mapID == 571);
        assert(f.engine->bound.player == RAW_PLAYER && f.engine->bound.guid[0] == RAW_GUID_LOW
               && f.engine->bound.guid[1] == RAW_GUID_HIGH);
        assert(fabsf(hw_engine_current_speed(f.engine) - 7.28f) < 0.0001f);
        assert(!hw_engine_is_speed_ready(f.engine));
        assert(!hw_engine_is_fly_ready(f.engine) && !hw_engine_is_teleport_ready(f.engine));
        assert(!hw_engine_set_speed(f.engine, 2));
        assert(!hw_engine_set_fly(f.engine, 1));
        assert(!hw_engine_teleport(f.engine, &p));
        assert(f.memory.writes == 0);
        assert(hw_engine_detach(f.engine));
        hw_engine_destroy(f.engine);
    }

    raw_fixture(&f, false);
    raw_u64(f.encoded, 0, RAW_ENCODED_OTHER);
    raw_must_reject(&f); /* Valid cache pointer and manager disagree. */
    raw_fixture(&f, true);
    raw_u32(f.slots, 32, UINT32_C(0x80123457));
    raw_must_reject(&f); /* Same slot, wrong generation. */
    raw_fixture(&f, true);
    raw_u64(f.player, 0x18, RAW_GUID_HIGH ^ UINT64_C(0x100));
    raw_must_reject(&f); /* Same low GUID qword is insufficient. */
    raw_fixture(&f, true);
    raw_u64(f.globals, 0, 0);
    raw_must_reject(&f); /* Retained readable context is never a fallback. */
    raw_fixture(&f, true);
    raw_u64(f.globals, 8, 0);
    raw_must_reject(&f);

    /* Replace roots during validation; even an equivalent readable allocation
     * must not be accepted as the snapshot that was just read. */
    for (unsigned manager = 0; manager < 2; ++manager) {
        raw_fixture(&f, true);
        f.memory.before_read = raw_before_read;
        f.mutate_address = RAW_BASE + (manager ? f.profile.object_manager_rva : f.profile.world_context_rva);
        f.mutate_visit = 2;
        f.mutate_bytes = f.globals;
        f.mutate_offset = manager ? 8 : 0;
        f.mutate_value = manager ? RAW_MANAGER_2 : RAW_CONTEXT_2;
        raw_must_reject(&f);
    }

    /* A later replacement invalidates an already issued coordinate token. */
    raw_fixture(&f, true);
    assert(hw_engine_discover(f.engine, NULL, NULL));
    HWPosition position;
    assert(hw_engine_read_position(f.engine, &position));
    uint64_t generation = position.generation;
    raw_u64(f.globals, 0, RAW_CONTEXT_2);
    (void)hw_engine_tick(f.engine);
    assert(hw_engine_position_generation(f.engine) != generation);
    assert(!hw_engine_is_teleport_ready(f.engine) && f.memory.writes == 0);
    hw_engine_destroy(f.engine);
}

static void midnight_resolver_edges(void) {
    HWRawFixture f;
    raw_fixture(&f, true);
    raw_row_layout(&f);
    assert(hw_engine_discover(f.engine, NULL, NULL));
    HWPosition position;
    assert(hw_engine_read_position(f.engine, &position));
    assert(position.mapID == 571 && f.memory.writes == 0);
    hw_engine_destroy(f.engine);

    const uint64_t bad_capacity[] = {0, 3, UINT64_C(2097152)};
    for (size_t i = 0; i < sizeof(bad_capacity) / sizeof(bad_capacity[0]); ++i) {
        raw_fixture(&f, true);
        raw_u64(f.manager, 0x60, bad_capacity[i]);
        raw_must_reject(&f);
    }
    const uint64_t bad_handle[] = {0, UINT64_MAX};
    for (size_t i = 0; i < sizeof(bad_handle) / sizeof(bad_handle[0]); ++i) {
        raw_fixture(&f, true);
        raw_u64(f.entries, 48, bad_handle[i]);
        raw_must_reject(&f);
    }
    raw_fixture(&f, true);
    raw_u32(f.slots, 32, UINT32_C(0x00123456)); /* Generation alone is insufficient. */
    raw_must_reject(&f);
    raw_fixture(&f, true);
    raw_u32(f.layout, 0x38, UINT32_MAX); /* Offset -1 is the invalid sentinel. */
    raw_must_reject(&f);
    raw_fixture(&f, true);
    raw_row_layout(&f);
    raw_u32(f.descriptor, 0x10, 1048577);
    raw_must_reject(&f);
    raw_fixture(&f, true);
    raw_u64(f.pool, 8, UINT64_C(0x00007ffffffffff0));
    raw_must_reject(&f); /* Slot arithmetic must not cross the canonical boundary. */
    raw_fixture(&f, true);
    raw_u64(f.key_pointer, 0, 0);
    raw_must_reject(&f);
    raw_fixture(&f, true);
    for (size_t i = 0; i < f.memory.region_count; ++i)
        if (f.memory.regions[i].address == RAW_KEY) f.memory.regions[i].size = 6;
    raw_must_reject(&f); /* The key must be readable now, not retained from a prior snapshot. */
    raw_fixture(&f, true);
    raw_u64(f.movement, 0, RAW_PLAYER + 16);
    raw_must_reject(&f); /* Expected GUID alone does not prove movement ownership. */
    raw_fixture(&f, true);
    raw_u64(f.player, 0xe0, RAW_MOVEMENT + 8);
    raw_must_reject(&f);

    /* The same allocation remaining readable cannot excuse a key, GUID or
     * handle mutation between its first read and its validation read. */
    raw_fixture(&f, true);
    f.memory.before_read = raw_before_read;
    f.mutate_address = RAW_KEY + 6;
    f.mutate_visit = 2; f.mutate_bytes = f.key; f.mutate_offset = 6;
    f.mutate_value = RAW_KEY_VALUE ^ 1;
    raw_must_reject(&f);
    raw_fixture(&f, false);
    f.memory.before_read = raw_before_read;
    f.mutate_address = RAW_BASE + f.profile.encoded_player_rva;
    f.mutate_visit = 2; f.mutate_bytes = f.encoded; f.mutate_offset = 0;
    f.mutate_value = RAW_ENCODED_NULL;
    raw_must_reject(&f); /* A changed cache epoch cannot be mixed with the first key/read. */
    raw_fixture(&f, true);
    f.memory.before_read = raw_before_read;
    f.mutate_address = RAW_CONTEXT + 0x10;
    f.mutate_visit = 2; f.mutate_bytes = f.context; f.mutate_offset = 0x18;
    f.mutate_value = RAW_GUID_HIGH ^ UINT64_C(0x100);
    raw_must_reject(&f);
    raw_fixture(&f, true);
    f.memory.before_read = raw_before_read;
    f.mutate_address = RAW_SLOTS + 32;
    f.mutate_visit = 2; f.mutate_bytes = f.slots; f.mutate_offset = 32;
    f.mutate_value = UINT64_C(0x80123457);
    raw_must_reject(&f);
}

static void raw_no_route_read(HWTestMemory *memory, uintptr_t address, size_t size) {
    (void)memory;
    /* The owner pointer requires an 8-byte read here. No unverified 4-byte
     * route field may be read at the unset path_flags_offset (zero). */
    assert(address != RAW_MOVEMENT || size != sizeof(uint32_t));
}

static void shipping_capability_variant(void) {
    HWRawFixture f;
    raw_fixture(&f, false);
    f.profile = hw_windows_midnight_68974;
    f.memory.before_read = raw_no_route_read;
    assert(hw_engine_discover(f.engine, NULL, NULL));
    assert(hw_engine_is_ready(f.engine));
    assert(!hw_engine_is_fly_ready(f.engine) && !hw_engine_is_climb_ready(f.engine));
    HWPosition p;
    assert(hw_engine_read_position(f.engine, &p));
#if defined(HW_WINDOWS_EXPERIMENTAL_WRITES) && HW_WINDOWS_EXPERIMENTAL_WRITES
    assert(hw_engine_is_speed_ready(f.engine) && hw_engine_is_teleport_ready(f.engine));
    assert(hw_engine_set_speed(f.engine, 1.01f));
    assert(f.memory.writes == 2);
    assert(hw_engine_disable(f.engine));
    assert(f.memory.writes == 4);
    assert(fabsf(hw_engine_current_speed(f.engine) - 7.28f) < 0.0001f);
    assert(hw_engine_read_position(f.engine, &p));
    p.x += 1.0f;
    raw_u32(f.movement, 0x190, 1);
    assert(!hw_engine_teleport(f.engine, &p) && f.memory.writes == 4);
    raw_u32(f.movement, 0x190, 0);
    raw_u64(f.movement, 8, 1);
    assert(!hw_engine_teleport(f.engine, &p) && f.memory.writes == 4);
    raw_u64(f.movement, 8, 0);
    /* No route offset is configured. A successful real resolver snapshot and
     * mocked XYZ write prove that no guessed path field is dereferenced. */
    assert(hw_engine_teleport(f.engine, &p) && f.memory.writes == 5);
    assert(!hw_engine_teleport(f.engine, &p) && f.memory.writes == 5);
#else
    assert(!hw_engine_is_speed_ready(f.engine) && !hw_engine_is_teleport_ready(f.engine));
    assert(!hw_engine_set_speed(f.engine, 1.01f));
    assert(!hw_engine_teleport(f.engine, &p));
    assert(f.memory.writes == 0);
#endif
    assert(!hw_engine_set_fly(f.engine, 1));
    assert(!hw_engine_set_climb(f.engine, 1));
    assert(hw_engine_detach(f.engine));
    hw_engine_destroy(f.engine);
}

static void current_map_observation(void) {
    HWRawFixture f;
    raw_fixture(&f, true);
    HWEngine *e = f.engine;
    uint64_t generation = e->generation;
    HWSnapshot original_bound = e->bound;
    char original_message[sizeof(e->message)];
    memcpy(original_message, e->message, sizeof(original_message));
    uint32_t map = UINT32_MAX;
    assert(!e->ready && !e->position_read);
    raw_u32(f.context, 0x20, 0);
    assert(hw_windows_current_map(e, &map) && map == 0);
    raw_u32(f.context, 0x20, 1);
    assert(hw_windows_current_map(e, &map) && map == 1);
    assert(!e->ready && !e->position_read && e->generation == generation);
    assert(!memcmp(&e->bound, &original_bound, sizeof(original_bound)));
    assert(!strcmp(e->message, original_message));

    assert(hw_engine_discover(e, NULL, NULL));
    HWPosition position;
    assert(hw_engine_read_position(e, &position));
    generation = position.generation;
    raw_u32(f.context, 0x20, 0);
    assert(hw_windows_current_map(e, &map) && map == 0);
    assert(e->position_read && e->generation == generation && e->bound.map == 1);

    raw_u64(f.globals, 0, 0); /* World unavailable, retained context is not used. */
    map = UINT32_MAX;
    assert(!hw_windows_current_map(e, &map) && map == UINT32_MAX);
    assert(e->position_read && e->generation == generation);
    assert(!hw_windows_current_map(e, NULL));
    assert(!hw_windows_current_map(NULL, &map));
    raw_u64(f.globals, 0, RAW_CONTEXT);
    e->ready = false; /* Scope changed: map filtering still works before Find. */
    assert(hw_windows_current_map(e, &map) && map == 0 && !e->ready);
    e->attached = false;
    assert(!hw_windows_current_map(e, &map));
    e->attached = true;
    f.profile.read_layout_verified = false;
    assert(!hw_windows_current_map(e, &map));
    assert(f.memory.writes == 0);
    hw_engine_destroy(e);
}

static void teleport_refresh_scope(void) {
    /* A TP consumes an operation token. A fresh same-map read can authorize the
     * next explicit action while coordinates saved by the UI remain unchanged. */
    HWRawFixture f;
    raw_fixture(&f, true);
    f.profile.teleport_verified = true;
    assert(hw_engine_discover(f.engine, NULL, NULL));
    HWPosition target, refreshed;
    assert(hw_engine_read_position(f.engine, &target));
    HWPosition consumed = target;
    target.x += 1.0f;
    assert(hw_engine_teleport(f.engine, &target));
    assert(!f.engine->position_read && f.engine->generation != consumed.generation);
    assert(!hw_engine_teleport(f.engine, &consumed) && f.memory.writes == 1);
    assert(hw_engine_read_position(f.engine, &refreshed));
    uint64_t successor = consumed.generation + UINT64_C(1);
    if (!successor) successor = 1;
    assert(refreshed.mapID == target.mapID && refreshed.generation == f.engine->generation);
    assert(refreshed.generation == successor && refreshed.x == target.x);
    assert(f.engine->position_read && f.memory.writes == 1);
    hw_engine_destroy(f.engine);

    /* Same player/GUID/map is insufficient after a world-context replacement. */
    raw_fixture(&f, true);
    f.profile.teleport_verified = true;
    assert(hw_engine_discover(f.engine, NULL, NULL));
    assert(hw_engine_read_position(f.engine, &target));
    target.x += 1.0f;
    assert(hw_engine_teleport(f.engine, &target));
    raw_u64(f.globals, 0, RAW_CONTEXT_2);
    assert(!hw_engine_read_position(f.engine, &refreshed));
    assert(!hw_engine_is_ready(f.engine) && !f.engine->position_read && f.memory.writes == 1);
    hw_engine_destroy(f.engine);

    /* A read can succeed on a new map. UI preservation must also require the
     * newly read map to equal the explicit teleport target's original map. */
    raw_fixture(&f, true);
    f.profile.teleport_verified = true;
    assert(hw_engine_discover(f.engine, NULL, NULL));
    assert(hw_engine_read_position(f.engine, &target));
    target.x += 1.0f;
    assert(hw_engine_teleport(f.engine, &target));
    raw_u32(f.context, 0x20, 1);
    assert(hw_engine_read_position(f.engine, &refreshed));
    assert(refreshed.mapID != target.mapID && refreshed.generation != target.generation);
    assert(f.memory.writes == 1);
    hw_engine_destroy(f.engine);

    raw_fixture(&f, true);
    f.profile.teleport_verified = true;
    assert(hw_engine_discover(f.engine, NULL, NULL));
    assert(hw_engine_read_position(f.engine, &target));
    f.memory.fail_write = 1;
    assert(!hw_engine_teleport(f.engine, &target));
    assert(!f.engine->position_read && f.engine->generation != target.generation);
    assert(!hw_engine_teleport(f.engine, &target) && f.memory.writes == 1);
    hw_engine_destroy(f.engine);
}

int main(void) {
    profile_and_bounds();
    speed_restoration();
    teleport_guards();
    flight_and_identity();
    transition_recovery();
    midnight_resolver_core();
    midnight_resolver_edges();
    forever_resolver_core();
    forever_flight_core();
    shipping_capability_variant();
    current_map_observation();
    teleport_refresh_scope();
    puts("Windows backend fixtures passed: unverified-profile gate, identity/map/generation guards, speed rollback/restoration, one-shot teleport and flight cleanup.");
    return 0;
}
