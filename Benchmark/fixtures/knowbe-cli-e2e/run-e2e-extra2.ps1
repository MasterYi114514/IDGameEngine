## T145 third session: one remaining bootstrap scenario on a third temporary KB (kb-03):
## "state update" against a KB whose registry does not exist yet (must be refused by the library,
## which requires a running maintenance pipe). Appends to the same commands.log.
param(
    [string]$EvidenceRoot = 'F:\IDGameEngine\Benchmark\build\knowbe-cli-e2e\T145',
    [string]$FixtureRoot  = 'F:\IDGameEngine\Benchmark\fixtures\knowbe-cli-e2e',
    [string]$KnowbeBin    = 'F:\Knowbe\bin\mingw\x64\debug',
    [int]$CaseTimeoutMs   = 60000
)

$ErrorActionPreference = 'Stop'

$logPath     = Join-Path $EvidenceRoot 'commands.log'
$responseDir = Join-Path $EvidenceRoot 'responses'
$requestDir  = Join-Path $EvidenceRoot 'requests'
$kb          = Join-Path $EvidenceRoot 'kb-03'
$cliExe      = Join-Path $KnowbeBin 'knowbe.exe'
$serviceExe  = Join-Path $KnowbeBin 'knowbe-service.exe'
$utf8NoBom   = New-Object System.Text.UTF8Encoding($false)
$results     = New-Object System.Collections.ArrayList

function Write-Utf8Line([string]$path, [string]$text)
{
    [IO.File]::AppendAllText($path, $text + "`r`n", $utf8NoBom)
}

function Quote-Arg([string]$value)
{
    if ($null -eq $value -or $value.Length -eq 0) { return '""' }
    if ($value -notmatch '[\s"]') { return $value }
    $escaped = $value -replace '(\\*)"', '$1$1\"'
    $escaped = $escaped -replace '(\\+)$', '$1$1'
    return '"' + $escaped + '"'
}

function Invoke-Case
{
    param([string]$Id, [string]$Exe, [string[]]$Argv, [string]$Expect = 'n/a')

    $stdout = Join-Path $responseDir "$Id.stdout.txt"
    $stderr = Join-Path $responseDir "$Id.stderr.txt"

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
    if (-not $proc.WaitForExit($CaseTimeoutMs)) { $timedOut = $true; try { $proc.Kill() } catch { }; $proc.WaitForExit() }
    $proc.WaitForExit()
    $sw.Stop()

    $stdoutText = ''
    if (-not $outTask.IsFaulted) { $stdoutText = $outTask.Result }
    $stderrText = ''
    if (-not $errTask.IsFaulted) { $stderrText = $errTask.Result }
    if ($null -eq $stdoutText) { $stdoutText = '' }
    if ($null -eq $stderrText) { $stderrText = '' }
    [IO.File]::WriteAllText($stdout, $stdoutText, $utf8NoBom)
    [IO.File]::WriteAllText($stderr, $stderrText, $utf8NoBom)

    $flat = ($stdoutText -replace "`r", ' ' -replace "`n", ' ').Trim()
    if ($flat.Length -gt 240) { $flat = $flat.Substring(0, 240) + '...' }
    $match = 'n/a'
    if ($Expect -ne 'n/a') { if ("$($proc.ExitCode)" -eq $Expect) { $match = 'yes' } else { $match = 'NO' } }

    $line = 'CASE={0} | exit={1} | expect={2} | match={3} | ms={4} | timeout={5} | cwd={6} | cmd={7} | stdout={8} | stderr={9} | summary={10}' -f `
        $Id, $proc.ExitCode, $Expect, $match, $sw.ElapsedMilliseconds, $timedOut, (Get-Location).Path, `
        ($Exe + ' ' + (($Argv | ForEach-Object { Quote-Arg $_ }) -join ' ')), $stdout, $stderr, $flat
    Write-Utf8Line $logPath $line
    $null = $results.Add([pscustomobject]@{ Id = $Id; Exit = $proc.ExitCode; Expect = $Expect; Match = $match })
    return $proc.ExitCode
}

if (Test-Path -LiteralPath $kb) { Remove-Item -LiteralPath $kb -Recurse -Force }
Copy-Item -Recurse -Force (Join-Path $FixtureRoot 'seed-kb') $kb

$currentSid = (([string](whoami /user)) -split "`n" | Where-Object { $_ -match 'S-1-5-\d+-\d+' } | Select-Object -First 1)
$currentSid = ($currentSid -split '\s+')[-1].Trim()
$readSid = 'S-1-5-18'
Write-Utf8Line $logPath ('NOTE=SESSION-3 | third session starts: kb_root=' + $kb + ' current_sid=' + $currentSid)

