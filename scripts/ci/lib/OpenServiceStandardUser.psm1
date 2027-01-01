Set-StrictMode -Version Latest

$script:ReplyTimeoutMilliseconds = 60000
$script:ExitTimeoutMilliseconds = 10000

# CreateProcessWithLogonW accepts only 1024 command-line characters, so the
# script arrives on standard input.
$script:Bootstrap = '& ([scriptblock]::Create([Text.Encoding]::UTF8.GetString(' +
    '[Convert]::FromBase64String([Console]::In.ReadLine()))))'

# Answers one line per command line until standard input closes. Names it holds
# stay held until the process ends.
$script:StandardUserScript = @'
$ErrorActionPreference = 'Stop'
function Open-Pipe([string] $Name) {
    $client = [IO.Pipes.NamedPipeClientStream]::new('.', $Name, [IO.Pipes.PipeDirection]::In)
    try { $client.Connect(5000) } catch { $client.Dispose(); throw }
    return $client
}
$held = @()
while ($null -ne ($line = [Console]::In.ReadLine())) {
    $command, $name = $line -split ' ', 2
    $reply = try {
        switch ($command) {
            'whoami' {
                $principal = [Security.Principal.WindowsPrincipal]::new(
                    [Security.Principal.WindowsIdentity]::GetCurrent())
                if ($principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) { 'administrator' }
                else { 'standard' }
            }
            'hold-mutex' { $held += [Threading.Mutex]::new($false, $name); 'holding' }
            'hold-pipe' {
                $held += [IO.Pipes.NamedPipeServerStream]::new($name, [IO.Pipes.PipeDirection]::Out, 1)
                'holding'
            }
            'open' {
                try { (Open-Pipe $name).Dispose(); 'opened' }
                catch [UnauthorizedAccessException] { 'refused' }
            }
            'read' {
                # The service drops a client as soon as its report is written,
                # also one that was scheduled too late to read it.
                $report = $null
                for ($attempt = 0; -not $report -and $attempt -lt 100; $attempt++) {
                    $client = Open-Pipe $name
                    try { $report = [IO.StreamReader]::new($client).ReadLine() } catch [IO.IOException] { }
                    finally { $client.Dispose() }
                }
                if (-not $report) { throw 'the pipe delivered no report' }
                $report
            }
            'loop' {
                [Console]::Out.WriteLine('looping')
                while ($true) {
                    try { $client = Open-Pipe $name; [void] $client.ReadByte(); $client.Dispose() } catch { }
                }
            }
            default { throw "unknown command $command" }
        }
    } catch { "failed: $($_.Exception.Message)" }
    [Console]::Out.WriteLine($reply)
}
'@

function Start-OpenServiceStandardUser {
    [CmdletBinding()]
    param()

    $suffix = [Convert]::ToHexString([Security.Cryptography.RandomNumberGenerator]::GetBytes(5))
    $userName = "mtci$suffix"
    $password = 'Mt1!' + [Convert]::ToHexString(
        [Security.Cryptography.RandomNumberGenerator]::GetBytes(5)).ToLowerInvariant()
    & net.exe user $userName $password /add | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "Could not create the standard test user $userName." }

    $user = [pscustomobject]@{ Name = $userName; Process = $null }
    try {
        $start = [Diagnostics.ProcessStartInfo]::new()
        $start.FileName = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
        foreach ($argument in @('-NoLogo', '-NoProfile', '-NonInteractive', '-InputFormat', 'None', '-Command', $script:Bootstrap)) {
            $start.ArgumentList.Add($argument)
        }
        $start.Domain = $env:COMPUTERNAME
        $start.UserName = $userName
        $start.Password = ConvertTo-SecureString $password -AsPlainText -Force
        # The runner's own working and temporary directories are closed to this user.
        $start.WorkingDirectory = $env:SystemRoot
        $start.Environment['TEMP'] = Join-Path $env:SystemRoot 'Temp'
        $start.Environment['TMP'] = Join-Path $env:SystemRoot 'Temp'
        $start.UseShellExecute = $false
        $start.CreateNoWindow = $true
        $start.RedirectStandardInput = $true
        $start.RedirectStandardOutput = $true
        $user.Process = [Diagnostics.Process]::Start($start)
        $user.Process.StandardInput.WriteLine(
            [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes($script:StandardUserScript)))
        Invoke-OpenServiceStandardUser -User $user -Command 'whoami' -Expect 'standard'
    } catch {
        Stop-OpenServiceStandardUser -User $user
        throw
    }
    return $user
}

function Invoke-OpenServiceStandardUser {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)] [pscustomobject] $User,
        [Parameter(Mandatory)] [string] $Command,
        [string] $Expect
    )

    $User.Process.StandardInput.WriteLine($Command)
    $reply = $User.Process.StandardOutput.ReadLineAsync()
    if (-not $reply.Wait($script:ReplyTimeoutMilliseconds)) {
        throw "The standard user process did not answer '$Command'."
    }
    if (-not $Expect) { return $reply.Result }
    if ($reply.Result -cne $Expect) {
        throw "The standard user process answered '$Command' with '$($reply.Result)' instead of '$Expect'."
    }
}

function Stop-OpenServiceStandardUser {
    [CmdletBinding()]
    param([Parameter(Mandatory)] [pscustomobject] $User)

    try {
        if ($User.Process) {
            $User.Process.Kill($true)
            if (-not $User.Process.WaitForExit($script:ExitTimeoutMilliseconds)) {
                throw "The standard user process $($User.Process.Id) did not exit."
            }
            $User.Process.Dispose()
        }
    } finally {
        & net.exe user $User.Name /delete | Out-Null
    }
}

Export-ModuleMember -Function @(
    'Start-OpenServiceStandardUser',
    'Invoke-OpenServiceStandardUser',
    'Stop-OpenServiceStandardUser'
)
