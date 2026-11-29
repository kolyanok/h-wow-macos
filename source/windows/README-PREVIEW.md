# H-WoW Windows 0.10.0 release candidate

Run **H-WoW-Windows-x64.exe**. It contains the Swift application, its runtime, catalog and license notices. It extracts a verified version-specific runtime into `%LOCALAPPDATA%\H-WoW\runtime`, then launches it. No separate Swift or .NET installation is required. Under CrossOver, use the same bottle as WoW.

Supported exact profiles:

| Client | Build | Experimental capabilities |
| --- | --- | --- |
| Firestorm Midnight 12.0.7 | 68974 | Speed and teleport |
| Forever 1.60.1 | 70888 | Speed, teleport and flight |

Other executable hashes are rejected. Wall climb is unavailable. The source build defaults to read-only; this release-candidate package is explicitly built with experimental writes enabled. The user reported working earlier test builds, but this does not establish every feature/server combination or ban protection. Previous Firestorm testing reported disconnect/ban when speedhack was combined with a flying mount.

Select a process explicitly, connect, then choose a feature. The application does not connect or enable movement functions automatically. A temporary read gap that returns to the same confirmed owner/world/map/transport-parent scope preserves enabled features without rewriting their fields. If a real transition replaces that scope, old state is switched off without using stale addresses; re-enable features after recovery. Actual partial-write cleanup and an explicit Off request are not cancelled.

The connected teleport list follows the current map. Use Add, Edit or Delete to keep personal destinations or override bundled entries. Changes are saved in `%APPDATA%\H-WoW\teleports.json`, separately from the EXE/cache, and survive updates. The original bundled destinations are retained as the base catalog.

Read position before the first teleport. After a confirmed same-map teleport, position refreshes automatically and saved session points remain usable. A changed map/world/character invalidates stale session positions. Teleports are never retried automatically.

The runtime cache contains all project/runtime licenses and `build-metadata.json`. It may be removed while the application is closed; personal destinations are stored elsewhere. A runtime-cache failure is reported rather than starting partially extracted files.

This is release preparation, not a statement that a stable public release or live write-validation has been completed. Build and validation details are in the repository's `WINDOWS.md`.
