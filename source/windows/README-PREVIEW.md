# H-WoW for Windows — development preview

This preview contains a Swift interface with native Windows controls and a C engine. You can browse the English/Russian interface and the existing 99-record teleport catalog.

**TEST BUILD: the branch CI package enables experimental speedhack and teleport for manual testing. The user reports that the test build works in their manual test; live writes have not been independently validated. Flyhack and wall climb remain disabled.** This package is a branch artifact, not a public release.

Character coordinates, map ID and observed run/flight speed values have passed a live read-only production-engine check under CrossOver. Those results validate reads only. The manual report does not establish behavior across features or servers, or protection from disconnects or bans. Native CI passed for the preceding test build; the current-map catalog update is pending a new build.

Prior Firestorm testing reported a disconnect and ban when speedhack was combined with a flying mount. The Windows manual test does not establish server-safe behavior.

## Target client and current status

The initial target is **Firestorm Midnight 12.0.7.68974, Windows x64**. The recognized executable has SHA-256:

```text
8cbbbe902617cb75ecd51b8dbe05bfdd029a586dfa9cf66aeb5704b55588151e
```

A second profile recognizes the Forever client **1.60.1.70888** (`Wow.exe` SHA-256 `054a166a86c2ab79f49366d319458a77c0653f0410c6add534385796f1dc32a9`). Its resolver takes the active player GUID and map from the world context (`.data 0x6c34978`) and finds the player among the records of a `.data`-rooted vector (`.data 0x4cce5f8`/`0x4cce600`, 16-byte `{tag, Object*}` records) by that GUID, re-reading every slot on each snapshot. Member offsets come from the verified ARM64 70888 profile. For Forever, flight is compiled in by the experimental build: the permission byte (bit 23) and the flying bit (bit 24) with the ARM64 profile's landing guards, written byte by byte. See `WINDOWS.md` for the live-verification status.

Other executable hashes are rejected. No macOS memory offsets are substituted for Windows globals.

| Component | Status |
| --- | --- |
| Native Windows interface, English/Russian | Previous test build passed CI; current-map update pending |
| Catalog browsing, search and filters | 99 validated bilingual records; connected catalog automatically uses the current map |
| Exact target executable recognition | Implemented |
| Character coordinates and map | Read-only layout confirmed at two live positions; production live reads passed under CrossOver |
| Observed run/flight speed values | Production live reads passed under CrossOver |
| Speedhack and teleport | Enabled only by the experimental-writes build; manual user report, no independent live-write validation |
| Flyhack | Disabled |
| Wall climb | Unavailable |
| Swift interface under CrossOver | Uses Win32 language preferences to avoid Wine's CFPreferences startup failure; verify the packaged build in the intended bottle |

The read-only resolver validates the player GUID, object-manager generation and world scope, plus the movement owner's pointer and alias. A changed session or inconsistent snapshot must fail the read instead of using cached pointers. The live layout check included an approximately 36.9-metre walk between two independently checked positions.

The production C API passed attach, discovery, three position/speed samples and clean detach against the live target under CrossOver. Speed, flight and teleport readiness remained false throughout that read-only check. **No live game memory writes have been independently validated.**

## Run a packaged preview

1. Extract the entire package to one folder on Windows.
2. Open **HWoW.exe**. Keep its bundled DLLs, `resources` folder and notices beside it; copying the EXE alone is insufficient.
3. Choose **English** or **Русский** while disconnected and idle. The choice is saved.
4. Start the exact supported client, enter the world, select its process and connect. Read the position once the current character has been verified.

The interface can be inspected without launching a game. It never selects or connects to a process automatically, and connecting does not enable speed or teleport automatically. Disconnect/reconnect or discover again after logout, character changes or relogin, then read the position again. Teleport requires a fresh position, the same map, no transport/parent and zero movement flags.

While connected, catalog destinations automatically follow the verified current map, including map ID 0. The map selector is locked to that map, while search and category filters remain available. If the map is unknown, the destination list clears; disconnect to browse every map again. This automatic map read does not arm teleport: use **Read position** to initialize teleporting.

After a successful teleport, the UI automatically reads the position again. If the same character/map session is confirmed, saved slots remain available and the next teleport needs no additional manual read. Failed or inconsistent verification clears the state and requires a new read; there is no automatic teleport retry. Map, character and session changes still clear saved positions.

## Build from source

Build on Windows with the **x64 Swift 6.4.3 toolchain**, Visual Studio 2022 C++ build tools, a Windows SDK and Python 3. From the repository root, run PowerShell:

```powershell
./source/build-windows.ps1
```

That command builds the default read-only variant. To build the opt-in test package used by branch CI:

```powershell
./source/build-windows.ps1 -ExperimentalWrites
```

Check `build-metadata.json`: `experimental_writes: true` means speed and teleport are compiled in for manual testing; `false` means the default read-only build. Flyhack and wall climb remain disabled in both variants.

The build runs backend fixtures, localization tests and bilingual catalog checks, then creates:

```text
dist/H-WoW-Windows-x64/HWoW.exe
```

The output folder includes the required runtime DLLs and resources. It runs as the invoking user and does not request administrator rights, install a driver or change process protections.

To run the tests separately:

```powershell
./source/test-windows.ps1
./source/test-windows.ps1 -ExperimentalWrites
```

The second command tests both read-only and experimental backend configurations against synthetic memory. It never attaches to a game.

To launch the packaged interface and check connected/read-only UI states briefly in each language without attaching to a game:

```powershell
./dist/H-WoW-Windows-x64/HWoW.exe --smoke-test --language en
./dist/H-WoW-Windows-x64/HWoW.exe --smoke-test --language ru
./dist/H-WoW-Windows-x64/HWoW.exe --smoke-ui-states --language en
./dist/H-WoW-Windows-x64/HWoW.exe --smoke-ui-states --language ru
```

## Credits and licenses

Based on the original H-WoW by **Spiider11**. Original project contributions use WTFPL v2; upstream material and bundled runtime components retain their own terms. See `LICENSE`, `THIRD_PARTY_NOTICES.md`, `RUNTIME_NOTICES.txt` and the packaged `licenses` directory.
