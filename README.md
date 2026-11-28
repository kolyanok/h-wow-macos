# H-WoW for macOS

Native macOS movement tool for selected WoW Forever and Firestorm Midnight clients. Built with Swift/AppKit and a C11 engine. The app supports **English and Russian**, including controls, status messages and the teleport catalog.

Based on **H-WoW by [Spiider11](https://www.ownedcore.com/forums/members/422850-spiider11.html)**. See the [original H-WoW thread on OwnedCore](https://www.ownedcore.com/forums/world-of-warcraft/world-of-warcraft-emulator-servers/wow-emu-programs/328724-h-wow-emulator-hack-4-0-6a-4-1-0-a.html). Credit for the original H-WoW project belongs to Spiider11.

**[Download the latest app](https://github.com/kolyanok/h-wow-macos/releases/latest)**

<img src="docs/images/h-wow-macos-en.png" alt="H-WoW 0.9.2 English interface on macOS" width="520">

## Requirements and supported clients

- macOS 14 or later and an Apple Silicon Mac.
- An already-running **ARM64** game client. Intel and Rosetta game processes are not supported.
- macOS permission to inspect the selected game process, if requested.

| Client | Exact supported version |
| --- | --- |
| WoW Forever | `1.60.1.70888` |
| WoW Forever | `1.60.1.70938` |
| Firestorm Midnight | `12.0.7.68974` |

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

1. Download the release ZIP, extract it and open **H-WoW Local.app**.
2. Start a supported WoW client in ARM64 mode and enter the world.
3. Select the game process in H-WoW and connect. Allow Developer Tools access if macOS asks.
4. Wait for the active character and movement fields to be identified, then use the available controls.
5. For a teleport, read the current position first, select a destination on the **current map**, fill the fields and use the separate teleport button. Make an ordinary movement afterward so the client can update its position.

## Current limitations

- A teleport changes XYZ once; it cannot change the map ID. Use normal portals or transports to move between maps, then read the current position again.
- Teleport confirmation checks local client memory. It does not prove server acceptance or force a server visibility update.
- The fly hack does not work on Firestorm. Combining the speed hack with a flying mount on Firestorm causes disconnects and bans, as reported above.
- Wall climb is currently nonfunctional across servers.
- Saved positions belong to the current character/map session and reset when that context changes.
- Movement restoration can require landing or a retry. Force-quitting cannot run cleanup. Teleports are never rolled back on exit.
- Catalog coordinates retain their database provenance; every destination has not been tested live on each server.

## Build and test

An experimental Swift Windows target is being developed separately. See [WINDOWS.md](WINDOWS.md) for its exact client target, current limitations and build instructions.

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
| `source/App.swift` | AppKit interface and teleport catalog loader |
| `source/Localization.swift` | English/Russian interface strings and language preferences |
| `source/engine.c` | Process checks, movement controls and teleport operations |
| `source/client70938.c` | Client profiles and player decoding |
| `resources/TeleportLocations.json` | Destinations and per-record provenance |

See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for catalog sources. Releases contain H-WoW itself; game executables and game data are not included.

## License

Original contributions by kolyanok are licensed under the [WTFPL v2](LICENSE). Third-party material retains its applicable upstream terms and notices; see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
