# Windows Swift UI integration

The Windows UI is implemented in Swift. The POD-only C header and windows_ui.c are thin ABI adapters to the Windows SDK; they do not own application state or layout. No SwiftWin32 or other GUI package is required.

Compile source/Localization.swift and source/windows/App.swift together, using Swift 5 language mode with a current Windows Swift toolchain. Import source/windows/WindowsBridge.h as the Clang bridging header. Compile source/windows/windows_ui.c as ordinary C, then link its object, the Windows engine object and user32, gdi32 and comctl32. The UI uses the unchanged public API in source/engine.h.

Place resources/TeleportLocations.json next to the executable in a resources directory. Both languages and all 99 records are decoded; an attached client's family filters the visible catalog. The Windows port initially targets Midnight, while unattached browsing can show the whole catalog.

The process picker always starts with an explicit placeholder. A disappeared process is never replaced automatically. Engine work and 100 ms polling use one serial worker queue; UI changes are posted to the Win32 message loop. Only the API's atomic cancel/reset-cancel operations run on the UI thread. Reset occurs before queuing each explicit operation, so a subsequent Cancel or Close cannot be erased by a delayed worker.

Language changes are allowed while disconnected and idle, and retain filters, the multiplier and PID selection. The existing Foundation-backed HWoW.AppLanguage preference is reused.

Teleport buttons require an explicit current position read, matching engine generation and map, and backend teleport readiness. Saved slots belong to that generation/map session. The historical Midnight GM-island record stays unavailable. Closing attempts normal restoration and keeps the app open if the engine reports pending restoration.

The engine remains authoritative: unsupported hashes/profiles must fail closed. The UI never substitutes Mac client offsets or enables wall climb.

Build and live Windows verification are required before distributing this prototype. Suggested UI checks: missing client, unsupported executable, disappearance of a selected process, cancellation during discovery, RU/EN switching, bilingual Ironforge/Стальгорн search, different-map catalog entry, reconnect/session invalidation, and close while restoration is pending.

For a no-attachment runtime check, run HWoW.exe --smoke-test --language en and then the same command with ru. Each run creates the real controls, loads the catalog, processes at least eight timer events and closes normally. The process picker is never selected or connected automatically. The language argument uses the normal saved preference.

