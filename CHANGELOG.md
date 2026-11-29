# Changelog

## 0.10.0

- Add a native Windows 10+ x64 application with English/Russian controls and a Windows process engine.
- Support exact-hash Windows client profiles for Forever `1.60.1.70888` and Firestorm Midnight `12.0.7.68974`.
- Distribute Windows as one self-contained EXE with the Swift runtime, teleport catalog and notices embedded. No separate Swift or .NET installation is required; the runtime is extracted into a verified per-user cache.
- Add permanent personal teleport destinations, editing/deletion of catalog entries and reset of bundled presets on both platforms. Personal changes are stored separately from the application and survive updates.
- Filter the Windows teleport catalog by the verified current map, including map ID `0`, while connected.
- Refresh the read position after a confirmed same-map teleport and retain the three temporary saved-position slots. A changed character, world or map still invalidates the old session positions.
- Recover the current player after portals and transport handoffs without requiring users to disable functions tied to an unavailable player. Confirmed world/map/transport-scope transitions stop the old movement effects; features can be enabled again once the current player is ready.
- Fix false speed/flight shutdowns after temporary read gaps or object-table relocation when the same character, world, map and transport scope are confirmed again. Game-revoked permissions are not automatically reapplied.
- Fix the Windows startup crash under CrossOver when reading a saved personal catalog.
- Expand native Windows CI, English/Russian interface checks on Windows and CrossOver, macOS regression tests and single-EXE extraction/cache validation. Movement-write regression tests use synthetic memory.
- Keep exact executable-hash checks and the same-map teleport limit. Firestorm flyhack and wall climb remain unavailable; the existing Firestorm flying-mount speedhack disconnect/ban reports still apply.

## 0.9.2

- Add English alongside Russian for interface controls, menus, help text, status messages and errors.
- Add a saved English / Русский language preference, with the system language used on first launch.
- Add English names, categories, map names, descriptions and routes to the existing teleport catalog. Search supports both languages.
- Keep language changes limited to a disconnected, idle session.
- Preserve the existing game-client profiles, executable hashes and teleport coordinates. This release does not add support for new game builds.
- Wall climb and the previously documented Firestorm restrictions remain unchanged.

## 0.9.1

- Publish the native Apple Silicon app and source, based on the original H-WoW by Spiider11.
- Recognize the prepared Firestorm Midnight 12.0.7.68974 executable with SHA-256 `396ff42bcbf92a1948fda372e7eb1e8dadc7931e215906b0791f318b660219fb`.
- Include the expanded 99-record teleport catalog and document author-reported server behavior.
