# H-WoW for Windows — development preview

This preview contains a Swift interface with native Windows controls and a C engine. You can browse the English/Russian interface and the existing 99-record teleport catalog.

**Gameplay functions for the target Windows client are not enabled yet.** Recognizing the executable is the first step; its player and movement memory layout still needs to be verified.

## Target client and current status

The initial target is **Firestorm Midnight 12.0.7.68974, Windows x64**. The recognized executable has SHA-256:

```text
8cbbbe902617cb75ecd51b8dbe05bfdd029a586dfa9cf66aeb5704b55588151e
```

Other executable hashes are rejected. No macOS memory offsets are substituted.

| Component | Status |
| --- | --- |
| Native Windows interface, English/Russian | Build and no-attachment launch checks passed |
| Catalog browsing, search and filters | Included; all 99 bilingual records are validated |
| Exact target executable recognition | Implemented |
| Character and position reads | Disabled until the Windows memory profile is verified |
| Speedhack, flyhack and teleport | Disabled until the corresponding Windows profile is verified |
| Wall climb | Unavailable |
| Swift interface under CrossOver | Uses Win32 language preferences to avoid Wine's CFPreferences startup failure; verify the packaged build in the intended bottle |

Native Windows build and English/Russian smoke checks have passed. The C engine's synthetic fixtures have also passed under CrossOver. **No live game memory writes have been tested.** These checks do not establish gameplay compatibility. CrossOver checks should use the packaged executable and the smoke-test commands below.

## Run a packaged preview

1. Extract the entire package to one folder on Windows.
2. Open **HWoW.exe**. Keep its bundled DLLs, `resources` folder and notices beside it; copying the EXE alone is insufficient.
3. Choose **English** or **Русский** while disconnected and idle. The choice is saved.

The interface can be inspected without launching a game. It never selects or connects to a process automatically. Movement and teleport controls remain unavailable for the currently unverified target profile.

## Build from source

Build on Windows with the **x64 Swift 6.4.3 toolchain**, Visual Studio 2022 C++ build tools, a Windows SDK and Python 3. From the repository root, run PowerShell:

```powershell
./source/build-windows.ps1
```

The build runs backend fixtures, localization tests and bilingual catalog checks, then creates:

```text
dist/H-WoW-Windows-x64/HWoW.exe
```

The output folder includes the required runtime DLLs and resources. It runs as the invoking user and does not request administrator rights, install a driver or change process protections.

To run the tests separately:

```powershell
./source/test-windows.ps1
```

To launch the packaged interface briefly in each language without attaching to a game:

```powershell
./dist/H-WoW-Windows-x64/HWoW.exe --smoke-test --language en
./dist/H-WoW-Windows-x64/HWoW.exe --smoke-test --language ru
```

## Credits and licenses

Based on the original H-WoW by **Spiider11**. Original project contributions use WTFPL v2; upstream material and bundled runtime components retain their own terms. See `LICENSE`, `THIRD_PARTY_NOTICES.md`, `RUNTIME_NOTICES.txt` and the packaged `licenses` directory.
