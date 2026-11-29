# H-WoW for macOS and Windows

Movement tool for selected WoW Forever and Firestorm Midnight clients. The macOS interface uses Swift/AppKit; the Windows interface uses Swift with native Win32 controls. Each platform has its own C11 process engine. Both interfaces support **English and Russian**, including controls, status messages and the shared teleport catalog.

Based on **H-WoW by [Spiider11](https://www.ownedcore.com/forums/members/422850-spiider11.html)**. See the [original H-WoW thread on OwnedCore](https://www.ownedcore.com/forums/world-of-warcraft/world-of-warcraft-emulator-servers/wow-emu-programs/328724-h-wow-emulator-hack-4-0-6a-4-1-0-a.html). Credit for the original H-WoW project belongs to Spiider11.

**Windows and macOS are supported in version 0.10.0.**

- **[Windows x64 — one EXE](https://github.com/kolyanok/h-wow-macos/releases/latest/download/H-WoW-Windows-x64.exe)** · [ZIP with the same EXE](https://github.com/kolyanok/h-wow-macos/releases/latest/download/H-WoW-Windows-x64.zip)
- **[macOS Apple Silicon — app ZIP](https://github.com/kolyanok/h-wow-macos/releases/latest/download/H-WoW-macOS-arm64.zip)**
- [Release notes and all downloads](https://github.com/kolyanok/h-wow-macos/releases/latest)

<img src="docs/images/h-wow-macos-en.png" alt="H-WoW 0.9.2 English interface on macOS" width="520">

## Requirements and supported clients

| Platform | Requirements | Supported client profiles |
| --- | --- | --- |
| macOS | macOS 14+, Apple Silicon, ARM64 game client | Forever `1.60.1.70888` / `70938`; Firestorm Midnight `12.0.7.68974` |
| Windows | Windows 10 or later, x64 game client | Forever `1.60.1.70888`; Firestorm Midnight `12.0.7.68974` |

The macOS build does not support Intel or Rosetta game processes. Allow macOS Developer Tools access if requested. Windows executable hashes and build instructions are listed in [WINDOWS.md](WINDOWS.md). Under CrossOver, run H-WoW and WoW in the same bottle.

Static profiles are tied to inspected executable SHA-256 hashes, not just version strings. Version 0.9.1 recognizes the prepared Firestorm launcher client with SHA-256 `396ff42bcbf92a1948fda372e7eb1e8dadc7931e215906b0791f318b660219fb`. Unknown Midnight executables are rejected. A changed game executable requires a compatibility review before adding its hash.

## Language

Version **0.9.2** adds English alongside Russian. The first launch follows the system language: Russian for a Russian-language system, English otherwise. Use the **English / Русский** selector to choose a language; the preference is saved for future launches. Disconnect from the game and wait for any operation to finish before changing the language.

Both English and Russian destination names remain searchable in either interface language.

## Features

- Run and regular-flight speed multipliers from **1x to 10x**, with presets and custom values.
- Experimental flight-permission control. The wall-climb control is present but currently does not work.
- Live character XYZ coordinates and map ID.
- Manual **same-map teleports** and three temporary saved positions.
- Searchable teleport catalog with **99 records: 31 Forever and 68 Midnight**, including capitals, travel points and notable places. One historical Midnight GM-island record is intentionally unavailable.
- Russian and English destination search, category filters and map filters.
- Add, edit and delete permanent personal teleport destinations. Changes to bundled destinations are stored as user overrides; a bundled destination can be restored to its default.
- Personal catalog changes are stored outside the application, so replacing the app or the Windows EXE preserves them.
- After a verified world transition, movement effects stop and the current character can be found again. A temporary read gap preserves enabled modes when the same character and world scope are confirmed again; it does not reapply revoked permissions or overwrite game changes.
- Attempts to restore its movement changes when disabled, disconnected or closed normally.

The tool reads and writes the selected running game process. It does not modify installed game files or launch the game.

## Server compatibility

The following describes behavior reported by the author during live use, rather than universal server guarantees. Client build/hash compatibility is still required.

| Server | Speed hack | Fly hack | Teleport |
| --- | --- | --- | --- |
| Official Blizzard servers | Not working: immediately disconnects when a feature is used | Not working: immediate disconnect | Not working: immediate disconnect |
| Nword | Working | Working | Working |
| ForeverWoW | Working | Working | Working |
| Firestorm | Using it together with a flying mount causes disconnects and bans | Not working | Working; no bans or other problems observed in the author's use |

**Wall climb currently does not work on any server**, including Nword and ForeverWoW. Its presence in the interface does not mean the feature is functional.

## Getting started

1. Download the build for your platform. On macOS, extract the ZIP and open **H-WoW Local.app**. On Windows, run **H-WoW-Windows-x64.exe**; the optional ZIP contains that same single EXE.
2. Start a supported game client and enter the world: ARM64 on macOS, Win64 on Windows.
3. Select the game process in H-WoW and connect. Allow Developer Tools access if macOS asks.
4. Wait for the active character and movement fields to be identified, then use the available controls.
5. For a teleport, read the current position first, select a destination on the **current map**, fill the fields and use the separate teleport button. Make an ordinary movement afterward so the client can update its position.

## Permanent teleport destinations

Use **Add** in the catalog to create a permanent destination. The form starts with the last read position when one is available; map ID and XYZ can also be entered manually. Select a row to edit or delete it. Changing a preset creates a personal override; resetting it restores the bundled values. Personal destinations can be assigned to Forever, Midnight or both client families.

The per-user file is `~/Library/Application Support/H-WoW/teleports.json` on macOS and `%APPDATA%\H-WoW\teleports.json` on Windows. Keep this file when moving or updating the application. Save failures leave the entered form intact; if another instance changed the file, reload before saving again. The packaged catalog is never rewritten by the editor.

## Current limitations

- A teleport changes XYZ once; it cannot change the map ID. Use normal portals or transports to move between maps, then read the current position again.
- Teleport confirmation checks local client memory. It does not prove server acceptance or force a server visibility update.
- The fly hack does not work on Firestorm. Combining the speed hack with a flying mount on Firestorm causes disconnects and bans, as reported above.
- Wall climb is currently nonfunctional across servers.
- Saved positions belong to the current character/map session and reset when that context changes.
- The three temporary session slots are separate from permanent catalog destinations.
- Movement restoration can require landing or a retry. Force-quitting cannot run cleanup. Teleports are never rolled back on exit.
- Bundled catalog coordinates retain their database provenance; every destination has not been tested live on each server. Personal edits and custom coordinates are user supplied.

## Build and test

The Windows target has its own interface and process engine in the same repository. Its Windows build produces one self-contained EXE that includes the Swift runtime, catalog and notices. The launcher unpacks the runtime into a per-user cache before starting the interface. See [WINDOWS.md](WINDOWS.md) for build and validation instructions.

Install Apple's Command Line Tools, then run from the repository root:

```sh
bash source/build.sh
```

The output is **H-WoW Local.app** in the repository root. Set `HWOW_OUTPUT_APP` to an absolute `.app` path to choose another output location. The build uses the local Apple SDK and ad hoc signs the app; it has no third-party build dependencies.

Run the engine, decoder, bilingual catalog and localization tests with:

```sh
bash source/test.sh
```

These tests use synthetic memory and decoder fixtures; they do not attach to a running game.

Developer JSON diagnostics are disabled by default. Set `HWOW_DIAGNOSTIC_DIR` to an existing directory to enable player-probe output. Additional discovery diagnostics require `HW_DISCOVERY_DIAGNOSTICS` at compile time.

## Source layout

| Path | Contents |
| --- | --- |
| `source/App.swift` | macOS AppKit interface |
| `source/windows/App.swift` | Windows Swift interface with native Win32 controls |
| `source/TeleportCatalog.swift` | Shared catalog model, user overrides and permanent custom destinations |
| `source/Localization.swift` | English/Russian interface strings and language preferences |
| `source/engine.c` | Process checks, movement controls and teleport operations |
| `source/windows/engine_windows.c` | Windows process checks and movement engine |
| `source/engine.h` | Shared C API implemented by both platform engines |
| `source/client70938.c` | Client profiles and player decoding |
| `resources/TeleportLocations.json` | Destinations and per-record provenance |

See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for catalog sources. Releases contain H-WoW itself; game executables and game data are not included.

## License

Original contributions by kolyanok are licensed under the [WTFPL v2](LICENSE). Third-party material retains its applicable upstream terms and notices; see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
