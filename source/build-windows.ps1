param(
    [string]$OutputDirectory = "",
    [switch]$SkipTests,
    [switch]$PrepareEnvironmentOnly,
    [switch]$BuildDiagnostics,
    [switch]$ExperimentalWrites
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version Latest

if ($env:OS -ne "Windows_NT") {
    throw "Build this target on Windows with the x64 Swift toolchain and Visual Studio C++ build tools."
}

# Import the Microsoft x64 developer environment without requiring a third-party
# action. Swift's clang and the linker then see the matching Windows SDK/CRT.
if (-not $env:VCToolsInstallDir -or -not $env:WindowsSdkDir) {
    $VsWhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $VsWhere)) { throw "Visual Studio Installer / vswhere.exe is required." }
    $VisualStudioPath = & $VsWhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if ($LASTEXITCODE -ne 0 -or -not $VisualStudioPath) { throw "Install the Visual Studio C++ x64 build tools and Windows SDK." }
    $DeveloperCommand = 'call "' + (Join-Path $VisualStudioPath "Common7\Tools\VsDevCmd.bat") + '" -no_logo -arch=x64 -host_arch=x64 >nul && set'
    $DeveloperVariables = & $env:ComSpec /d /c $DeveloperCommand
    if ($LASTEXITCODE -ne 0) { throw "Could not initialize the Visual Studio x64 environment." }
    foreach ($Line in $DeveloperVariables) {
        $Separator = $Line.IndexOf('=')
        if ($Separator -gt 0) {
            [Environment]::SetEnvironmentVariable($Line.Substring(0, $Separator), $Line.Substring($Separator + 1), 'Process')
        }
    }
}

$SwiftCompiler = (Get-Command swiftc.exe -ErrorAction Stop).Source
$SwiftBin = Split-Path $SwiftCompiler -Parent
$ToolchainRoot = Split-Path (Split-Path $SwiftBin -Parent) -Parent
$ClangCompiler = Join-Path $SwiftBin "clang.exe"
if (-not (Test-Path $ClangCompiler)) { $ClangCompiler = (Get-Command clang.exe -ErrorAction Stop).Source }

if ($PrepareEnvironmentOnly) { return }

$ProjectRoot = Split-Path $PSScriptRoot -Parent
if (-not $OutputDirectory) { $OutputDirectory = Join-Path $ProjectRoot "dist\H-WoW-Windows-x64" }
$OutputDirectory = [IO.Path]::GetFullPath($OutputDirectory)
$BuildDirectory = Join-Path ([IO.Path]::GetTempPath()) ("hwow-windows-" + [Guid]::NewGuid().ToString('N'))
$StageDirectory = Join-Path $BuildDirectory "H-WoW-Windows-x64"
New-Item -ItemType Directory -Path $StageDirectory -Force | Out-Null

function Invoke-Checked {
    param([string]$Executable, [string[]]$CompilerArguments)
    & $Executable @CompilerArguments
    if ($LASTEXITCODE -ne 0) { throw "$Executable failed with exit code $LASTEXITCODE" }
}

