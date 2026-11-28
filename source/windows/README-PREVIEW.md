# H-WoW for Windows — development preview

This preview contains a Swift interface with native Windows controls and a C engine. You can browse the English/Russian interface and the existing 99-record teleport catalog.

**TEST BUILD: the branch CI package enables experimental speedhack and teleport for manual testing. Neither feature has been tested against the live client. Flyhack and wall climb remain disabled.** This package is a branch artifact, not a public release.

Character coordinates, map ID and observed run/flight speed values have passed a live read-only production-engine check under CrossOver. Those results validate reads only. Speed and teleport writes may fail or cause a disconnect or ban; no ban-free behavior is claimed. Native CI for this updated profile and test build is pending.

Prior Firestorm testing reported a disconnect and ban when speedhack was combined with a flying mount. Windows live writes remain untested; this test build does not establish server-safe behavior.

## Target client and current status

The initial target is **Firestorm Midnight 12.0.7.68974, Windows x64**. The recognized executable has SHA-256:

```text
8cbbbe902617cb75ecd51b8dbe05bfdd029a586dfa9cf66aeb5704b55588151e
```

Other executable hashes are rejected. No macOS memory offsets are substituted.

| Component | Status |
| --- | --- |
| Native Windows interface, English/Russian | Included; updated build and UI-state checks pending |
| Catalog browsing, search and filters | Included; all 99 bilingual records are validated |
| Exact target executable recognition | Implemented |
| Character coordinates and map | Read-only layout confirmed at two live positions; production live reads passed under CrossOver |
| Observed run/flight speed values | Production live reads passed under CrossOver |
| Speedhack and teleport | Enabled only by the experimental-writes build; live behavior untested |
| Flyhack | Disabled |
| Wall climb | Unavailable |
| Swift interface under CrossOver | Uses Win32 language preferences to avoid Wine's CFPreferences startup failure; verify the packaged build in the intended bottle |

The read-only resolver validates the player GUID, object-manager generation and world scope, plus the movement owner's pointer and alias. A changed session or inconsistent snapshot must fail the read instead of using cached pointers. The live layout check included an approximately 36.9-metre walk between two independently checked positions.

The production C API passed attach, discovery, three position/speed samples and clean detach against the live target under CrossOver. Speed, flight and teleport readiness remained false throughout that read-only check. Native CI for this update is still pending. **No live game memory writes have been validated.**

## Run a packaged preview

1. Extract the entire package to one folder on Windows.
2. Open **HWoW.exe**. Keep its bundled DLLs, `resources` folder and notices beside it; copying the EXE alone is insufficient.
3. Choose **English** or **Русский** while disconnected and idle. The choice is saved.
4. Start the exact supported client, enter the world, select its process and connect. Read the position once the current character has been verified.

The interface can be inspected without launching a game. It never selects or connects to a process automatically, and connecting does not enable speed or teleport automatically. Disconnect/reconnect or discover again after logout, character changes or relogin, then read the position again. Teleport requires a fresh position, the same map, no transport/parent and zero movement flags.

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
