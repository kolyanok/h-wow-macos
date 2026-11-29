param(
    [Parameter(Mandatory=$true)][string]$Executable,
    [Parameter(Mandatory=$true)][string]$Manifest
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$Executable = [IO.Path]::GetFullPath($Executable)
$Payload = Get-Content $Manifest -Raw | ConvertFrom-Json
$Cache = Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) ("H-WoW\runtime\" + $Payload.cabinet_sha256)
$TestRoot = Join-Path ([IO.Path]::GetTempPath()) ('hwow-single-Юникод-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $TestRoot -Force | Out-Null
$Single = Join-Path $TestRoot 'H-WoW single.exe'
Copy-Item $Executable $Single
if (@(Get-ChildItem $TestRoot -File).Count -ne 1) { throw 'The test directory must contain only one EXE.' }
$OriginalPath = $env:Path
$env:Path = "$env:SystemRoot\System32;$env:SystemRoot;$env:SystemRoot\System32\Wbem"
function Wait-Checked($Process, [string]$Context, [string]$OutputLog = "", [string]$ErrorLog = "") {
    if (-not $Process.WaitForExit(60000)) { $Process.Kill(); throw "Single EXE timed out: $Context" }
    $Process.Refresh()
    foreach ($Log in @($OutputLog, $ErrorLog)) {
        if ($Log -and (Test-Path $Log)) { $Text = Get-Content $Log -Raw; if ($Text) { Write-Host $Text } }
    }
    if ($Process.ExitCode -ne 0) { throw "Single EXE failed ($Context): $($Process.ExitCode)" }
}
function Verify-Cache {
    foreach ($File in $Payload.files) {
        $Path = Join-Path $Cache $File.path
        if (-not (Test-Path $Path -PathType Leaf)) { throw "Missing embedded file: $($File.path)" }
        if ((Get-Item $Path).Length -ne $File.bytes -or (Get-FileHash $Path -Algorithm SHA256).Hash.ToLowerInvariant() -ne $File.sha256) {
            throw "Embedded file differs from manifest: $($File.path)"
        }
    }
}
try {
    # This is a fresh CI payload-specific cache; no user catalog is touched.
    if (Test-Path $Cache) { Remove-Item $Cache -Recurse -Force }
    $Processes = @()
    1..3 | ForEach-Object {
        $Processes += Start-Process -FilePath $Single -ArgumentList '--bootstrap-verify' -WorkingDirectory $TestRoot -PassThru
    }
    foreach ($Process in $Processes) { Wait-Checked $Process 'concurrent cold extraction' }
    Verify-Cache
    Write-Host 'Single EXE concurrent cold extraction and hash verification: passed'

    # CMD redirection and quoted invocations may preserve trailing spaces in
    # wWinMain's raw arguments. Detect the verifier by parsed argument token.
    $Process = Start-Process -FilePath $Single -ArgumentList '"--bootstrap-verify"   ' -WorkingDirectory $TestRoot -PassThru
    Wait-Checked $Process 'quoted bootstrap token with trailing whitespace'
    Write-Host 'Single EXE quoted/trailing-whitespace bootstrap argument: passed'

    # An otherwise-correct cache must still reject an extra DLL sidecar.
    'unexpected DLL fixture' | Set-Content (Join-Path $Cache 'unexpected.dll')
    $Process = Start-Process -FilePath $Single -ArgumentList '--bootstrap-verify' -WorkingDirectory $TestRoot -PassThru
    Wait-Checked $Process 'unexpected cache sidecar'
    Verify-Cache
    if (Test-Path (Join-Path $Cache 'unexpected.dll')) { throw 'Unexpected cache sidecar was not removed.' }
    Write-Host 'Single EXE unexpected sidecar rejection: passed'

    # Interrupted staging must be ignored/cleaned, and a damaged cache repaired.
    $Abandoned = $Cache + '.partial.abandoned'
    New-Item -ItemType Directory $Abandoned -Force | Out-Null
    'incomplete' | Set-Content (Join-Path $Abandoned 'unfinished.txt')
    'damaged cache fixture' | Set-Content (Join-Path $Cache 'resources\TeleportLocations.json')
    $Process = Start-Process -FilePath $Single -ArgumentList '--bootstrap-verify' -WorkingDirectory $TestRoot -PassThru
    Wait-Checked $Process 'repair and abandoned extraction'
    Verify-Cache
    if (Test-Path $Abandoned) { throw 'Abandoned extraction was not cleaned.' }
    Write-Host 'Single EXE interrupted extraction cleanup and damaged-cache repair: passed'

    $Labels = @('connected discovery-refused status', 'connected Unicode status', 'read-only profile Unicode status',
        'experimental capability and position-token gates', 'current-map scope and filter intersection',
        'saved-slot continuity after confirmed teleport', 'persistent destination editor', 'transition recovery controls')
    foreach ($Language in @('en', 'ru')) {
        $OutputLog = Join-Path $TestRoot "ui-$Language.stdout.log"
        $ErrorLog = Join-Path $TestRoot "ui-$Language.stderr.log"
        $Process = Start-Process -FilePath $Single -ArgumentList @('--smoke-ui-states', '--language', $Language) `
            -WorkingDirectory $TestRoot -RedirectStandardOutput $OutputLog -RedirectStandardError $ErrorLog -PassThru
        Wait-Checked $Process "UI states $Language" $OutputLog $ErrorLog
        $OutputText = Get-Content $OutputLog -Raw
        $ErrorText = Get-Content $ErrorLog -Raw
        foreach ($Label in $Labels) {
            if (-not $OutputText -or -not $OutputText.Contains("UI regression $Label [$Language]: passed")) {
                throw "Missing single EXE UI confirmation ($Label, $Language)."
            }
        }
    }
    Write-Host 'Single EXE isolated Unicode-path launch, argument/exit forwarding and EN/RU UI checks: passed'
} finally {
    $env:Path = $OriginalPath
    if (Test-Path $TestRoot) { Remove-Item $TestRoot -Recurse -Force }
}
