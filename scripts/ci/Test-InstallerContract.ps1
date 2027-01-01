[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$root = Join-Path $PSScriptRoot '../..'
function Source([string]$Path) {
    Get-Content -LiteralPath (Join-Path $root $Path) -Raw
}

function Captures([string]$Text, [string]$Pattern) {
    foreach ($match in [regex]::Matches($Text, $Pattern)) {
        $match.Groups[1].Value
    }
}

function Check-Names([string]$Label, [string[]]$Expected, [string[]]$Actual) {
    if (!$Actual) { throw "$Label missing: $($Expected -join ', ')" }
    $delta = Compare-Object -CaseSensitive -ReferenceObject $Expected -DifferenceObject $Actual
    if ($delta) {
        throw "$Label differs from shared/installer-contract.json: $($delta.InputObject -join ', ')"
    }
}

$contract = Source 'shared/installer-contract.json' | ConvertFrom-Json -AsHashtable
$output = (Source 'service-runtime/setup/src/windows/installer/output.rs').Replace('\"', '"')
$iss = Source 'installer/mactype-control-center.iss'
$paths = Source 'service-runtime/contract/src/paths.rs'
$manifest = Source 'service-runtime/contract/src/manifest.rs'
$deployment = Source 'service-runtime/setup/src/runtime_installer/deployment.rs'
$setup = Source 'service-runtime/setup/src/install_bootstrap.rs'
$preflight = Source 'service-runtime/setup/src/windows/installer/preflight.rs'
$capture = [regex]::Match($iss, '(?ms)^procedure CaptureBrokerOutput\b.*?^end;').Value

Check-Names 'Installer success key' $contract.successKey (
    Captures $capture "if\s+BrokerField\(S,\s*'([^']+)'\)\s*<>\s*'true'\s+then\s+Exit;"
)
foreach ($frame in $output -split '\r?\n' | Where-Object { $_ -match '"outcome"\s*:' }) {
    Check-Names 'Setup success key' $contract.successKey (Captures $frame '"([^"]+)"\s*:\s*true\b')
}
Check-Names 'Setup outcomes' $contract.outcomes (
    Captures $output '"outcome"\s*:\s*"([^"]+)"' | Sort-Object -CaseSensitive -Unique
)
Check-Names 'Setup blockers' $contract.reasons.Keys (Captures $output 'Self::(\w+)\s*=>\s*"[^"]+"')
foreach ($name in $contract.reasons.Keys) {
    Check-Names "Setup reason $name" $contract.reasons[$name] (Captures $output "Self::$name\s*=>\s*`"([^`"]+)`"")
}
Check-Names 'Installer outcomes' $contract.outcomes (Captures $capture "Outcome\s*=\s*'([^']+)'")
Check-Names 'Installer reasons' $contract.reasons.Values (Captures $capture "Reason\s*=\s*'([^']+)'")
Check-Names 'Installer token keys' @('outcome', 'reason') (Captures $capture "BrokerToken\(S, '([^']+)'\)")
if ($iss -match '"(?:outcome|reason)"\s*:' -or $output -match '"reason"\s*:\s*"(?!\{\}")') {
    throw 'Installer reasons must use the setup blocker mapping and installer token reader.'
}

$broker = Captures $setup '\.join\("([^"]+\.exe)"\)'
Check-Names 'Setup preflight executable' $broker (Captures $preflight '\.join\("([^"]+\.exe)"\)')
Check-Names 'Installed executable' $broker (Captures $iss "SetupBrokerRelativePath = 'service-runtime\\([^']+)'")
Check-Names 'Staged executable' $broker (Captures $iss "Broker := AddBackslash\(RuntimeRoot\) \+ '([^']+)'")
$setupFiles = @(
    $broker
    $payload = Captures $deployment 'root:\s*parent\.join\("([^"]+)"\)'
    $manifestName = Captures $deployment 'manifest_path = self.root\.join\("([^"]+)"\)'
    $files = Captures $deployment 'files_root = self.root\.join\("([^"]+)"\)'
    "$payload\$manifestName"
    $immutable = [regex]::Match($manifest, '(?s)pub const IMMUTABLE_RUNTIME_FILES:.*?=\s*\[(.*?)\];').Groups[1].Value
    if ($immutable -replace 'MachinePaths::\w+|[\s,]', '') { throw 'Unrecognized immutable runtime entry.' }
    foreach ($key in Captures $immutable 'MachinePaths::(\w+)') {
        $file = Captures $paths "pub const ${key}: &str = `"([^`"]+)`";"
        "$payload\$files\$file"
    }
)
Check-Names 'Setup files' $contract.payload $setupFiles
$installed = foreach ($line in $iss -split '\r?\n') {
    if ($line -match '^\s*Source: ".*(?:\{#ServiceRuntimeRoot\}|DestDir: "\{app\}\\service-runtime)') {
        if ($line -notmatch '^\s*Source: "\{#ServiceRuntimeRoot\}\\([^"]+)"; DestDir: "([^"]+)"; Flags: ignoreversion$') {
            throw "Unexpected service runtime source: $line"
        }
        $file = $Matches[1]
        $path = '{app}\service-runtime\' + $file
        $destination = $path.Substring(0, $path.LastIndexOf('\'))
        if ($Matches[2] -cne $destination) { throw "Unexpected install directory for $file" }
        $file
    }
}
Check-Names 'Installed files' $contract.payload $installed
Check-Names 'Staged files' $contract.payload (Captures $iss "Payload\.Add\('([^']+)'\)")
if (-not $iss.Contains('ExtractedCount <> Payload.Count') -or
    -not $iss.Contains('CopyBrokerFile(RuntimeRoot, Payload[I])') -or
    $iss -match "CopyBrokerFile\(RuntimeRoot,\s*'") {
    throw 'Extraction and copying must use the declared staging list.'
}
Write-Host 'Installer setup output and fixed payload contract passed.'
