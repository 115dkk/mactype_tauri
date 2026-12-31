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
$resolvedBuildRoot = [IO.Path]::GetFullPath((Join-Path $root $BuildRoot))
$resolvedOpenCore = (Resolve-Path -LiteralPath $OpenCoreRoot).Path
$suffix = if ($Architecture -eq 'x64') { '64' } else { '32' }
$coreName = if ($Architecture -eq 'x64') { 'MacType64.dll' } else { 'MacType.dll' }
$probe = Join-Path $resolvedBuildRoot "$Architecture\Release\renderer-profile-probe$suffix.exe"
$sourceCore = Join-Path $resolvedOpenCore $coreName
foreach ($required in @($probe, $sourceCore)) {
    if (-not (Test-Path -LiteralPath $required -PathType Leaf)) {
        throw "Renderer profile contract input is missing: $required"
    }
}

$testRoot = Join-Path $resolvedBuildRoot "renderer-profile-contract-$Architecture"
$runtimeCore = Join-Path $testRoot $coreName
$runtimeProfile = Join-Path $testRoot 'MacType.ini'
$selectedProfile = Join-Path $testRoot 'selected-profile.ini'
$yieldingRoot = "$testRoot-yielding"
$yieldingCore = Join-Path $yieldingRoot $coreName
$knownNames = @($coreName, 'MacType.ini', 'selected-profile.ini')

function Remove-TestRoot {
    foreach ($directory in @($testRoot, $yieldingRoot)) {
        if (-not (Test-Path -LiteralPath $directory)) { continue }
        $unexpected = @(Get-ChildItem -LiteralPath $directory -Force | Where-Object {
            $_.Name -notin $knownNames
        })
        if ($unexpected.Count -ne 0) {
            throw "Refusing to clean renderer profile test directory with unexpected contents: $($unexpected.FullName -join ', ')"
        }
        foreach ($name in $knownNames) {
            $path = Join-Path $directory $name
            if (Test-Path -LiteralPath $path) {
                Remove-Item -LiteralPath $path -Force
            }
        }
        Remove-Item -LiteralPath $directory -Force
    }
}

function Assert-Rejected([string] $Case) {
    & $probe $runtimeCore reject
    if ($LASTEXITCODE -ne 0) {
        throw "Renderer accepted invalid profile case '$Case' (probe exit $LASTEXITCODE)."
    }
}

function Assert-Loaded([string] $Case) {
    & $probe $runtimeCore load
    if ($LASTEXITCODE -ne 0) {
        throw "Renderer rejected valid profile case '$Case' (probe exit $LASTEXITCODE)."
    }
}

function Assert-OwnerRenders([string] $Case) {
    foreach ($order in @('owner-first', 'owner-last')) {
        & $probe $runtimeCore $order $yieldingCore $selectedProfile
        if ($LASTEXITCODE -ne 0) {
            throw "A second renderer interfered with the owner in case '$Case', $order (probe exit $LASTEXITCODE)."
        }
    }
}

Remove-TestRoot
New-Item -ItemType Directory -Path $testRoot, $yieldingRoot | Out-Null
try {
    Copy-Item -LiteralPath $sourceCore -Destination $runtimeCore
    Copy-Item -LiteralPath $sourceCore -Destination $yieldingCore

    Assert-Rejected 'missing'

    [IO.File]::WriteAllText(
        $runtimeProfile,
        "[General]`r`nDirectWrite=0`r`nFontSubstitutes=0`r`nHookChildProcesses=0`r`n"
    )
    Assert-Loaded 'minimal General profile'

    [IO.File]::WriteAllBytes($runtimeProfile, [byte[]]::new(0))
    Assert-Rejected 'empty'

    [IO.File]::WriteAllText($runtimeProfile, "[Broken]`r`nValue=1`r`n")
    Assert-Rejected 'missing General section'

    [IO.File]::WriteAllText(
        $runtimeProfile,
        "[General]`r`nAlternativeFile=missing-profile.ini`r`n"
    )
    Assert-Rejected 'missing selected profile'

    [IO.File]::WriteAllText(
        $selectedProfile,
        "[General]`r`nDirectWrite=0`r`nFontSubstitutes=0`r`nHookChildProcesses=0`r`n"
    )
    [IO.File]::WriteAllText(
        $runtimeProfile,
        "[General]`r`nAlternativeFile=selected-profile.ini`r`n"
    )
    Assert-Loaded 'stable selected profile'

    $plain = "[General]`r`nDirectWrite=0`r`nFontSubstitutes=0`r`nHookChildProcesses=0`r`n"
    $substituting = "[General]`r`nDirectWrite=0`r`nFontSubstitutes=1`r`nHookChildProcesses=0`r`n[FontSubstitutes]`r`nArial=Courier New`r`n"
    $yieldingProfile = Join-Path $yieldingRoot 'MacType.ini'
    [IO.File]::WriteAllText($runtimeProfile, $plain)
    [IO.File]::WriteAllText($selectedProfile, $substituting)
    [IO.File]::WriteAllText($yieldingProfile, $substituting)
    Assert-OwnerRenders 'substituting profile'
    [IO.File]::WriteAllText(
        $yieldingProfile,
        "${substituting}[UnloadDll]`r`nrenderer-profile-probe$suffix.exe`r`n"
    )
    Assert-OwnerRenders 'profile that unloads the process'

    [IO.File]::WriteAllText($runtimeProfile, $substituting)
    [IO.File]::WriteAllText($yieldingProfile, $substituting)
    & $probe $runtimeCore both $yieldingCore
    if ($LASTEXITCODE -ne 0) {
        throw "Two active renderers do not coexist when both substitute fonts (probe exit $LASTEXITCODE)."
    }

    $oversized = [IO.File]::Open($runtimeProfile, [IO.FileMode]::Create, [IO.FileAccess]::Write)
    try { $oversized.SetLength(4MB + 1) } finally { $oversized.Dispose() }
    Assert-Rejected 'oversized'
} finally {
    Remove-TestRoot
}

Write-Host "Renderer profile fail-closed contract passed for $Architecture."
