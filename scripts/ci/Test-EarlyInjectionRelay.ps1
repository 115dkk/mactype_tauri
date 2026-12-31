[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidateSet('Win32', 'x64')]
    [string] $Architecture,

    [Parameter(Mandatory = $true)]
    [string] $BuildRoot,

    [Parameter(Mandatory = $true)]
    [string] $OpenCoreRoot,

    [Parameter(Mandatory = $true)]
    [string] $Profile,

    [Parameter(Mandatory = $true)]
    [string] $OutputRoot,

    [switch] $CrossArchitecture
)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true

$resolvedBuildRoot = (Resolve-Path -LiteralPath $BuildRoot).Path
$resolvedCoreRoot = (Resolve-Path -LiteralPath $OpenCoreRoot).Path
$resolvedProfile = (Resolve-Path -LiteralPath $Profile).Path
$fullOutputRoot = [System.IO.Path]::GetFullPath($OutputRoot)
if (Test-Path -LiteralPath $fullOutputRoot) {
    throw "Early-injection evidence root already exists: $fullOutputRoot"
}

$suffix = if ($Architecture -eq 'x64') { '64' } else { '32' }
$coreName = if ($Architecture -eq 'x64') { 'MacType64.dll' } else { 'MacType.dll' }
$probe = Join-Path $resolvedBuildRoot "$Architecture\Release\probe-spawn-tree$suffix.exe"
$policyProbe = Join-Path $resolvedBuildRoot "$Architecture\Release\relay-policy-probe$suffix.exe"
$policyGuiChild = Join-Path $resolvedBuildRoot "$Architecture\Release\relay-policy-gui-child$suffix.exe"
if ($CrossArchitecture -and $Architecture -ne 'x64') {
    throw 'Cross-architecture relay evidence must start from the x64 probe.'
}
$childProbe = Join-Path $resolvedBuildRoot 'Win32\Release\probe-spawn-tree32.exe'
$packageNames = if ($CrossArchitecture) {
    @('MacType.dll', 'MacType64.dll')
} else {
    @($coreName)
}
$requiredInputs = @($probe, $policyProbe, $policyGuiChild) + @($packageNames | ForEach-Object {
    Join-Path $resolvedCoreRoot $_
})
if ($CrossArchitecture) {
    $requiredInputs += $childProbe
}
foreach ($required in $requiredInputs) {
    if (-not (Test-Path -LiteralPath $required -PathType Leaf)) {
        throw "Required early-injection input is missing: $required"
    }
}

$runtime = Join-Path $fullOutputRoot 'runtime'
$results = Join-Path $fullOutputRoot 'results'
New-Item -ItemType Directory -Path $runtime, $results | Out-Null
$stagedCore = Join-Path $runtime $coreName
foreach ($packageName in $packageNames) {
    Copy-Item -LiteralPath (Join-Path $resolvedCoreRoot $packageName) `
        -Destination (Join-Path $runtime $packageName)
}
Copy-Item -LiteralPath $resolvedProfile -Destination (Join-Path $runtime 'MacType.ini')

$manifest = Join-Path $results 'tree.json'
$probeArguments = @('--out', $manifest, '--wait-ms', '50', '--preload-mactype', $stagedCore)
if ($CrossArchitecture) {
    $probeArguments += @('--child-exe', $childProbe, '--grandchild-exe', $probe)
}
& $probe @probeArguments
if ($LASTEXITCODE -ne 0) {
    throw "Early-injection spawn tree failed for $Architecture with exit code $LASTEXITCODE"
}

$tree = Get-Content -LiteralPath $manifest -Raw | ConvertFrom-Json
if (-not $tree.childLaunched -or $tree.childExitCode -ne 0 -or $tree.nodes.Count -ne 3) {
    throw "Early-injection spawn tree was incomplete for $Architecture"
}

foreach ($node in $tree.nodes) {
    if (-not $node.present) {
        throw "Early-injection node artifact is missing for $Architecture`: $($node.role)"
    }
    $observation = Get-Content -LiteralPath $node.artifact -Raw | ConvertFrom-Json
    $expectedArchitecture = if ($CrossArchitecture -and $node.role -eq 'child') {
        'x86'
    } elseif ($Architecture -eq 'x64') {
        'x64'
    } else {
        'x86'
    }
    $expectedNodeCore = if ($expectedArchitecture -eq 'x64') {
        'MacType64.dll'
    } else {
        'MacType.dll'
    }
    $expectedCorePath = [System.IO.Path]::GetFullPath((Join-Path $runtime $expectedNodeCore))
    if ($observation.architecture -ne $expectedArchitecture) {
        throw "Early-injection node architecture mismatch for $($node.role)"
    }
    if (-not $observation.mactypeModuleLoaded) {
        throw "MacType was not present at observation time in $($node.role)"
    }
    if (-not [System.IO.Path]::GetFullPath($observation.mactypeModulePath).Equals(
        $expectedCorePath, [StringComparison]::OrdinalIgnoreCase)) {
        throw "Unexpected MacType generation in $($node.role): $($observation.mactypeModulePath)"
    }
}

