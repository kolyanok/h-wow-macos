# Windows Swift interface

`source/windows/App.swift` owns the Windows controls, layout and application state. `windows_ui.c` and the POD-only `WindowsBridge.h` adapt Win32 to Swift without exposing Windows SDK headers to Swift's importer. This is a separate native interface from the macOS AppKit `source/App.swift`; it does not use SwiftUI.

Compile `Localization.swift`, `TeleportCatalog.swift` and `windows/App.swift` together, in Swift 5 language mode with the Windows Swift toolchain. Link the Windows C engine, UI/preferences adapters and the system libraries listed in `build-windows.ps1`. The single-file bootstrap is a separate static-CRT C executable embedding that complete application payload.

The shared `TeleportCatalog.swift` owns the Codable destination model and atomic user-overlay store. The bundled 99 records remain the base. UI editing creates permanent personal points, bundled overrides or deletion tombstones. Windows user data lives in `%APPDATA%/H-WoW/teleports.json`; it is independent of the executable's versioned Local AppData runtime cache. Save errors remain visible instead of silently claiming an edit persisted.

While attached, catalog entries are restricted to the client family and verified current map. Map 0 is valid; an unknown map shows no entries. Disconnected browsing supports a manual map filter. Search uses native Swift Unicode lowercasing and UTF-8 matching to avoid the Foundation NSString comparison paths that trap in CrossOver.

The process picker never auto-selects a replacement process. Engine work and 100 ms ticks share a serial worker; only the explicitly atomic cancellation API is invoked from the UI thread. Language preferences use the Win32 registry adapter rather than Foundation UserDefaults under Wine.

Read-position tokens are distinct from catalog map reads. A confirmed explicit teleport performs one read-only refresh; only the expected successor token, same map/PID/build and valid context permit rebinding saved session coordinates. Failures or scope changes invalidate old tokens. No teleport retry occurs automatically. Backend recovery after portals/transport transitions keeps stale addresses out of writes and lets the UI recover its controls when the current scope is ready.

`--smoke-ui-states --language en` and `ru` each render eight synthetic cases without enumerating/opening a game process:

1. Connected discovery-refused status.
2. Supplementary Unicode status round-trip.
3. Read-only profile controls.
4. Experimental capability and position-token gates.
5. Current-map scope/search/category intersections.
6. Saved-slot continuity after confirmed teleport.
7. Permanent destination editing and recreation.
8. Transition-recovery controls.

Each emits an inherited-stdout `UI regression ... passed` line. Exit 0 means success; 2 means a regression, and startup failures return 1. Smoke modes inject a temporary user-store path. The single-EXE test runs these same modes through the bootstrap, so argument, log-handle and exit propagation are checked as well as extraction.
