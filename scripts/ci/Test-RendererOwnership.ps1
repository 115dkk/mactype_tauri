[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [ValidateSet('Win32', 'x64')]
    [string] $Architecture,

    [Parameter(Mandatory)]
    [string] $BuildRoot,

    [Parameter(Mandatory)]
    [string] $OpenCoreRoot,

    [switch] $Interactive
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'lib\ProbeDesktop.ps1')
if (-not $Interactive -and -not (Test-ProbeDesktopContext)) {
    exit (Invoke-ProbeDesktopScript -ScriptPath $PSCommandPath -Parameters $PSBoundParameters -TimeoutSeconds 600)
}
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$suffix = if ($Architecture -eq 'x64') { '64' } else { '32' }
$coreName = if ($Architecture -eq 'x64') { 'MacType64.dll' } else { 'MacType.dll' }
$probe = Join-Path ([IO.Path]::GetFullPath((Join-Path $root $BuildRoot))) "$Architecture\Release\renderer-ownership-probe$suffix.exe"
$sourceCore = Join-Path (Resolve-Path -LiteralPath $OpenCoreRoot).Path $coreName
foreach ($required in @($probe, $sourceCore)) {
    if (-not (Test-Path -LiteralPath $required -PathType Leaf)) {
        throw "Renderer ownership contract input is missing: $required"
    }
}

$testRoot = Join-Path $env:TEMP ('mactype-renderer-ownership-' + [Guid]::NewGuid().ToString('N'))
$ownerRoot = Join-Path $testRoot 'owner'
$yieldingRoot = Join-Path $testRoot 'yielding'
$ownerCore = Join-Path $ownerRoot $coreName
$yieldingCore = Join-Path $yieldingRoot $coreName
$previewedProfile = Join-Path $testRoot 'previewed.ini'
$plain = "[General]`r`nDirectWrite=0`r`nFontSubstitutes=0`r`nHookChildProcesses=0`r`n"
$substituting = "[General]`r`nDirectWrite=0`r`nFontSubstitutes=1`r`nHookChildProcesses=0`r`n[FontSubstitutes]`r`nArial=Courier New`r`n"

function Assert-OwnerRenders([string] $Case, [string] $YieldingProfile) {
    [IO.File]::WriteAllText((Join-Path $yieldingRoot 'MacType.ini'), $YieldingProfile)
    foreach ($order in @('owner-first', 'owner-last')) {
        & $probe $ownerCore $order $yieldingCore $previewedProfile
        if ($LASTEXITCODE -ne 0) {
            throw "A second renderer interfered with the owner in case '$Case', $order (probe exit $LASTEXITCODE)."
        }
    }
}

New-Item -ItemType Directory -Path $ownerRoot, $yieldingRoot | Out-Null
try {
    Copy-Item -LiteralPath $sourceCore -Destination $ownerCore
    Copy-Item -LiteralPath $sourceCore -Destination $yieldingCore
    [IO.File]::WriteAllText($previewedProfile, $substituting)
    [IO.File]::WriteAllText((Join-Path $ownerRoot 'MacType.ini'), $plain)

    Assert-OwnerRenders 'substituting profile' $substituting
    Assert-OwnerRenders 'profile that unloads the process' "${substituting}[UnloadDll]`r`nrenderer-ownership-probe$suffix.exe`r`n"

    foreach ($directory in @($ownerRoot, $yieldingRoot)) {
        [IO.File]::WriteAllText((Join-Path $directory 'MacType.ini'), $substituting)
    }
    & $probe $ownerCore both $yieldingCore
    if ($LASTEXITCODE -ne 0) {
        throw "Two active renderers do not coexist when both substitute fonts (probe exit $LASTEXITCODE)."
    }
} finally {
    Remove-Item -LiteralPath $testRoot -Recurse -Force
}

Write-Host "Renderer ownership contract passed for $Architecture."