$serviceRoot = Join-Path $fullOutputRoot 'service'
$currentVersion = '0.2.0+relay-current'
$currentRuntime = Join-Path $serviceRoot "bin\$currentVersion"
$retiredRuntime = Join-Path $serviceRoot 'bin\retired'
New-Item -ItemType Directory -Path $currentRuntime, $retiredRuntime | Out-Null
foreach ($packageName in $packageNames) {
    $sourcePackage = Join-Path $resolvedCoreRoot $packageName
    Copy-Item -LiteralPath $sourcePackage `
        -Destination (Join-Path $currentRuntime $packageName)
    Copy-Item -LiteralPath $sourcePackage `
        -Destination (Join-Path $retiredRuntime $packageName)
}
Copy-Item -LiteralPath $resolvedProfile `
    -Destination (Join-Path $currentRuntime 'MacType.ini')
$currentPointer = Join-Path $serviceRoot 'current.json'
$currentPointerContent = '{"schema":1,"version":"' + $currentVersion + '"}'
[IO.File]::WriteAllText(
    $currentPointer,
    $currentPointerContent,
    [Text.UTF8Encoding]::new($false)
)
$retiredProfile = Join-Path $retiredRuntime 'MacType.ini'
Copy-Item -LiteralPath $resolvedProfile -Destination $retiredProfile
$retiredCore = Join-Path $retiredRuntime $coreName
$retiredManifest = Join-Path $results 'retired-tree.json'
$retiredArguments = @(
    '--out', $retiredManifest,
    '--wait-ms', '50',
    '--preload-mactype', $retiredCore,
    '--retire-profile-before-child', $retiredProfile
)
if ($CrossArchitecture) {
    $retiredArguments += @(
        '--child-exe', $childProbe,
        '--grandchild-exe', $probe
    )
}
& $probe @retiredArguments
if ($LASTEXITCODE -ne 0) {
    throw "Retired-generation child relay failed for $Architecture with exit code $LASTEXITCODE"
}
if (Test-Path -LiteralPath $retiredProfile) {
    throw "Retired-generation fixture did not remove its profile for $Architecture"
}
$retiredTree = Get-Content -LiteralPath $retiredManifest -Raw | ConvertFrom-Json
if (-not $retiredTree.childLaunched -or $retiredTree.childExitCode -ne 0 -or
    $retiredTree.nodes.Count -ne 3) {
    throw "Retired-generation child tree was incomplete for $Architecture"
}
foreach ($node in $retiredTree.nodes) {
    if (-not $node.present) {
        throw "Retired-generation node artifact is missing for $Architecture`: $($node.role)"
    }
    $observation = Get-Content -LiteralPath $node.artifact -Raw | ConvertFrom-Json
    if (-not $observation.mactypeModuleLoaded) {
        throw "Retired-generation $($node.role) did not load MacType for $Architecture"
    }
    if ($node.role -eq 'parent') {
        $expectedModulePath = $retiredCore
    } else {
        $expectedArchitecture = if ($CrossArchitecture -and $node.role -eq 'child') {
            'x86'
        } elseif ($Architecture -eq 'x64') {
            'x64'
        } else {
            'x86'
        }
        $expectedCurrentCore = if ($expectedArchitecture -eq 'x64') {
            'MacType64.dll'
        } else {
            'MacType.dll'
        }
        $expectedModulePath = Join-Path $currentRuntime $expectedCurrentCore
    }
    if (-not [System.IO.Path]::GetFullPath($observation.mactypeModulePath).Equals(
        [System.IO.Path]::GetFullPath($expectedModulePath),
        [StringComparison]::OrdinalIgnoreCase)) {
        throw "Retired-generation $($node.role) loaded the wrong module for $Architecture`: $($observation.mactypeModulePath)"
    }
}

& $policyProbe '--control-center-service-broker' $stagedCore
if ($LASTEXITCODE -ne 0) {
    throw "The relay claimed a child of the Control Center service broker for $Architecture (exit code $LASTEXITCODE)."
}
& $policyProbe $stagedCore '--control-center-service-broker'
if ($LASTEXITCODE -ne 0) {
    throw "The broker switch in another argument stopped the relay for $Architecture (exit code $LASTEXITCODE)."
}
& $policyProbe $stagedCore
if ($LASTEXITCODE -ne 0) {
    throw "PID-local mitigation or detached-child relay contract failed for $Architecture with exit code $LASTEXITCODE"
}

