# H-WoW for Windows 0.10.0

**[Download the Windows EXE](https://github.com/kolyanok/h-wow-macos/releases/latest/download/H-WoW-Windows-x64.exe)** · [ZIP with one EXE](https://github.com/kolyanok/h-wow-macos/releases/latest/download/H-WoW-Windows-x64.zip) · [Release notes](https://github.com/kolyanok/h-wow-macos/releases/latest)

The Windows version has its own Swift interface in `source/windows/App.swift` and Win32 adapters. The macOS interface lives in `source/App.swift` and uses AppKit. Localization, the teleport model/store and bundled destinations are shared; each platform has its own process-memory engine. Windows does not use SwiftUI or macOS offsets for process access.

## Supported executable profiles

| Client | Build | SHA-256 | Experimental features |
| --- | --- | --- | --- |
| Firestorm Midnight 12.0.7 | 68974 | `8cbbbe902617cb75ecd51b8dbe05bfdd029a586dfa9cf66aeb5704b55588151e` | Speed, teleport; flight unavailable |
| Forever 1.60.1 | 70888 | `054a166a86c2ab79f49366d319458a77c0653f0410c6add534385796f1dc32a9` | Speed, teleport, experimental flight |

Unknown executable hashes are rejected. The default source build keeps writes disabled. `-ExperimentalWrites` enables the supported experimental movement capabilities in the distributed Windows package. Wall climb remains unavailable.

The user reported successful manual use of earlier builds. Automated fixtures and UI checks do not establish compatibility with every server or protection from disconnects/bans. Prior Firestorm testing reported a disconnect/ban when speedhack was combined with a flying mount.

## One EXE distribution

Run **H-WoW-Windows-x64.exe**. There are no adjacent Swift DLLs, resource folders or installed Swift/.NET requirements for users. Under CrossOver, run it in the same bottle as WoW.

The EXE is a native bootstrap with the compressed application, Swift runtime, destinations and license notices embedded inside it. On first launch it extracts a verified, version-specific runtime into `%LOCALAPPDATA%\H-WoW\runtime\<payload-hash>`, then starts the Swift application. Later launches validate the cached files. Extraction uses Windows' Cabinet API, a per-payload lock and a separate staging directory; partial extractions are not launched. The bootstrap forwards arguments, standard output/error handles and the child's exit status. It runs as the current user, without a driver, administrator prompt, network download or changes to game protections.

The one-file download still uses disk space for its extracted runtime. Runtime caches can be removed when H-WoW is closed; the EXE recreates its own cache on the next launch. It never stores personal destinations in that cache.

## Destinations and transitions

The catalog shows the verified current map while connected, including map ID 0. Search/category filters intersect that scope; an unknown map clears the list. Disconnecting enables browsing all maps again. Automatic map inspection does not grant a teleport token.

Add, edit and delete destinations in the interface. Personal points and overrides of bundled entries are stored atomically in `%APPDATA%\H-WoW\teleports.json`. Deleted bundled entries are recorded as overrides; the original 99-record resource remains unchanged. Updates and runtime-cache replacement preserve these edits. The macOS equivalent is `~/Library/Application Support/H-WoW/teleports.json`.

Read the current position once before the first teleport. A confirmed same-map teleport refreshes its position token automatically and retains saved session slots. A changed world, character or map invalidates old coordinate tokens. World-transition recovery distinguishes temporarily missing data from a confirmed replacement and never writes through a stale player address. A temporary read gap followed by the same confirmed owner, world, map and transport-parent scope preserves enabled features without rewriting their fields. A confirmed world/map/parent replacement switches the old scope off; enable features again after the current player is ready. Genuine partial-write cleanup and an explicit user Off request are still completed rather than cancelled.

## Build

Use the x64 Swift 6.4.3 toolchain, Visual Studio 2022 C++ build tools, Windows SDK, Python 3 and Windows' `makecab.exe`:

```powershell
./source/build-windows.ps1 -ExperimentalWrites
```

Outputs:

- `dist/H-WoW-Windows-x64-single/H-WoW-Windows-x64.exe`: the distributable single file.
- `dist/H-WoW-Windows-x64-single/single-exe-manifest.json`: build/CI payload hashes, not required beside the EXE.
- `dist/H-WoW-Windows-x64/`: unpacked diagnostic package used by CI.

The bootstrap uses a static C runtime; the Swift application's required runtime files and third-party notices are embedded in the payload. `build-metadata.json` inside it records the source revision, version and experimental-write switch.

## Validation

The build runs both default and experimental backend fixtures, bilingual catalog/localization checks and catalog persistence tests. CI launches the unpacked and single-file applications with Swift removed from PATH. Eight synthetic UI cases run in English and Russian without opening a game process, including destination editing and transition controls. Single-file checks cover an otherwise empty Unicode-named directory, cold concurrent launches, abandoned staging cleanup, damaged-cache repair, file hashes and argument/exit forwarding.

```powershell
./source/windows/test_single_exe.ps1 `
  -Executable dist/H-WoW-Windows-x64-single/H-WoW-Windows-x64.exe `
  -Manifest dist/H-WoW-Windows-x64-single/single-exe-manifest.json
```
