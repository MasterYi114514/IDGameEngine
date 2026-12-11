## T145 supplementary session: second temporary KB (kb-02) for the read/write negative paths that the
## first session did not cover. Appends to the same commands.log; does NOT reset it.
param(
    [string]$EvidenceRoot = 'F:\IDGameEngine\Benchmark\build\knowbe-cli-e2e\T145',
    [string]$FixtureRoot  = 'F:\IDGameEngine\Benchmark\fixtures\knowbe-cli-e2e',
    [string]$KnowbeBin    = 'F:\Knowbe\bin\mingw\x64\debug',
    [string]$KnowbeRoot   = 'F:\Knowbe',
    [int]$CaseTimeoutMs   = 60000
)

$ErrorActionPreference = 'Stop'

$script:LogPath     = Join-Path $EvidenceRoot 'commands.log'
$script:ResponseDir = Join-Path $EvidenceRoot 'responses'
$script:RequestDir  = Join-Path $EvidenceRoot 'requests'
$script:Kb          = Join-Path $EvidenceRoot 'kb-02'
$script:CliExe      = Join-Path $KnowbeBin 'knowbe.exe'
$script:ServiceExe  = Join-Path $KnowbeBin 'knowbe-service.exe'
$script:CheckPath   = Join-Path $EvidenceRoot 'kb-snapshot-checkpoints.txt'
$script:Results     = New-Object System.Collections.ArrayList
$script:Utf8NoBom   = New-Object System.Text.UTF8Encoding($false)

function Write-Utf8Line([string]$path, [string]$text)
{
    [IO.File]::AppendAllText($path, $text + "`r`n", $script:Utf8NoBom)
}

function One-Line([string]$text, [int]$max = 240)
{
    if ($null -eq $text) { return '' }
    $flat = $text -replace "`r", ' ' -replace "`n", ' '
    $flat = $flat.Trim()
    if ($flat.Length -gt $max) { return $flat.Substring(0, $max) + '...' }
    return $flat
}

function Quote-Arg([string]$value)
{
    if ($null -eq $value -or $value.Length -eq 0) { return '""' }
    if ($value -notmatch '[\s"]') { return $value }
    $escaped = $value -replace '(\\*)"', '$1$1\"'
    $escaped = $escaped -replace '(\\+)$', '$1$1'
    return '"' + $escaped + '"'
}

function Invoke-Process
{
    param([string]$Exe, [string[]]$Argv, [int]$TimeoutMs, [string]$StdoutPath, [string]$StderrPath)

    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $Exe
    $psi.Arguments = (($Argv | ForEach-Object { Quote-Arg $_ }) -join ' ')
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.StandardOutputEncoding = [Text.Encoding]::UTF8
    $psi.StandardErrorEncoding = [Text.Encoding]::UTF8
    $psi.WorkingDirectory = (Get-Location).Path
    $psi.CreateNoWindow = $true

    $proc = New-Object System.Diagnostics.Process
    $proc.StartInfo = $psi
    $sw = [Diagnostics.Stopwatch]::StartNew()
    [void]$proc.Start()
    $outTask = $proc.StandardOutput.ReadToEndAsync()
    $errTask = $proc.StandardError.ReadToEndAsync()
    $timedOut = $false
    if (-not $proc.WaitForExit($TimeoutMs))
    {
        $timedOut = $true
        try { $proc.Kill() } catch { }
        $proc.WaitForExit()
    }
    $proc.WaitForExit()
    $sw.Stop()

    $stdout = ''
    if (-not $outTask.IsFaulted) { $stdout = $outTask.Result }
    $stderr = ''
    if (-not $errTask.IsFaulted) { $stderr = $errTask.Result }
    if ($null -eq $stdout) { $stdout = '' }
    if ($null -eq $stderr) { $stderr = '' }

    [IO.File]::WriteAllText($StdoutPath, $stdout, $script:Utf8NoBom)
    [IO.File]::WriteAllText($StderrPath, $stderr, $script:Utf8NoBom)

    return [pscustomobject]@{ Exit = $proc.ExitCode; Stdout = $stdout; Stderr = $stderr; Ms = $sw.ElapsedMilliseconds; TimedOut = $timedOut }
}

