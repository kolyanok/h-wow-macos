param(
    [string]$BuildDirectory = "",
    [switch]$ExperimentalWrites
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
& (Join-Path $PSScriptRoot 'build-windows.ps1') -PrepareEnvironmentOnly
if (-not $?) { throw 'Windows build environment initialization failed.' }

$OwnBuildDirectory = -not $BuildDirectory
if ($OwnBuildDirectory) {
    $BuildDirectory = Join-Path ([IO.Path]::GetTempPath()) ('hwow-windows-tests-' + [Guid]::NewGuid().ToString('N'))
}
New-Item -ItemType Directory -Path $BuildDirectory -Force | Out-Null
$ProjectRoot = Split-Path $PSScriptRoot -Parent
$SwiftCompiler = (Get-Command swiftc.exe -ErrorAction Stop).Source
$ClangCompiler = Join-Path (Split-Path $SwiftCompiler -Parent) 'clang.exe'
if (-not (Test-Path $ClangCompiler)) { $ClangCompiler = (Get-Command clang.exe -ErrorAction Stop).Source }

try {
    $FixtureSource = Join-Path $PSScriptRoot 'windows\backend-tests.c'
    if (-not (Test-Path $FixtureSource)) { throw 'Windows backend fixtures are missing.' }
    # Always protect the default read-only build. The opt-in package also tests
    # its compiled write capabilities against synthetic memory, never a game.
    $FixtureVariants = @('read-only')
    if ($ExperimentalWrites) { $FixtureVariants += 'experimental-writes' }
    foreach ($Variant in $FixtureVariants) {
        $FixtureExe = Join-Path $BuildDirectory "backend-tests-$Variant.exe"
        $CompilerArguments = @('--target=x86_64-pc-windows-msvc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
            '-DUNICODE', '-D_UNICODE', '-D_WIN32_WINNT=0x0A00', '-D_CRT_SECURE_NO_WARNINGS', $FixtureSource,
            '-o', $FixtureExe, '-lbcrypt', '-lversion', '-lpsapi', '-ladvapi32')
        if ($Variant -eq 'experimental-writes') { $CompilerArguments += '-DHW_WINDOWS_EXPERIMENTAL_WRITES=1' }
        & $ClangCompiler @CompilerArguments
        if ($LASTEXITCODE -ne 0) { throw "Windows backend fixtures did not compile ($Variant)." }
        & $FixtureExe
        if ($LASTEXITCODE -ne 0) { throw "Windows backend fixtures failed ($Variant)." }
        Write-Host "Windows backend fixtures passed ($Variant)."
    }

    & python.exe (Join-Path $ProjectRoot 'tests\check_catalog.py')
    if ($LASTEXITCODE -ne 0) { throw 'Bilingual catalog validation failed.' }

    $LocalizationExe = Join-Path $BuildDirectory 'localization-tests.exe'
    $PreferencesObject = Join-Path $BuildDirectory 'preferences_windows.obj'
    & $ClangCompiler --target=x86_64-pc-windows-msvc -std=c11 -O2 -Wall -Wextra -Werror `
        -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -D_CRT_SECURE_NO_WARNINGS -c `
        (Join-Path $PSScriptRoot 'windows\preferences_windows.c') -o $PreferencesObject
    if ($LASTEXITCODE -ne 0) { throw 'Windows preferences adapter did not compile.' }
    & $SwiftCompiler -swift-version 5 -module-cache-path (Join-Path $BuildDirectory 'swift-cache') `
        -import-objc-header (Join-Path $PSScriptRoot 'windows\WindowsBridge.h') `
        (Join-Path $PSScriptRoot 'Localization.swift') (Join-Path $ProjectRoot 'tests\LocalizationTests.swift') `
        $PreferencesObject -ladvapi32 -o $LocalizationExe
    if ($LASTEXITCODE -ne 0) { throw 'Localization tests did not compile.' }
    & $LocalizationExe
    if ($LASTEXITCODE -ne 0) { throw 'Localization tests failed.' }
    $CatalogExe = Join-Path $BuildDirectory 'catalog-tests.exe'
    & $SwiftCompiler -swift-version 5 -module-cache-path (Join-Path $BuildDirectory 'swift-cache') `
        -import-objc-header (Join-Path $PSScriptRoot 'windows\WindowsBridge.h') `
        (Join-Path $PSScriptRoot 'Localization.swift') (Join-Path $PSScriptRoot 'TeleportCatalog.swift') `
        (Join-Path $ProjectRoot 'tests\TeleportCatalogTests.swift') $PreferencesObject -ladvapi32 -o $CatalogExe
    if ($LASTEXITCODE -ne 0) { throw 'Catalog persistence tests did not compile.' }
    & $CatalogExe (Join-Path $ProjectRoot 'resources\TeleportLocations.json')
    if ($LASTEXITCODE -ne 0) { throw 'Catalog persistence tests failed.' }
    Write-Host 'Windows backend, localization, bilingual catalog and persistence tests passed.'

} finally {
    if ($OwnBuildDirectory -and (Test-Path $BuildDirectory)) { Remove-Item $BuildDirectory -Recurse -Force }
}
