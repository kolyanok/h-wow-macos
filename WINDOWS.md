# Experimental Windows port

This branch adds a Windows x64 application written in Swift, with native Windows controls and a C engine. The existing macOS target is retained.

## Current client status

The initial target is Firestorm Midnight **12.0.7.68974**, PE32+ AMD64, executable SHA-256:

`8cbbbe902617cb75ecd51b8dbe05bfdd029a586dfa9cf66aeb5704b55588151e`

**The branch CI artifact is an experimental test build with speedhack and teleport enabled for manual testing. The user reports that the test build works in their manual test; live writes have not been independently validated. For Midnight, flyhack and wall climb remain disabled; for Forever, flight is also compiled in by the experimental build (see below).** This is a branch artifact, not a public release.

The player, movement, map and speed-value fields for this exact executable were independently checked at two live positions, including a walk of approximately 36.9 metres. The production engine passed live read-only checks. No macOS offsets are substituted.

The resolver checks the current player GUID, a generation-checked object-manager handle and world scope, then cross-checks the movement object's owner and alias. Each read must retain a consistent player/map identity. Disconnects, logout, character changes and relogin invalidate the previous session; connect or discover again rather than reusing old pointers or coordinate tokens.

Read-only inspection and movement permissions are separate capabilities. The default source build keeps all writes disabled. The explicit `-ExperimentalWrites` option compiles speed and teleport capabilities into the test build without changing the verified status of those operations. Teleport remains limited to the same map, no transport/parent, zero movement flags and a freshly read position.

Prior Firestorm testing reported a disconnect and ban when speedhack was combined with a flying mount. The manual report does not establish behavior across servers or protection from bans. All actions remain user-operated; connecting alone does not enable speed or teleport.

The UI includes English/Russian, explicit process selection, coordinates, session slots and the existing 99-record catalog. It enables each control according to its individual backend capability. A readable character must not enable speed controls when `hw_engine_is_speed_ready` is false.

While connected, the teleport catalog automatically shows destinations on the verified current map only, including map ID 0. The map selector is locked to that map; search and category filters narrow the same list. If the current map is temporarily unknown, the list clears until a verified map is available. Disconnecting restores unrestricted catalog browsing. Reading the map for filtering does not create a teleport position token; use **Read position** to initialize teleporting.

After a successful teleport, the UI reads the position again. A confirmed result in the same character/map session preserves saved slots and allows the next teleport without another manual read. Failed or inconsistent verification clears that state and requires a new read; the UI never retries the teleport automatically. Map, character and session changes still invalidate saved positions.

## Forever 1.60.1.70888 (Windows x64)

A second profile recognizes the Forever client **1.60.1.70888**, PE32+ AMD64, `Wow.exe` SHA-256:

`054a166a86c2ab79f49366d319458a77c0653f0410c6add534385796f1dc32a9`

The executable is the realm's official Win64 product file (install manifest verified by MD5). Its structure offsets (GUID +0x10, movement +0xa8 with the +0xe0 alias, position +0x20, speed row +0x238 with run +0x23c and flight +0x250, flags +0x190, transport +0x10) are taken from the verified ARM64 70888 profile; the Midnight Windows profile shows that these member offsets are shared across platforms. The movement vtable (`image + 0x40961e0`) and the `.data` roots were read from the live Win64 process under CrossOver and confirmed by two probes in one session:

- `.data 0x6c34978` → the world context; the active player GUID is at +0x10 (the client stores it there on login) and the map at +0x20.
- `.data 0x4cce5f8` → a pool of 16-byte `{tag, Object*}` records (`.data 0x4cce600` points inside the same pool and is only an optional scan bound). A fixed window of 64 records is read in one call and the record whose object carries the world's active GUID is the player; records of other players, free slots (a pool pointer in the object word) and garbage are skipped. In every observed session the player is record 0 and the pool holds the other players in view. An earlier version treated the pool as a 16-byte-element vector bounded by `0x4cce600`; that failed whenever the pool size was not a multiple of 16 (an odd number of other players in view), which looked like a lost character. The world pointer, GUID and map are re-read on every snapshot and the confirmation pass proves the same world, GUID, player and movement.

The client's handle pool (`.data 0x4728be0`) resolves unit tokens to GUIDs, not to object pointers, and is not used. Speed, teleport and flight are compiled only by `-ExperimentalWrites`; wall climb remains disabled. Teleport guards use the ARM64 profile's position-input and position-forbidden flag bits (`0x6018ff`); the spline-active bit is not modelled (mask 0), as for Midnight.

**Flight (Forever only, experimental).** The Windows engine now follows the ARM64 70888 flight model: enabling writes only the permission byte at movement `+0x192` (bit 23, read-modify-write of that single byte from the verified snapshot, then readback); the flying bit is bit 24. Enabling is refused while the game already reports flying. Clearing the permission waits while the character is airborne unless the ARM64 profile's landing guards hold: ground bit 31 set, flight-stop input bits (`0x6000c0`: bits 6, 7, 21, 22) clear, the busy word at `+0x378` (`0x200000`) clear and the pitch, pitch-snapshot and cached-speed words (`+0x34`, `+0x1a8`, `+0x234`) without their sign bit; then the flying byte (`+0x193`) and the permission byte are cleared in that order. A permission revoked by the game is reported as withdrawn without any write. The fixture test covers each guard and the byte-level writes; live flight on the Windows client has not been validated yet.

**Status of this profile:** the root and the field reads were confirmed live in one session (player, movement, GUID, map 1, coordinates and the baseline speed row); the engine's fixture test covers the decoy, GUID-type, map-range, vector-bounds, alias, vtable and slot-stability rejections. A relogin/zone-change confirmation and live writes have not been performed yet.

## Validation status of this update

- Windows field layout: confirmed by independent live observations at two positions.
- Production engine / live C API integration: passed under CrossOver against the live target, including attach, discovery, three position/speed samples, disabled write capabilities and clean detach.
- Native Windows CI for the profile and opt-in test build: passed; current-map catalog update pending the new build.
- Manual test: the user reports the test build works. Specific feature coverage, server behavior and live writes have not been independently validated.

## Build

Use Windows with the x64 Swift 6.4.3 toolchain, Visual Studio 2022 C++ build tools, a Windows SDK and Python 3:

```powershell
./source/build-windows.ps1
```

To build the same opt-in test variant as branch CI:

```powershell
./source/build-windows.ps1 -ExperimentalWrites
```

`build-metadata.json` records `experimental_writes` as a Boolean. It is false for the default build and true only with the switch. The test variant runs both default read-only and experimental backend fixture configurations.

The output is `dist/H-WoW-Windows-x64/HWoW.exe` with the required runtime DLLs, catalog and notices. The manifest runs as the invoking user. The application does not request administrator rights, install a driver or modify process protections.

The build runs Windows engine fixtures, localization tests and bilingual catalog checks. GitHub Actions launches the packaged UI in both languages without attaching to a game and checks connected/read-only control states, Unicode text, experimental capability gates, current-map catalog filtering and saved-slot continuity:

```powershell
./dist/H-WoW-Windows-x64/HWoW.exe --smoke-test --language en
./dist/H-WoW-Windows-x64/HWoW.exe --smoke-test --language ru
./dist/H-WoW-Windows-x64/HWoW.exe --smoke-ui-states --language en
./dist/H-WoW-Windows-x64/HWoW.exe --smoke-ui-states --language ru
```

The smoke-test modes never attach to or write to a game, including in an experimental-writes build. `-BuildDiagnostics` additionally creates a separate before/after UTF-16 regression artifact; the switch itself does not enable game writes. This remains a development preview.