function Invoke-Case
{
    param([string]$Id, [string]$Exe, [string[]]$Argv, [string]$Expect = 'n/a', [int]$TimeoutMs = $CaseTimeoutMs)

    $stdout = Join-Path $script:ResponseDir "$Id.stdout.txt"
    $stderr = Join-Path $script:ResponseDir "$Id.stderr.txt"
    $result = Invoke-Process -Exe $Exe -Argv $Argv -TimeoutMs $TimeoutMs -StdoutPath $stdout -StderrPath $stderr

    $cmdText = $Exe + ' ' + (($Argv | ForEach-Object { Quote-Arg $_ }) -join ' ')
    $match = 'n/a'
    if ($Expect -ne 'n/a') { if ("$($result.Exit)" -eq $Expect) { $match = 'yes' } else { $match = 'NO' } }

    $line = 'CASE={0} | exit={1} | expect={2} | match={3} | ms={4} | timeout={5} | cwd={6} | cmd={7} | stdout={8} | stderr={9} | summary={10}' -f `
        $Id, $result.Exit, $Expect, $match, $result.Ms, $result.TimedOut, (Get-Location).Path, $cmdText, $stdout, $stderr, (One-Line $result.Stdout)
    if ($result.Stderr.Trim().Length -gt 0) { $line += ' | stderr_summary=' + (One-Line $result.Stderr) }
    Write-Utf8Line $script:LogPath $line
    $null = $script:Results.Add([pscustomobject]@{ Id = $Id; Exit = $result.Exit; Expect = $Expect; Match = $match; Ms = $result.Ms; Timeout = $result.TimedOut })
    return $result
}

function Add-LogNote([string]$Id, [string]$Text)
{
    Write-Utf8Line $script:LogPath ('NOTE={0} | {1}' -f $Id, $Text)
}

# ---------------------------------------------------------------- setup
if (Test-Path -LiteralPath $script:Kb) { Remove-Item -LiteralPath $script:Kb -Recurse -Force }
Copy-Item -Recurse -Force (Join-Path $FixtureRoot 'seed-kb') $script:Kb

$currentSid = (([string](whoami /user)) -split "`n" | Where-Object { $_ -match 'S-1-5-\d+-\d+' } | Select-Object -First 1)
$currentSid = ($currentSid -split '\s+')[-1].Trim()
$readSid = 'S-1-5-18'

Add-LogNote 'SESSION-2' ('second session starts: kb_root=' + $script:Kb + ' current_sid=' + $currentSid + ' read_side_sid=' + $readSid)

# state update before any state init must be refused (registry does not exist yet)
$common = @('--kb-root', $script:Kb, '--json', '--channel', 'maintenance')
$r = Invoke-Case 'A6-state-update-before-init' $script:CliExe ($common + @('state', 'update', '--state', (Join-Path $FixtureRoot 'state-update.json'), '--op-id', 'op-state-update-early')) 'n/a'

$svcOut = Join-Path $EvidenceRoot 'service-02.stdout.log'
$svcErr = Join-Path $EvidenceRoot 'service-02.stderr.log'
$inner = (Quote-Arg $script:ServiceExe) + ' ' + ((@('--kb-root', $script:Kb, '--read-sid', $readSid, '--enable-maintenance', '--maintainer-sid', $currentSid) | ForEach-Object { Quote-Arg $_ }) -join ' ')
$inner += ' > "' + $svcOut + '" 2> "' + $svcErr + '"'
$wrapper = Start-Process -FilePath 'cmd.exe' -ArgumentList @('/c', $inner) -PassThru -WindowStyle Hidden
Start-Sleep -Milliseconds 1500
$started = Get-Process -Name 'knowbe-service' -ErrorAction SilentlyContinue | Sort-Object StartTime -Descending | Select-Object -First 1
$svcPid = ''
if ($null -ne $started) { $svcPid = $started.Id }
$svcPid | Out-File -LiteralPath (Join-Path $EvidenceRoot 'service-02.pid.txt') -Encoding utf8
$svcText = ''
if (Test-Path -LiteralPath $svcErr)
{
    $stream = [IO.File]::Open($svcErr, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
    $reader = New-Object System.IO.StreamReader($stream, [Text.Encoding]::UTF8)
    $svcText = $reader.ReadToEnd()
    $stream.Dispose()
}
Write-Utf8Line $script:LogPath ('CASE=A7-service-start-session2 | service_pid={0} | wrapper_pid={1} | cwd={2} | cmd={3} --kb-root {4} --read-sid {5} --enable-maintenance --maintainer-sid {6} | stderr={7} | summary={8}' -f `
    $svcPid, $wrapper.Id, (Get-Location).Path, $script:ServiceExe, $script:Kb, $readSid, $currentSid, $svcErr, (One-Line $svcText 400))
$null = $script:Results.Add([pscustomobject]@{ Id = 'A7-service-start-session2'; Exit = $(if ($svcPid -ne '') { 'running' } else { 'failed' }); Expect = 'running'; Match = $(if ($svcPid -ne '') { 'yes' } else { 'NO' }); Ms = 0; Timeout = $false })

$r = Invoke-Case 'B19-list-then-init' $script:CliExe ($common + @('list', '')) '0'
$r = Invoke-Case 'B20-list-missing-directory' $script:CliExe ($common + @('list', 'no-such-dir')) 'n/a'
$r = Invoke-Case 'B21-read-invalid-name' $script:CliExe ($common + @('read', 'bad/name')) 'n/a'
$r = Invoke-Case 'B22-outline-missing-note' $script:CliExe ($common + @('outline', 'no-such-note')) 'n/a'
$r = Invoke-Case 'B23-search-empty-query' $script:CliExe ($common + @('search', '')) 'n/a'
$r = Invoke-Case 'B24-fetch-missing-note' $script:CliExe ($common + @('fetch', '--from', 'note', '--source', 'no-such-note', '--budget', '100000')) 'n/a'
$r = Invoke-Case 'B25-fetch-missing-source' $script:CliExe ($common + @('fetch', '--from', 'source', '--source', 'src_absent', '--budget', '100000')) 'n/a'
$r = Invoke-Case 'B26-fetch-default-budget' $script:CliExe ($common + @('fetch', '--from', 'note', '--source', 'damage-formula')) 'n/a'
$r = Invoke-Case 'B27-list-filter-compatible-only' $script:CliExe ($common + @('list', '', '--filter', 'compatible_only')) 'n/a'
$r = Invoke-Case 'D17-enqueue-task-modify-no-expected' $script:CliExe ($common + @('enqueue', '--task', (Join-Path $FixtureRoot 'task-modify-no-expected.json'))) 'n/a'

# shutdown through the protocol (the CLI has no shutdown subcommand)
$kbIdentity = ''
$receiptDir = Join-Path $script:Kb 'history\receipts'
if (Test-Path -LiteralPath $receiptDir)
{
    $file = Get-ChildItem -LiteralPath $receiptDir -File -Filter '*.json' | Sort-Object Name | Select-Object -First 1
    if ($null -ne $file)
    {
        $doc = [IO.File]::ReadAllText($file.FullName, [Text.Encoding]::UTF8) | ConvertFrom-Json
        $kbIdentity = [string]$doc.entries[0].kb_identity
    }
}
Add-LogNote 'SESSION-2' ('kb_identity=' + $kbIdentity)
if ($kbIdentity.Length -eq 64)
{
    $shutdownBody = '{"schema":"knowbe/1","method":"service.shutdown","request_id":"t145-shutdown-2","kb":"' + $kbIdentity + '","params":{}}'
    $shutdownPath = Join-Path $script:RequestDir 'shutdown-2.json'
    [IO.File]::WriteAllText($shutdownPath, $shutdownBody, $script:Utf8NoBom)
    $pipeName = 'knowbe-' + $kbIdentity.Substring(0, 16) + '-maint'
    $r = Invoke-Case 'F5-protocol-shutdown-session2' 'powershell' @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $FixtureRoot 'pipe-request.ps1'), '-PipeName', $pipeName, '-BodyFile', $shutdownPath, '-OutFile', (Join-Path $script:ResponseDir 'F5-protocol-shutdown-session2.response.txt')) '0'
}
Start-Sleep -Milliseconds 2500
$wrapperExited = $wrapper.WaitForExit(15000)
$wrapperCode = ''
if ($wrapperExited) { $wrapperCode = $wrapper.ExitCode }
$alive = $null -ne (Get-Process -Id ([int]$svcPid) -ErrorAction SilentlyContinue)
Write-Utf8Line $script:LogPath ('CASE=F6-service-process-exit-session2 | service_pid={0} | service_alive={1} | wrapper_exit_code={2} | expect=exited | match={3} | ms=0 | cwd={4}' -f `
    $svcPid, $alive, $wrapperCode, $(if ($alive) { 'NO' } else { 'yes' }), (Get-Location).Path)
$null = $script:Results.Add([pscustomobject]@{ Id = 'F6-service-process-exit-session2'; Exit = $wrapperCode; Expect = 'exited'; Match = $(if ($alive) { 'NO' } else { 'yes' }); Ms = 0; Timeout = $false })
if ($alive) { try { Get-Process -Id ([int]$svcPid) | Stop-Process -Force } catch { } }

$leftovers = @(Get-Process -Name 'knowbe-service' -ErrorAction SilentlyContinue)
if ($leftovers.Count -eq 0) { Add-LogNote 'SESSION-2' 'leftover knowbe-service: none' }
else { Add-LogNote 'SESSION-2' ('leftover knowbe-service: ' + (($leftovers | ForEach-Object { $_.Id }) -join ',')) }

Write-Output '================ session 2 case summary ================'
foreach ($item in $script:Results)
{
    Write-Output ('{0,-42} exit={1,-10} expect={2,-10} match={3}' -f $item.Id, $item.Exit, $item.Expect, $item.Match)
}
exit 0
