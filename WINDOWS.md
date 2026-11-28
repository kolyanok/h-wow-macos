# Experimental Windows port

This branch adds a Windows x64 application written in Swift, with native Windows controls and a C engine. The existing macOS target is retained.

## Current client status

The initial target is Firestorm Midnight **12.0.7.68974**, PE32+ AMD64, executable SHA-256:

`8cbbbe902617cb75ecd51b8dbe05bfdd029a586dfa9cf66aeb5704b55588151e`

The executable is recognized independently of the macOS client. Its Windows player and movement layout is still under investigation. **Recognition is not working game support: movement changes and position reads remain unavailable until their Windows profile is verified.** No macOS offsets are substituted.

The UI includes English/Russian, explicit process selection, movement controls, coordinates, session slots and the existing 99-record catalog. The backend determines which controls may operate. Wall climb remains unavailable.

## Build

Use Windows with the x64 Swift 6.4.3 toolchain, Visual Studio 2022 C++ build tools, a Windows SDK and Python 3:

```powershell
./source/build-windows.ps1
```

The output is `dist/H-WoW-Windows-x64/HWoW.exe` with the required runtime DLLs, catalog and notices. The manifest runs as the invoking user. The application does not request administrator rights, install a driver or modify process protections.

The build runs Windows engine fixtures, localization tests and bilingual catalog checks. GitHub Actions also launches the packaged UI in both languages without attaching to a game:

```powershell
./dist/H-WoW-Windows-x64/HWoW.exe --smoke-test --language en
./dist/H-WoW-Windows-x64/HWoW.exe --smoke-test --language ru
```

Build and smoke-test results do not establish live client compatibility. This is a development preview, not a replacement for the verified macOS release.