$consoleRuntime = Join-Path $fullOutputRoot 'console-skip-runtime'
New-Item -ItemType Directory -Path $consoleRuntime | Out-Null
foreach ($packageName in $packageNames) {
    Copy-Item -LiteralPath (Join-Path $resolvedCoreRoot $packageName) `
        -Destination (Join-Path $consoleRuntime $packageName)
}
$consoleProfile = [IO.File]::ReadAllText($resolvedProfile)
if ([regex]::Matches(
        $consoleProfile,
        '(?m)^SkipConsoleProcesses=0\r?$'
    ).Count -ne 1) {
    throw 'Console relay fixture requires exactly one SkipConsoleProcesses=0 default.'
}
$consoleProfile = $consoleProfile.Replace(
    'SkipConsoleProcesses=0',
    'SkipConsoleProcesses=1'
)
if ($consoleProfile -notmatch '(?m)^SkipConsoleProcesses=1\r?$') {
    throw 'Console relay fixture did not enable SkipConsoleProcesses.'
}
[IO.File]::WriteAllText(
    (Join-Path $consoleRuntime 'MacType.ini'),
    $consoleProfile,
    [Text.UTF8Encoding]::new($false)
)
$consoleCore = Join-Path $consoleRuntime $coreName
& $policyProbe $consoleCore '--expect-console-skip'
if ($LASTEXITCODE -ne 0) {
    throw "Console child relay was not quietly skipped for $Architecture with exit code $LASTEXITCODE"
}

$privateRuntime = Join-Path $fullOutputRoot 'private-freetype-runtime'
New-Item -ItemType Directory -Path $privateRuntime | Out-Null
foreach ($packageName in $packageNames) {
    Copy-Item -LiteralPath (Join-Path $resolvedCoreRoot $packageName) `
        -Destination (Join-Path $privateRuntime $packageName)
}
$privateProfile = [IO.File]::ReadAllText($resolvedProfile)
if ($privateProfile -notmatch '(?m)^SkipPrivateFreeType\s*=\s*0\s*$') {
    throw 'Private FreeType relay fixture requires the opt-in default setting.'
}
$privateProfile = [regex]::Replace(
    $privateProfile,
    '(?m)^SkipPrivateFreeType\s*=\s*0\s*$',
    'SkipPrivateFreeType=1'
)
[IO.File]::WriteAllText(
    (Join-Path $privateRuntime 'MacType.ini'),
    $privateProfile,
    [Text.UTF8Encoding]::new($false)
)
$privateCore = Join-Path $privateRuntime $coreName
& $policyProbe $privateCore '--expect-private-freetype-skip'
if ($LASTEXITCODE -ne 0) {
    throw "Private FreeType child relay was not quietly skipped for $Architecture with exit code $LASTEXITCODE"
}

$unityRuntime = Join-Path $fullOutputRoot 'unity-private-freetype-runtime'
$unityTarget = Join-Path $fullOutputRoot 'unity-private-freetype-target'
New-Item -ItemType Directory -Path $unityRuntime, $unityTarget | Out-Null
foreach ($packageName in $packageNames) {
    Copy-Item -LiteralPath (Join-Path $resolvedCoreRoot $packageName) `
        -Destination (Join-Path $unityRuntime $packageName)
}
$unityProfile = [regex]::Replace(
    $privateProfile,
    '(?m)^UnityFontHook\s*=\s*0\s*$',
    'UnityFontHook=2'
)
if ($unityProfile -ceq $privateProfile) {
    throw 'Unity private FreeType relay fixture requires the off-by-default Unity setting.'
}
[IO.File]::WriteAllText(
    (Join-Path $unityRuntime 'MacType.ini'),
    $unityProfile,
    [Text.UTF8Encoding]::new($false)
)
$unityPolicyProbe = Join-Path $unityTarget ([IO.Path]::GetFileName($policyProbe))
Copy-Item -LiteralPath $policyProbe -Destination $unityPolicyProbe
Copy-Item -LiteralPath $policyGuiChild -Destination (Join-Path $unityTarget ([IO.Path]::GetFileName($policyGuiChild)))
[IO.File]::WriteAllBytes(
    (Join-Path $unityTarget 'UnityPlayer.dll'),
    [Text.Encoding]::ASCII.GetBytes('Unity fixture')
)
& $unityPolicyProbe (Join-Path $unityRuntime $coreName)
if ($LASTEXITCODE -ne 0) {
    throw "Private FreeType avoidance disabled the Unity child hook for $Architecture with exit code $LASTEXITCODE"
}

$relayKind = if ($CrossArchitecture) { 'x64/x86 mixed' } else { $Architecture }
Write-Host "Early child relay loaded the current generation from a retired parent in the $relayKind tree and quietly skipped explicitly blocked, console, or private-FreeType processes."
