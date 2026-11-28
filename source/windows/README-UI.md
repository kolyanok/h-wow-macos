# Windows Swift UI integration

The Windows UI is implemented in Swift. The POD-only C header and windows_ui.c are thin ABI adapters to the Windows SDK; they do not own application state or layout. No SwiftWin32 or other GUI package is required.

Compile source/Localization.swift and source/windows/App.swift together, using Swift 5 language mode with a current Windows Swift toolchain. Import source/windows/WindowsBridge.h as the Clang bridging header. Compile source/windows/windows_ui.c and source/windows/preferences_windows.c as ordinary C, then link their objects, the Windows engine object and user32, gdi32, comctl32 and advapi32. The UI uses the unchanged public API in source/engine.h.

Place resources/TeleportLocations.json next to the executable in a resources directory. Both languages and all 99 records are decoded; an attached client's family filters the visible catalog. The Windows port initially targets Midnight, while unattached browsing can show the whole catalog.

The process picker always starts with an explicit placeholder. A disappeared process is never replaced automatically. Engine work and 100 ms polling use one serial worker queue; UI changes are posted to the Win32 message loop. Only the API's atomic cancel/reset-cancel operations run on the UI thread. Reset occurs before queuing each explicit operation, so a subsequent Cancel or Close cannot be erased by a delayed worker.

Language changes are allowed while disconnected and idle, and retain filters, the multiplier and PID selection. Windows saves its language choice under HKCU/Software/HWoWLocal/AppLanguage using the Win32 registry API. The macOS Foundation-backed HWoW.AppLanguage preference remains unchanged. Windows system-language detection uses GetUserDefaultUILanguage. This avoids a CFPreferences startup failure when Wine cannot resolve the all-users profile directory.

Teleport buttons require an explicit current position read, matching engine generation and map, and backend teleport readiness. Saved slots belong to that generation/map session. The historical Midnight GM-island record stays unavailable. Closing attempts normal restoration and keeps the app open if the engine reports pending restoration.

The engine remains authoritative: unsupported hashes/profiles must fail closed. Generic readiness permits verified read-only position access. Speed controls separately require hw_engine_is_speed_ready; flight and teleport retain their separate capability gates. The UI never substitutes Mac client offsets or enables wall climb.

Live Windows verification is required before enabling a client profile or calling the port gameplay-compatible. A preview may be inspected with its unverified capabilities disabled. Suggested UI checks: missing client, unsupported executable, disappearance of a selected process, cancellation during discovery, RU/EN switching, bilingual Ironforge/Стальгорн search, different-map catalog entry, reconnect/session invalidation, and close while restoration is pending.

For a no-attachment runtime check, run HWoW.exe --smoke-test --language en and then the same command with ru. Each run creates the real controls, loads the catalog, processes at least eight timer events and closes normally. The process picker is never selected or connected automatically. The language argument uses the normal saved preference.

Also run HWoW.exe --smoke-ui-states --language en and ru. This mode never enumerates or opens a game process. It preserves the original connected/discovery-refused and supplementary-Unicode cases, then renders a third verified read-only profile snapshot. It verifies GetWindowTextW returns the full text, all native speed/flight/teleport controls stay disabled, and Read position becomes enabled for the read-only-ready snapshot. A fourth synthetic experimental-capability case verifies speed controls enable, teleport requires a current position token, a generation change rejects old tokens, and fly/wall climb remain disabled. It never invokes a movement API. Four “UI regression ... passed” lines are written to an inherited stdout handle. Exit 0 means success; exit 2 means a status round-trip or control-state regression; startup failures return 1. Shutdown uses the real unattached engine's normal cleanup.