try {
    if (-not $SkipTests) {
        & (Join-Path $PSScriptRoot "test-windows.ps1") -BuildDirectory (Join-Path $BuildDirectory "tests") -ExperimentalWrites:$ExperimentalWrites
        if (-not $?) { throw "Windows tests failed." }
    }

    $BackendObject = Join-Path $BuildDirectory "engine_windows.obj"
    $CArguments = @('--target=x86_64-pc-windows-msvc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
        '-DUNICODE', '-D_UNICODE', '-D_WIN32_WINNT=0x0A00', '-D_CRT_SECURE_NO_WARNINGS', '-c',
        (Join-Path $PSScriptRoot "windows\engine_windows.c"), '-o', $BackendObject)
    if ($ExperimentalWrites) { $CArguments += '-DHW_WINDOWS_EXPERIMENTAL_WRITES=1' }
    Invoke-Checked $ClangCompiler $CArguments

    # Keep Win32 SDK headers in a normal C translation unit. The Swift bridge
    # exports fixed-width/POD types only, avoiding SDK Clang-module visibility
    # differences while Swift retains control creation, layout and app state.
    $UIObject = Join-Path $BuildDirectory "windows_ui.obj"
    $UIArguments = @('--target=x86_64-pc-windows-msvc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
        '-DUNICODE', '-D_UNICODE', '-D_WIN32_WINNT=0x0A00', '-D_CRT_SECURE_NO_WARNINGS', '-c',
        (Join-Path $PSScriptRoot "windows\windows_ui.c"), '-o', $UIObject)
    Invoke-Checked $ClangCompiler $UIArguments

    $PreferencesObject = Join-Path $BuildDirectory "preferences_windows.obj"
    $PreferencesArguments = @('--target=x86_64-pc-windows-msvc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
        '-DUNICODE', '-D_UNICODE', '-D_WIN32_WINNT=0x0A00', '-D_CRT_SECURE_NO_WARNINGS', '-c',
        (Join-Path $PSScriptRoot "windows\preferences_windows.c"), '-o', $PreferencesObject)
    Invoke-Checked $ClangCompiler $PreferencesArguments

    $ExePath = Join-Path $StageDirectory "HWoW.exe"
    $SwiftArguments = @('-swift-version', '5', '-O', '-target', 'x86_64-unknown-windows-msvc',
        '-module-cache-path', (Join-Path $BuildDirectory 'swift-cache'),
        '-Xcc', '-DUNICODE', '-Xcc', '-D_UNICODE', '-Xcc', '-D_WIN32_WINNT=0x0A00',
        '-import-objc-header', (Join-Path $PSScriptRoot 'windows\WindowsBridge.h'),
        (Join-Path $PSScriptRoot 'Localization.swift'), (Join-Path $PSScriptRoot 'TeleportCatalog.swift'), (Join-Path $PSScriptRoot 'windows\App.swift'),
        $BackendObject, $UIObject, $PreferencesObject, '-o', $ExePath,
        '-Xlinker', '/SUBSYSTEM:WINDOWS', '-Xlinker', '/ENTRY:mainCRTStartup',
        '-luser32', '-lgdi32', '-lcomctl32', '-lbcrypt', '-lversion', '-lpsapi', '-ladvapi32')
    Invoke-Checked $SwiftCompiler $SwiftArguments

    $ManifestPath = Join-Path $BuildDirectory "HWoW.manifest"
    @'
<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0">
  <assemblyIdentity version="0.10.0.0" processorArchitecture="amd64" name="HWoW.Windows" type="win32"/>
  <description>H-WoW for Windows (release candidate)</description>
  <trustInfo xmlns="urn:schemas-microsoft-com:asm.v3"><security><requestedPrivileges><requestedExecutionLevel level="asInvoker" uiAccess="false"/></requestedPrivileges></security></trustInfo>
  <dependency><dependentAssembly><assemblyIdentity type="win32" name="Microsoft.Windows.Common-Controls" version="6.0.0.0" processorArchitecture="amd64" publicKeyToken="6595b64144ccf1df" language="*"/></dependentAssembly></dependency>
  <compatibility xmlns="urn:schemas-microsoft-com:compatibility.v1"><application><supportedOS Id="{8e0f7a12-bfb3-4fe8-b9a5-48fd50a15a9a}"/></application></compatibility>
  <application xmlns="urn:schemas-microsoft-com:asm.v3"><windowsSettings><dpiAwareness xmlns="http://schemas.microsoft.com/SMI/2016/WindowsSettings">PerMonitorV2</dpiAwareness><longPathAware xmlns="http://schemas.microsoft.com/SMI/2016/WindowsSettings">true</longPathAware></windowsSettings></application>
</assembly>
'@ | Set-Content -Path $ManifestPath -Encoding utf8
    Invoke-Checked (Get-Command mt.exe -ErrorAction Stop).Source @('-nologo', '-manifest', $ManifestPath, "-outputresource:$ExePath;#1")

    if ($BuildDiagnostics) {
        # Build the same UI states with the previous UTF-16 Array conversion.
        # This executable is an explicitly separate diagnostic, never included
        # in the application package. It uses the very same native objects,
        # compiler options and runtime DLLs as the corrected executable.
        $DiagnosticDirectory = Join-Path (Split-Path $OutputDirectory -Parent) 'H-WoW-UTF16-diagnostics'
        New-Item -ItemType Directory -Path $DiagnosticDirectory -Force | Out-Null
        $LegacyExe = Join-Path $DiagnosticDirectory 'HWoW-UTF16-before.exe'
        $LegacyArguments = $SwiftArguments.Clone()
        $OutputFlagIndex = [Array]::IndexOf($LegacyArguments, '-o')
        if ($OutputFlagIndex -lt 0) { throw 'Missing Swift output argument for diagnostic build.' }
        $LegacyArguments[$OutputFlagIndex + 1] = $LegacyExe
        $LegacyArguments += @('-D', 'HWOW_LEGACY_UTF16')
        Invoke-Checked $SwiftCompiler $LegacyArguments
        Invoke-Checked (Get-Command mt.exe -ErrorAction Stop).Source @('-nologo', '-manifest', $ManifestPath, "-outputresource:$LegacyExe;#1")
        Copy-Item $ExePath (Join-Path $DiagnosticDirectory 'HWoW-UTF16-after.exe') -Force
        foreach ($Name in @('HWoW-UTF16-before.lib', 'HWoW-UTF16-before.exp')) {
            $AuxiliaryFile = Join-Path $DiagnosticDirectory $Name
            if (Test-Path $AuxiliaryFile) { Remove-Item $AuxiliaryFile -Force }
        }
        @'
UTF-16 before/after diagnostic (not a distributable application package)

Copy BOTH EXEs beside the HWoW.exe, runtime DLLs and resources from the Windows
preview artifact produced by this SAME workflow run. Run them sequentially:

HWoW-UTF16-before.exe --smoke-ui-states --language en
HWoW-UTF16-after.exe  --smoke-ui-states --language en
HWoW-UTF16-before.exe --smoke-ui-states --language ru
HWoW-UTF16-after.exe  --smoke-ui-states --language ru

The mode renders a connected/discovery-refused fixture and supplementary Unicode
status, checks control availability and read-back text, then closes normally.
It NEVER enumerates, attaches to, or writes to a running game process.
Only the before EXE enables the old Array(string.utf16) helper. The after EXE is
byte-identical to the packaged HWoW.exe. A before failure is diagnostic evidence;
it is not required to fail on native Windows.
'@ | Set-Content (Join-Path $DiagnosticDirectory 'README.txt') -Encoding utf8
        @{ before_sha256=(Get-FileHash $LegacyExe -Algorithm SHA256).Hash.ToLowerInvariant();
           after_sha256=(Get-FileHash $ExePath -Algorithm SHA256).Hash.ToLowerInvariant();
           difference='HWOW_LEGACY_UTF16 compile flag only' } |
            ConvertTo-Json | Set-Content (Join-Path $DiagnosticDirectory 'comparison.json') -Encoding utf8
    }

    $ResourceDirectory = Join-Path $StageDirectory "resources"
    New-Item -ItemType Directory -Path $ResourceDirectory -Force | Out-Null
    Copy-Item (Join-Path $ProjectRoot "resources\TeleportLocations.json") $ResourceDirectory
    foreach ($Name in @('LICENSE', 'THIRD_PARTY_NOTICES.md')) {
        Copy-Item (Join-Path $ProjectRoot $Name) $StageDirectory
    }
    $WindowsReadme = Join-Path $PSScriptRoot "windows\README-PREVIEW.md"
    if (Test-Path $WindowsReadme) { Copy-Item $WindowsReadme (Join-Path $StageDirectory "README-Windows.md") }

    $TargetInfoText = & $SwiftCompiler -print-target-info -target x86_64-unknown-windows-msvc
    if ($LASTEXITCODE -ne 0) { throw "Could not obtain Swift runtime paths." }
    $TargetInfo = ($TargetInfoText -join "`n") | ConvertFrom-Json
    $RuntimeDirectories = @($TargetInfo.paths.runtimeLibraryPaths) + @($SwiftBin)
    if ($env:SDKROOT) { $RuntimeDirectories += @((Join-Path $env:SDKROOT 'usr\bin'), (Join-Path $env:SDKROOT 'usr\lib\swift')) }
    # Foundation/Dispatch runtime locations differ between Swift toolchains.
    $RuntimeDirectories += @((Join-Path $ToolchainRoot 'usr\lib\swift\windows'))
    if ($env:VCToolsRedistDir) {
        $RuntimeDirectories += @(Join-Path $env:VCToolsRedistDir 'x64\Microsoft.VC143.CRT')
    }
    $PackageArguments = @((Join-Path $PSScriptRoot 'windows\package_runtime.py'), '--executable', $ExePath, '--output', $StageDirectory)
    foreach ($Directory in ($RuntimeDirectories | Select-Object -Unique)) {
        if ($Directory -and (Test-Path $Directory)) { $PackageArguments += @('--runtime-root', $Directory) }
    }
    Invoke-Checked (Get-Command python.exe -ErrorAction Stop).Source $PackageArguments

    # Preserve the Swift runtime's Apache-2.0 license and runtime exception.
    $LicenseDirectory = Join-Path $StageDirectory 'licenses'
    New-Item -ItemType Directory -Path $LicenseDirectory -Force | Out-Null
    Invoke-WebRequest -Uri 'https://raw.githubusercontent.com/swiftlang/swift/swift-6.4.3-RELEASE/LICENSE.txt' -OutFile (Join-Path $LicenseDirectory 'Swift.txt')
    @'
This experimental Windows package includes the Swift runtime and related runtime libraries.
Swift: https://github.com/swiftlang/swift — Apache License 2.0 with Runtime Library Exception (see licenses/Swift.txt).
Foundation: https://github.com/swiftlang/swift-corelibs-foundation — Apache License 2.0 with Runtime Library Exception.
Dispatch: https://github.com/swiftlang/swift-corelibs-libdispatch — Apache License 2.0 with Runtime Library Exception.
ICU, when included: https://github.com/unicode-org/icu — Unicode/ICU licenses.
Microsoft Visual C++ runtime DLLs, when included, are Microsoft redistributable runtime components.
H-WoW's WTFPL applies to original project contributions, not to these runtime components.
runtime-manifest.json lists the exact bundled DLL files and hashes.
'@ | Set-Content -Path (Join-Path $StageDirectory 'RUNTIME_NOTICES.txt') -Encoding utf8
    if ((Get-Content (Join-Path $StageDirectory 'runtime-manifest.json') -Raw) -match 'icu') {
        Invoke-WebRequest -Uri 'https://raw.githubusercontent.com/unicode-org/icu/main/LICENSE' -OutFile (Join-Path $LicenseDirectory 'ICU.txt')
    }

    $SwiftVersion = (& $SwiftCompiler --version) -join "`n"
    $Revision = 'unknown'
    if (Get-Command git.exe -ErrorAction SilentlyContinue) {
        $RevisionOutput = & git.exe -C $ProjectRoot rev-parse HEAD
        if ($LASTEXITCODE -eq 0) { $Revision = $RevisionOutput.Trim() }
    }
    @{ platform='Windows'; architecture='x86_64'; app_version='0.10.0'; channel='release-candidate'; experimental_writes=[bool]$ExperimentalWrites; source_revision=$Revision; swift_version=$SwiftVersion } |
        ConvertTo-Json | Set-Content (Join-Path $StageDirectory 'build-metadata.json') -Encoding utf8

    # The distributable is one native bootstrap with a compressed embedded CAB.
    # DLLs/resources/licenses stay private in a verified versioned user cache.
    # Personal teleport overlays live in APPDATA/H-WoW, independently of it.
    $SingleWork = Join-Path $BuildDirectory 'single'
    Invoke-Checked (Get-Command python.exe -ErrorAction Stop).Source @(
        (Join-Path $PSScriptRoot 'windows\package_single_exe.py'), '--directory', $StageDirectory, '--work', $SingleWork)
    Push-Location $SingleWork
    try {
        Invoke-Checked (Get-Command rc.exe -ErrorAction Stop).Source @('/nologo', '/fo', 'payload.res', 'payload.rc')
    } finally { Pop-Location }
    $SingleDirectory = Join-Path (Split-Path $OutputDirectory -Parent) 'H-WoW-Windows-x64-single'
    New-Item -ItemType Directory -Path $SingleDirectory -Force | Out-Null
    $SingleExe = Join-Path $SingleDirectory 'H-WoW-Windows-x64.exe'
    Invoke-Checked $ClangCompiler @('--target=x86_64-pc-windows-msvc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
        '-DUNICODE', '-D_UNICODE', '-D_WIN32_WINNT=0x0A00', '-D_CRT_SECURE_NO_WARNINGS',
        '-fms-runtime-lib=static', '-I', $SingleWork, (Join-Path $PSScriptRoot 'windows\single_exe_launcher.c'),
        (Join-Path $SingleWork 'payload.res'), '-o', $SingleExe, '-Wl,/SUBSYSTEM:WINDOWS', '-Wl,/ENTRY:wWinMainCRTStartup',
        '-lcabinet', '-lbcrypt', '-lshell32', '-lole32', '-luuid', '-luser32')
    Invoke-Checked (Get-Command mt.exe -ErrorAction Stop).Source @('-nologo', '-manifest', $ManifestPath, "-outputresource:$SingleExe;#1")
    Copy-Item (Join-Path $SingleWork 'single-exe-manifest.json') $SingleDirectory -Force
    Write-Host "Built single-file application: $SingleExe"

    if (Test-Path $OutputDirectory) {
        if (-not (Test-Path (Join-Path $OutputDirectory '.hwow-build-output'))) {
            if (Get-ChildItem -Path $OutputDirectory -Force | Select-Object -First 1) {
                throw "Output directory is nonempty and was not created by this build script: $OutputDirectory"
            }
        } else {
            Remove-Item $OutputDirectory -Recurse -Force
        }
    }
    New-Item -ItemType Directory -Path $OutputDirectory -Force | Out-Null
    Copy-Item (Join-Path $StageDirectory '*') $OutputDirectory -Recurse -Force
    'H-WoW generated build output' | Set-Content (Join-Path $OutputDirectory '.hwow-build-output') -Encoding ascii
    Write-Host "Built: $(Join-Path $OutputDirectory 'HWoW.exe')"
} finally {
    if (Test-Path $BuildDirectory) { Remove-Item $BuildDirectory -Recurse -Force }
}