$svcOut = Join-Path $EvidenceRoot 'service-03.stdout.log'
$svcErr = Join-Path $EvidenceRoot 'service-03.stderr.log'
$inner = (Quote-Arg $serviceExe) + ' --kb-root ' + (Quote-Arg $kb) + ' --read-sid ' + $readSid + ' --enable-maintenance --maintainer-sid ' + $currentSid
$inner += ' > "' + $svcOut + '" 2> "' + $svcErr + '"'
$wrapper = Start-Process -FilePath 'cmd.exe' -ArgumentList @('/c', $inner) -PassThru -WindowStyle Hidden
Start-Sleep -Milliseconds 1500
$started = Get-Process -Name 'knowbe-service' -ErrorAction SilentlyContinue | Sort-Object StartTime -Descending | Select-Object -First 1
$svcPid = ''
if ($null -ne $started) { $svcPid = $started.Id }
$svcPid | Out-File -LiteralPath (Join-Path $EvidenceRoot 'service-03.pid.txt') -Encoding utf8
Write-Utf8Line $logPath ('CASE=A9-service-start-session3 | service_pid={0} | expect=running | match={1} | ms=0 | cwd={2} | cmd={3} --kb-root {4} --read-sid {5} --enable-maintenance --maintainer-sid {6} | stderr={7}' -f `
    $svcPid, $(if ($svcPid -ne '') { 'yes' } else { 'NO' }), (Get-Location).Path, $serviceExe, $kb, $readSid, $currentSid, $svcErr)
$null = $results.Add([pscustomobject]@{ Id = 'A9-service-start-session3'; Exit = 'running'; Expect = 'running'; Match = $(if ($svcPid -ne '') { 'yes' } else { 'NO' }) })

$common = @('--kb-root', $kb, '--json', '--channel', 'maintenance')
$null = Invoke-Case 'A8-state-update-before-init' $cliExe ($common + @('state', 'update', '--state', (Join-Path $FixtureRoot 'state-update.json'), '--op-id', 'op-state-update-early-2')) '1'
$null = Invoke-Case 'A10-read-before-init' $cliExe ($common + @('read', 'damage-formula')) '0'
$null = Invoke-Case 'A11-health-before-init' $cliExe ($common + @('health')) 'n/a'

$kbIdentity = ''
$receiptDir = Join-Path $kb 'history\receipts'
if (Test-Path -LiteralPath $receiptDir)
{
    $file = Get-ChildItem -LiteralPath $receiptDir -File -Filter '*.json' | Sort-Object Name | Select-Object -First 1
    if ($null -ne $file)
    {
        $doc = [IO.File]::ReadAllText($file.FullName, [Text.Encoding]::UTF8) | ConvertFrom-Json
        $kbIdentity = [string]$doc.entries[0].kb_identity
    }
}
if ($kbIdentity.Length -eq 64)
{
    $body = '{"schema":"knowbe/1","method":"service.shutdown","request_id":"t145-shutdown-3","kb":"' + $kbIdentity + '","params":{}}'
    $bodyPath = Join-Path $requestDir 'shutdown-3.json'
    [IO.File]::WriteAllText($bodyPath, $body, $utf8NoBom)
    $pipeName = 'knowbe-' + $kbIdentity.Substring(0, 16) + '-maint'
    $null = Invoke-Case 'F7-protocol-shutdown-session3' 'powershell' @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $FixtureRoot 'pipe-request.ps1'), '-PipeName', $pipeName, '-BodyFile', $bodyPath, '-OutFile', (Join-Path $responseDir 'F7-protocol-shutdown-session3.response.txt')) '0'
}
Start-Sleep -Milliseconds 2500
$exited = $wrapper.WaitForExit(15000)
$code = ''
if ($exited) { $code = $wrapper.ExitCode }
$alive = $null -ne (Get-Process -Id ([int]$svcPid) -ErrorAction SilentlyContinue)
Write-Utf8Line $logPath ('CASE=F8-service-process-exit-session3 | service_pid={0} | service_alive={1} | wrapper_exit_code={2} | expect=exited | match={3} | ms=0 | cwd={4}' -f $svcPid, $alive, $code, $(if ($alive) { 'NO' } else { 'yes' }), (Get-Location).Path)
$null = $results.Add([pscustomobject]@{ Id = 'F8-service-process-exit-session3'; Exit = $code; Expect = 'exited'; Match = $(if ($alive) { 'NO' } else { 'yes' }) })
if ($alive) { try { Get-Process -Id ([int]$svcPid) | Stop-Process -Force } catch { } }

$leftovers = @(Get-Process -Name 'knowbe-service' -ErrorAction SilentlyContinue)
Write-Utf8Line $logPath ('NOTE=SESSION-3 | leftover knowbe-service: ' + $(if ($leftovers.Count -eq 0) { 'none' } else { (($leftovers | ForEach-Object { $_.Id }) -join ',') }))

Write-Output '================ session 3 case summary ================'
foreach ($item in $results) { Write-Output ('{0,-42} exit={1,-10} expect={2,-10} match={3}' -f $item.Id, $item.Exit, $item.Expect, $item.Match) }
exit 0
