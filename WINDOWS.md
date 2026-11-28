# Experimental Windows port

This branch adds a Windows x64 application written in Swift, with native Windows controls and a C engine. The existing macOS target is retained.

## Current client status

The initial target is Firestorm Midnight **12.0.7.68974**, PE32+ AMD64, executable SHA-256:

`8cbbbe902617cb75ecd51b8dbe05bfdd029a586dfa9cf66aeb5704b55588151e`

**The branch CI artifact is an experimental test build with speedhack and teleport enabled for manual testing. The user reports that the test build works in their manual test; live writes have not been independently validated. Flyhack and wall climb remain disabled.** This is a branch artifact, not a public release.

The player, movement, map and speed-value fields for this exact executable were independently checked at two live positions, including a walk of approximately 36.9 metres. The production engine passed live read-only checks. No macOS offsets are substituted.

The resolver checks the current player GUID, a generation-checked object-manager handle and world scope, then cross-checks the movement object's owner and alias. Each read must retain a consistent player/map identity. Disconnects, logout, character changes and relogin invalidate the previous session; connect or discover again rather than reusing old pointers or coordinate tokens.

Read-only inspection and movement permissions are separate capabilities. The default source build keeps all writes disabled. The explicit `-ExperimentalWrites` option compiles speed and teleport capabilities into the test build without changing the verified status of those operations. Teleport remains limited to the same map, no transport/parent, zero movement flags and a freshly read position.

Prior Firestorm testing reported a disconnect and ban when speedhack was combined with a flying mount. The manual report does not establish behavior across servers or protection from bans. All actions remain user-operated; connecting alone does not enable speed or teleport.

The UI includes English/Russian, explicit process selection, coordinates, session slots and the existing 99-record catalog. It enables each control according to its individual backend capability. A readable character must not enable speed controls when `hw_engine_is_speed_ready` is false.

While connected, the teleport catalog automatically shows destinations on the verified current map only, including map ID 0. The map selector is locked to that map; search and category filters narrow the same list. If the current map is temporarily unknown, the list clears until a verified map is available. Disconnecting restores unrestricted catalog browsing. Reading the map for filtering does not create a teleport position token; use **Read position** to initialize teleporting.

After a successful teleport, the UI reads the position again. A confirmed result in the same character/map session preserves saved slots and allows the next teleport without another manual read. Failed or inconsistent verification clears that state and requires a new read; the UI never retries the teleport automatically. Map, character and session changes still invalidate saved positions.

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
