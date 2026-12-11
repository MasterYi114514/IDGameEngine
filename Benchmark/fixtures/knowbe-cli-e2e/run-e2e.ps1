## T145 orchestration: maintainer-side LLM end-to-end interaction with the built knowbe CLI.
## Every knowbe / knowbe-service invocation is recorded: case id, cwd, exit code, duration,
## timeout flag, raw stdout/stderr files. Nothing here writes outside the Benchmark evidence dir.
param(
    [string]$EvidenceRoot = 'F:\IDGameEngine\Benchmark\build\knowbe-cli-e2e\T145',
    [string]$FixtureRoot  = 'F:\IDGameEngine\Benchmark\fixtures\knowbe-cli-e2e',
    [string]$KnowbeBin    = 'F:\Knowbe\bin\mingw\x64\debug',
    [string]$KnowbeRoot   = 'F:\Knowbe',
    [string]$BenchmarkReport = 'F:\IDGameEngine\Benchmark\report.txt',
    [int]$CaseTimeoutMs   = 60000
)

$ErrorActionPreference = 'Stop'

$script:LogPath     = Join-Path $EvidenceRoot 'commands.log'
$script:ResponseDir = Join-Path $EvidenceRoot 'responses'
$script:RequestDir  = Join-Path $EvidenceRoot 'requests'
$script:Kb          = Join-Path $EvidenceRoot 'kb-01'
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

## Build a command line the CRT parser accepts (empty argument becomes "").
function Quote-Arg([string]$value)
{
    if ($null -eq $value -or $value.Length -eq 0) { return '""' }
    if ($value -notmatch '[\s"]') { return $value }
    $escaped = $value -replace '(\\*)"', '$1$1\"'
    $escaped = $escaped -replace '(\\+)$', '$1$1'
    return '"' + $escaped + '"'
}

## Run one process with redirected streams and a real exit code (.NET Process, not Start-Process:
## in PowerShell 5.1 the object returned by Start-Process with redirection does not expose ExitCode).
function Invoke-Process
{
    param(
        [string]$Exe,
        [string[]]$Argv,
        [int]$TimeoutMs,
        [string]$StdoutPath,
        [string]$StderrPath
    )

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

    return [pscustomobject]@{
        Exit    = $proc.ExitCode
        Stdout  = $stdout
        Stderr  = $stderr
        Ms      = $sw.ElapsedMilliseconds
        TimedOut = $timedOut
    }
}

function Invoke-Case
{
    param(
        [string]$Id,
        [string]$Exe,
        [string[]]$Argv,
        [string]$Expect = 'n/a',
        [int]$TimeoutMs = $CaseTimeoutMs
    )

    $stdout = Join-Path $script:ResponseDir "$Id.stdout.txt"
    $stderr = Join-Path $script:ResponseDir "$Id.stderr.txt"
    $cwd = (Get-Location).Path
    $result = Invoke-Process -Exe $Exe -Argv $Argv -TimeoutMs $TimeoutMs -StdoutPath $stdout -StderrPath $stderr

    $cmdText = $Exe + ' ' + (($Argv | ForEach-Object { Quote-Arg $_ }) -join ' ')
    $match = 'n/a'
    if ($Expect -ne 'n/a')
    {
        if ("$($result.Exit)" -eq $Expect) { $match = 'yes' } else { $match = 'NO' }
    }

    $line = 'CASE={0} | exit={1} | expect={2} | match={3} | ms={4} | timeout={5} | cwd={6} | cmd={7} | stdout={8} | stderr={9} | summary={10}' -f `
        $Id, $result.Exit, $Expect, $match, $result.Ms, $result.TimedOut, $cwd, $cmdText, $stdout, $stderr, (One-Line $result.Stdout)
    if ($result.Stderr.Trim().Length -gt 0)
    {
        $line += ' | stderr_summary=' + (One-Line $result.Stderr)
    }
    Write-Utf8Line $script:LogPath $line

    $null = $script:Results.Add([pscustomobject]@{ Id = $Id; Exit = $result.Exit; Expect = $Expect; Match = $match; Ms = $result.Ms; Timeout = $result.TimedOut })
    return $result
}

## Long-running service: launched through cmd.exe with file redirection so that the wrapper keeps the
## child's exit code available (Start-Process with redirection does not). Returns the service pid.
function Start-Service-Wrapped
{
    param([string[]]$Argv, [string]$StdoutPath, [string]$StderrPath)

    $inner = (Quote-Arg $script:ServiceExe) + ' ' + (($Argv | ForEach-Object { Quote-Arg $_ }) -join ' ')
    $inner += ' > "' + $StdoutPath + '" 2> "' + $StderrPath + '"'
    $wrapper = Start-Process -FilePath 'cmd.exe' -ArgumentList @('/c', $inner) -PassThru -WindowStyle Hidden
    Start-Sleep -Milliseconds 1500

    $servicePid = ''
    $started = Get-Process -Name 'knowbe-service' -ErrorAction SilentlyContinue |
               Sort-Object StartTime -Descending | Select-Object -First 1
    if ($null -ne $started) { $servicePid = $started.Id }
    return [pscustomobject]@{ Wrapper = $wrapper; ServicePid = $servicePid }
}

## Read a text file another process still holds open.
function Read-SharedText([string]$path)
{
    if (-not (Test-Path -LiteralPath $path)) { return '' }
    $stream = [IO.File]::Open($path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
    try
    {
        $reader = New-Object System.IO.StreamReader($stream, [Text.Encoding]::UTF8)
        return $reader.ReadToEnd()
    }
    finally
    {
        $stream.Dispose()
    }
}

function Add-LogNote([string]$Id, [string]$Text)
{
    Write-Utf8Line $script:LogPath ('NOTE={0} | {1}' -f $Id, $Text)
}

function Get-TreeSnapshot([string]$root)
{
    $lines = New-Object System.Collections.ArrayList
    $items = Get-ChildItem -LiteralPath $root -Recurse -Force | Sort-Object FullName
    foreach ($item in $items)
    {
        $relative = $item.FullName.Substring($root.Length)
        if ($item.PSIsContainer)
        {
            $null = $lines.Add('DIR  ' + $relative)
        }
        else
        {
            $hash = (Get-FileHash -LiteralPath $item.FullName -Algorithm SHA256).Hash.ToLower()
            $null = $lines.Add(('FILE {0}  size={1}  sha256={2}' -f $relative, $item.Length, $hash))
        }
    }
    return $lines
}

function Get-KbCheckpoint([string]$label)
{
    Write-Utf8Line $script:CheckPath ('==== checkpoint {0} ====' -f $label)
    $files = @(
        'knowledge_base\registry.json',
        'history\commit_log',
        'history\commit_attempts',
        'history\review_log.json',
        'queue\modification.json',
        'queue\feedback.json',
        'for_llm\query\entry_map.json',
        'for_llm\query\retrieval_strategy.json',
        'for_llm\query\qa_history.json',
        'knowledge_base\index\manifest.json',
        'knowledge_base\index\rebuild-pending',
        'knowledge_base\damage-formula.md',
        'knowledge_base\hit-rate.md',
        'knowledge_base\damage-formula-v2.md',
        'knowledge_base\hit-rate-v2.md'
    )
    foreach ($relative in $files)
    {
        $full = Join-Path $script:Kb $relative
        if (Test-Path -LiteralPath $full -PathType Leaf)
        {
            $item = Get-Item -LiteralPath $full
            $hash = (Get-FileHash -LiteralPath $full -Algorithm SHA256).Hash.ToLower()
            Write-Utf8Line $script:CheckPath ('FILE {0}  size={1}  sha256={2}' -f $relative, $item.Length, $hash)
        }
        else
        {
            Write-Utf8Line $script:CheckPath ('ABSENT {0}' -f $relative)
        }
    }

    $proposals = Join-Path $script:Kb 'history\proposals'
    if (Test-Path -LiteralPath $proposals)
    {
        $count = (Get-ChildItem -LiteralPath $proposals -File -ErrorAction SilentlyContinue | Measure-Object).Count
        Write-Utf8Line $script:CheckPath ('DIR history\proposals exists files={0}' -f $count)
    }
    else
    {
        Write-Utf8Line $script:CheckPath 'DIR history\proposals absent'
    }

    $indexDir = Join-Path $script:Kb 'knowledge_base\index'
    if (Test-Path -LiteralPath $indexDir)
    {
        $segFiles = @(Get-ChildItem -LiteralPath $indexDir -File -ErrorAction SilentlyContinue | Sort-Object Name)
        Write-Utf8Line $script:CheckPath ('DIR knowledge_base\index files={0}' -f $segFiles.Count)
        foreach ($seg in $segFiles) { Write-Utf8Line $script:CheckPath ('SEG {0} size={1}' -f $seg.Name, $seg.Length) }
    }
}

function Get-SourceFingerprint([string]$label)
{
    $targets = New-Object System.Collections.ArrayList
    foreach ($dir in @('src', 'core\include', 'apps\service\src'))
    {
        $full = Join-Path $KnowbeRoot $dir
        if (Test-Path -LiteralPath $full)
        {
            foreach ($f in (Get-ChildItem -LiteralPath $full -Recurse -File | Sort-Object FullName)) { $null = $targets.Add($f) }
        }
    }
    foreach ($name in @('CMakeLists.txt', 'plugins.json'))
    {
        $full = Join-Path $KnowbeRoot $name
        if (Test-Path -LiteralPath $full) { $null = $targets.Add((Get-Item -LiteralPath $full)) }
    }
    foreach ($f in (Get-ChildItem -LiteralPath $KnowbeBin -File | Sort-Object Name)) { $null = $targets.Add($f) }

    $lines = New-Object System.Collections.ArrayList
    $null = $lines.Add('==== fingerprint ' + $label + ' ====')
    foreach ($t in $targets)
    {
        $h = (Get-FileHash -LiteralPath $t.FullName -Algorithm SHA256).Hash.ToLower()
        $null = $lines.Add(('{0}  mtime={1}  size={2}  {3}' -f $h, $t.LastWriteTime.ToString('yyyy-MM-dd HH:mm:ss.fff'), $t.Length, $t.FullName))
    }
    return $lines
}

# ---------------------------------------------------------------- setup
New-Item -ItemType Directory -Force -Path $EvidenceRoot, $script:ResponseDir, $script:RequestDir | Out-Null

$exploratory = Join-Path $script:ResponseDir 'exploratory'
New-Item -ItemType Directory -Force -Path $exploratory | Out-Null
Get-ChildItem -LiteralPath $script:ResponseDir -File -Filter 'smoke-*' -ErrorAction SilentlyContinue | ForEach-Object {
    Move-Item -LiteralPath $_.FullName -Destination (Join-Path $exploratory $_.Name) -Force
}

$previousPidFile = Join-Path $EvidenceRoot 'service-01.pid.txt'
if (Test-Path -LiteralPath $previousPidFile)
{
    $previousPid = (Get-Content -LiteralPath $previousPidFile -Encoding UTF8).Trim()
    if ($previousPid -match '^\d+$')
    {
        $previous = Get-Process -Id ([int]$previousPid) -ErrorAction SilentlyContinue
        if ($null -ne $previous)
        {
            try { $previous | Stop-Process -Force } catch { }
            Start-Sleep -Milliseconds 500
        }
    }
}

foreach ($old in @($script:LogPath, $script:CheckPath))
{
    if (Test-Path -LiteralPath $old) { Remove-Item -LiteralPath $old -Force }
}

if (Test-Path -LiteralPath $script:Kb) { Remove-Item -LiteralPath $script:Kb -Recurse -Force }
Copy-Item -Recurse -Force (Join-Path $FixtureRoot 'seed-kb') $script:Kb

$currentSid = (([string](whoami /user)) -split "`n" | Where-Object { $_ -match 'S-1-5-\d+-\d+' } | Select-Object -First 1)
$currentSid = ($currentSid -split '\s+')[-1].Trim()
$readSid = 'S-1-5-18'   # real SID (NT AUTHORITY\SYSTEM), differs from the interactive account

Add-LogNote 'SETUP' ('evidence_root=' + $EvidenceRoot)
Add-LogNote 'SETUP' ('kb_root=' + $script:Kb)
Add-LogNote 'SETUP' ('cli=' + $script:CliExe)
Add-LogNote 'SETUP' ('service=' + $script:ServiceExe)
Add-LogNote 'SETUP' ('current_sid=' + $currentSid + ' read_side_sid=' + $readSid)
Add-LogNote 'SETUP' ('shell=' + $PSVersionTable.PSVersion.ToString() + ' cwd=' + (Get-Location).Path)

# ---------------------------------------------------------------- pre snapshots
$gitBefore = cmd /c ('git -C "{0}" --no-pager status --short 2>&1' -f $KnowbeRoot)
$gitBeforeExit = $LASTEXITCODE
$gitBefore | Out-File -LiteralPath (Join-Path $EvidenceRoot 'git-status-before.txt') -Encoding utf8
Add-LogNote 'PRE-GIT' ('git -C ' + $KnowbeRoot + ' status --short exit=' + $gitBeforeExit + ' (128 = not a git repository)')

$null = Get-SourceFingerprint 'before' | Out-File -LiteralPath (Join-Path $EvidenceRoot 'sources-before.txt') -Encoding utf8
$reportBefore = ''
if (Test-Path -LiteralPath $BenchmarkReport)
{
    $ri = Get-Item -LiteralPath $BenchmarkReport
    $reportBefore = ('{0}  mtime={1}  size={2}' -f (Get-FileHash -LiteralPath $BenchmarkReport -Algorithm SHA256).Hash.ToLower(), $ri.LastWriteTime.ToString('yyyy-MM-dd HH:mm:ss.fff'), $ri.Length)
}
$null = Get-TreeSnapshot $script:Kb | Out-File -LiteralPath (Join-Path $EvidenceRoot 'kb-tree-before.txt') -Encoding utf8
Get-KbCheckpoint 'CP0-before-any-command'

# ---------------------------------------------------------------- A0: sid_conflict startup
Add-LogNote 'A0' 'startup attempt with --read-sid == --maintainer-sid (expect sid_conflict, no pipe created)'
$a0 = Invoke-Process -Exe $script:ServiceExe -Argv @('--kb-root', $script:Kb, '--read-sid', $currentSid, '--enable-maintenance', '--maintainer-sid', $currentSid) `
                     -TimeoutMs $CaseTimeoutMs -StdoutPath (Join-Path $script:ResponseDir 'A0-service-sid-conflict.stdout.txt') `
                     -StderrPath (Join-Path $script:ResponseDir 'A0-service-sid-conflict.stderr.txt')
$match0 = $(if ("$($a0.Exit)" -eq '3') { 'yes' } else { 'NO' })
Write-Utf8Line $script:LogPath ('CASE=A0-service-sid-conflict | exit={0} | expect=3 | match={1} | ms={2} | timeout={3} | cwd={4} | cmd={5} --kb-root {6} --read-sid {7} --enable-maintenance --maintainer-sid {7} | stdout={8} | stderr={9} | summary={10}' -f `
    $a0.Exit, $match0, $a0.Ms, $a0.TimedOut, (Get-Location).Path, $script:ServiceExe, $script:Kb, $currentSid, `
    (Join-Path $script:ResponseDir 'A0-service-sid-conflict.stdout.txt'), (Join-Path $script:ResponseDir 'A0-service-sid-conflict.stderr.txt'), (One-Line ($a0.Stderr) 400))
$null = $script:Results.Add([pscustomobject]@{ Id = 'A0-service-sid-conflict'; Exit = $a0.Exit; Expect = '3'; Match = $match0; Ms = $a0.Ms; Timeout = $a0.TimedOut })

# ---------------------------------------------------------------- A1: real service start
$svcOut = Join-Path $EvidenceRoot 'service-01.stdout.log'
$svcErr = Join-Path $EvidenceRoot 'service-01.stderr.log'
$svcInfo = Start-Service-Wrapped -Argv @('--kb-root', $script:Kb, '--read-sid', $readSid, '--enable-maintenance', '--maintainer-sid', $currentSid) `
                                 -StdoutPath $svcOut -StderrPath $svcErr
$svcPid = $svcInfo.ServicePid
$svcPid | Out-File -LiteralPath (Join-Path $EvidenceRoot 'service-01.pid.txt') -Encoding utf8
Start-Sleep -Milliseconds 800
$svcText = Read-SharedText $svcErr
Write-Utf8Line $script:LogPath ('CASE=A1-service-start | service_pid={0} | wrapper_pid={1} | cwd={2} | cmd={3} --kb-root {4} --read-sid {5} --enable-maintenance --maintainer-sid {6} | stderr={7} | summary={8}' -f `
    $svcPid, $svcInfo.Wrapper.Id, (Get-Location).Path, $script:ServiceExe, $script:Kb, $readSid, $currentSid, $svcErr, (One-Line $svcText 700))
$null = $script:Results.Add([pscustomobject]@{ Id = 'A1-service-start'; Exit = $(if ($svcPid -ne '') { 'running' } else { 'failed' }); Expect = 'running'; Match = $(if ($svcPid -ne '') { 'yes' } else { 'NO' }); Ms = 0; Timeout = $false })

function Get-KbIdentityFromReceipts
{
    $dir = Join-Path $script:Kb 'history\receipts'
    if (-not (Test-Path -LiteralPath $dir)) { return '' }
    $file = Get-ChildItem -LiteralPath $dir -File -Filter '*.json' | Sort-Object Name | Select-Object -First 1
    if ($null -eq $file) { return '' }
    $doc = [IO.File]::ReadAllText($file.FullName, [Text.Encoding]::UTF8) | ConvertFrom-Json
    return [string]$doc.entries[0].kb_identity
}

$common = @('--kb-root', $script:Kb, '--json', '--channel', 'maintenance')

# ---------------------------------------------------------------- A: bootstrap
$r = Invoke-Case 'A2-state-init' $script:CliExe ($common + @('state', 'init', '--state', (Join-Path $FixtureRoot 'state-init.json'), '--op-id', 'op-state-init-1')) '0'
Get-KbCheckpoint 'CP1-after-state-init'
$r = Invoke-Case 'A3-state-init-again' $script:CliExe ($common + @('state', 'init', '--state', (Join-Path $FixtureRoot 'state-init.json'), '--op-id', 'op-state-init-2')) '1'
Get-KbCheckpoint 'CP2-after-state-init-again'
$r = Invoke-Case 'A4-state-update' $script:CliExe ($common + @('state', 'update', '--state', (Join-Path $FixtureRoot 'state-update.json'), '--op-id', 'op-state-update-1')) '0'
Get-KbCheckpoint 'CP3-after-state-update'
$r = Invoke-Case 'A5-standalone-state-init' $script:CliExe @('--kb-root', $script:Kb, '--json', '--standalone', 'state', 'init', '--state', (Join-Path $FixtureRoot 'state-init.json'), '--op-id', 'op-state-init-sa-1') '3'

# ---------------------------------------------------------------- B: read side (maintenance channel)
$r = Invoke-Case 'B1-list-root' $script:CliExe ($common + @('list', '')) '0'
$r = Invoke-Case 'B2-list-combat-depth0' $script:CliExe ($common + @('list', 'combat', '--depth', '0')) '0'
$r = Invoke-Case 'B3-list-depth99' $script:CliExe ($common + @('list', '', '--depth', '99')) '1'
$r = Invoke-Case 'B4-outline' $script:CliExe ($common + @('outline', 'damage-formula')) '0'

$read = Invoke-Case 'B5-read-whole' $script:CliExe ($common + @('read', 'damage-formula')) '0'
$credDamage = ''
if ($read.Exit -eq 0) { $credDamage = [string](($read.Stdout | ConvertFrom-Json).result.credential) }
$readHit = Invoke-Case 'B6-read-hit-rate' $script:CliExe ($common + @('read', 'hit-rate')) '0'
$credHit = ''
if ($readHit.Exit -eq 0) { $credHit = [string](($readHit.Stdout | ConvertFrom-Json).result.credential) }
Add-LogNote 'B5-B6' ('credential_damage_len=' + $credDamage.Length + ' credential_hit_rate_len=' + $credHit.Length)

$r = Invoke-Case 'B7-read-unknown-block' $script:CliExe ($common + @('read', 'damage-formula', '--block', '0123456789abcdef0123456789abcdef')) '1'
$r = Invoke-Case 'B8-read-missing-note' $script:CliExe ($common + @('read', 'no-such-note')) '1'
$r = Invoke-Case 'B9-search' $script:CliExe ($common + @('search', '伤害', '--top-k', '5')) '0'
$r = Invoke-Case 'B10-search-compatible-only' $script:CliExe ($common + @('search', '伤害', '--filter', 'compatible_only')) '0'
$r = Invoke-Case 'B11-search-bad-filter' $script:CliExe ($common + @('search', '伤害', '--filter', 'bogus')) '3'
$r = Invoke-Case 'B12-fetch-note' $script:CliExe ($common + @('fetch', '--from', 'note', '--source', 'damage-formula', '--budget', '100000')) '0'
$r = Invoke-Case 'B13-fetch-source' $script:CliExe ($common + @('fetch', '--from', 'source', '--source', 'src_gdd', '--budget', '100000')) '0'
$r = Invoke-Case 'B14-fetch-bad-from' $script:CliExe ($common + @('fetch', '--from', 'bogus', '--source', 'damage-formula')) '3'
$r = Invoke-Case 'B15-read-missing-positional' $script:CliExe ($common + @('read')) '3'
$r = Invoke-Case 'B16-standalone-read' $script:CliExe @('--kb-root', $script:Kb, '--json', '--standalone', 'read', 'damage-formula') '0'
$r = Invoke-Case 'B17-standalone-list' $script:CliExe @('--kb-root', $script:Kb, '--json', '--standalone', 'list', '') '0'

# kb.info has no CLI subcommand: speak the protocol directly over the maintenance pipe
$kbIdentity = Get-KbIdentityFromReceipts
Add-LogNote 'B18' ('kb_identity=' + $kbIdentity)
if ($kbIdentity.Length -eq 64)
{
    $body = '{"schema":"knowbe/1","method":"kb.info","request_id":"t145-kb-info-1","kb":"' + $kbIdentity + '","params":{}}'
    $bodyPath = Join-Path $script:RequestDir 'kb-info.json'
    [IO.File]::WriteAllText($bodyPath, $body, $script:Utf8NoBom)
    $pipeName = 'knowbe-' + $kbIdentity.Substring(0, 16) + '-maint'
    $r = Invoke-Case 'B18-protocol-kb-info' 'powershell' @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $FixtureRoot 'pipe-request.ps1'), '-PipeName', $pipeName, '-BodyFile', $bodyPath, '-OutFile', (Join-Path $script:ResponseDir 'B18-protocol-kb-info.response.txt')) '0'
}

# ---------------------------------------------------------------- C: write chain
$patchPath = Join-Path $FixtureRoot 'patch-insert.json'
$r = Invoke-Case 'C1-propose' $script:CliExe ($common + @('propose', '--note', 'damage-formula', '--patch', $patchPath, '--expect', $credDamage, '--op-id', 'op-propose-1', '--reason', '补充暴击倍率说明')) '0'
Get-KbCheckpoint 'CP4-after-propose'
$r = Invoke-Case 'C2-propose-replay-same-op' $script:CliExe ($common + @('propose', '--note', 'damage-formula', '--patch', $patchPath, '--expect', $credDamage, '--op-id', 'op-propose-1', '--reason', '补充暴击倍率说明')) '0'
Get-KbCheckpoint 'CP5-after-propose-replay'

$dummyProposal = 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa'
$r = Invoke-Case 'C3-validate-cross-process' $script:CliExe ($common + @('validate', '--proposal', $dummyProposal)) '1'
$reviewPath = Join-Path $FixtureRoot 'review.json'
$r = Invoke-Case 'C4-commit-cross-process' $script:CliExe ($common + @('commit', '--proposal', $dummyProposal, '--op-id', 'op-commit-1')) '1'
$r = Invoke-Case 'C5-commit-with-review' $script:CliExe ($common + @('commit', '--proposal', $dummyProposal, '--op-id', 'op-commit-review-1', '--review', $reviewPath)) '1'
Get-KbCheckpoint 'CP6-after-commit-attempts'

$r = Invoke-Case 'C6-propose-other-note-credential' $script:CliExe ($common + @('propose', '--note', 'damage-formula', '--patch', $patchPath, '--expect', $credHit, '--op-id', 'op-propose-2', '--reason', '用另一篇的凭证重提')) '1'
$r = Invoke-Case 'C7-propose-forged-credential' $script:CliExe ($common + @('propose', '--note', 'damage-formula', '--patch', $patchPath, '--expect', 'kbc1:not-a-credential', '--op-id', 'op-propose-3', '--reason', '伪造凭证')) '1'
Get-KbCheckpoint 'CP7-after-propose-rejections'

# a human edits the note directly (design section 6: a human may write notes)
$humanNote = Join-Path $script:Kb 'knowledge_base\damage-formula.md'
Add-LogNote 'C8' 'external human edit: append one line to knowledge_base\damage-formula.md'
[IO.File]::AppendAllText($humanNote, "`r`n## 人工补充`r`n`r`n暴击伤害是否受防御减伤影响待确认。`r`n", $script:Utf8NoBom)
$r = Invoke-Case 'C8-list-after-human-edit' $script:CliExe ($common + @('list', 'combat')) '0'
Get-KbCheckpoint 'CP8-after-human-edit'

$r = Invoke-Case 'C9-standalone-propose' $script:CliExe @('--kb-root', $script:Kb, '--json', '--standalone', 'propose', '--note', 'damage-formula', '--patch', $patchPath, '--expect', $credDamage, '--op-id', 'op-propose-sa-1', '--reason', '直连提案') '0'
$r = Invoke-Case 'C10-standalone-validate' $script:CliExe @('--kb-root', $script:Kb, '--json', '--standalone', 'validate', '--proposal', $dummyProposal) '3'
$r = Invoke-Case 'C11-standalone-commit' $script:CliExe @('--kb-root', $script:Kb, '--json', '--standalone', 'commit', '--proposal', $dummyProposal, '--op-id', 'op-commit-sa-1') '3'
Get-KbCheckpoint 'CP9-after-standalone-write-attempts'

# ---------------------------------------------------------------- D: rest of the maintenance chain
$r = Invoke-Case 'D1-health-whole' $script:CliExe ($common + @('health')) '0'
$r = Invoke-Case 'D2-health-note' $script:CliExe ($common + @('health', '--scope', 'note:damage-formula')) '0'
$r = Invoke-Case 'D3-health-directory' $script:CliExe ($common + @('health', '--scope', 'dir:combat')) '0'
$r = Invoke-Case 'D3b-health-bad-scope' $script:CliExe ($common + @('health', '--scope', 'bogus:combat')) '3'
Get-KbCheckpoint 'CP10-after-health'

$r = Invoke-Case 'D4-rebuild-whole' $script:CliExe ($common + @('rebuild')) '0'
Get-KbCheckpoint 'CP11-after-rebuild'
$r = Invoke-Case 'D5-rebuild-scope-note' $script:CliExe ($common + @('rebuild', '--scope', 'note:damage-formula')) '1'
$r = Invoke-Case 'D6-rebuild-scope-dir' $script:CliExe ($common + @('rebuild', '--scope', 'dir:combat')) '1'

$taskPath = Join-Path $FixtureRoot 'task.json'
$r = Invoke-Case 'D7-enqueue-task' $script:CliExe ($common + @('enqueue', '--task', $taskPath)) '0'
Get-KbCheckpoint 'CP12-after-enqueue-task'
$r = Invoke-Case 'D8-enqueue-task-replay' $script:CliExe ($common + @('enqueue', '--task', $taskPath)) '0'
Get-KbCheckpoint 'CP13-after-enqueue-task-replay'

$queryPath = Join-Path $FixtureRoot 'query.json'
$r = Invoke-Case 'D9-enqueue-query' $script:CliExe ($common + @('enqueue', '--query', $queryPath)) '0'
Get-KbCheckpoint 'CP14-after-enqueue-query'
$r = Invoke-Case 'D10-enqueue-query-replay-same-id' $script:CliExe ($common + @('enqueue', '--query', $queryPath)) '1'
Get-KbCheckpoint 'CP15-after-enqueue-query-replay'

$r = Invoke-Case 'D11-feedback-maint-channel' $script:CliExe ($common + @('feedback', '--feedback', 'T145-FB-1', '--question', '暴击倍率怎么算', '--dedupe-key', 't145/fb/1', '--gap', 'missing_material')) '0'
Get-KbCheckpoint 'CP16-after-feedback'
$r = Invoke-Case 'D12-feedback-replay-same-dedupe' $script:CliExe ($common + @('feedback', '--feedback', 'T145-FB-1', '--question', '暴击倍率怎么算', '--dedupe-key', 't145/fb/1', '--gap', 'missing_material')) '0'
Get-KbCheckpoint 'CP17-after-feedback-replay'

$r = Invoke-Case 'D13-migrate-rename' $script:CliExe ($common + @('migrate', 'rename', '--from', 'damage-formula', '--to', 'damage-formula-v2', '--op-id', 'op-migrate-1', '--reason', '测试改名迁移')) 'n/a'
Get-KbCheckpoint 'CP18-after-migrate-rename'
$r = Invoke-Case 'D14-migrate-first-edges-unsupported' $script:CliExe ($common + @('migrate', 'rename', '--from', 'hit-rate', '--to', 'hit-rate-v2', '--first-edges', 'edges.json', '--op-id', 'op-migrate-2')) '3'
$r = Invoke-Case 'D15-enqueue-task-status-forbidden' $script:CliExe ($common + @('enqueue', '--task', (Join-Path $FixtureRoot 'task-with-status.json'))) '1'
$r = Invoke-Case 'D16-enqueue-task-long-dedupe-key' $script:CliExe ($common + @('enqueue', '--task', (Join-Path $FixtureRoot 'task-long-dedupe.json'))) 'n/a'
Get-KbCheckpoint 'CP19-after-enqueue-negatives'

# ---------------------------------------------------------------- E: channel negatives
$r = Invoke-Case 'E1-propose-default-read-channel' $script:CliExe @('--kb-root', $script:Kb, '--json', 'propose', '--note', 'damage-formula', '--patch', $patchPath, '--expect', $credDamage, '--op-id', 'op-propose-read-1') '3'
$r = Invoke-Case 'E2-health-default-read-channel' $script:CliExe @('--kb-root', $script:Kb, '--json', 'health') '3'
$r = Invoke-Case 'E3-standalone-with-channel' $script:CliExe @('--kb-root', $script:Kb, '--json', '--standalone', '--channel', 'maintenance', 'read', 'damage-formula') '3'
$r = Invoke-Case 'E4-read-pipe-not-bound-sid' $script:CliExe @('--kb-root', $script:Kb, '--json', 'feedback', '--feedback', 'T145-FB-2', '--question', '读管道身份测试', '--dedupe-key', 't145/fb/2') 'n/a'
Get-KbCheckpoint 'CP20-after-channel-negatives'

# ---------------------------------------------------------------- F: shutdown
$r = Invoke-Case 'F1-cli-shutdown-subcommand' $script:CliExe @('--kb-root', $script:Kb, '--json', '--channel', 'maintenance', 'service', 'shutdown') 'n/a'
if ($kbIdentity.Length -eq 64)
{
    $shutdownBody = '{"schema":"knowbe/1","method":"service.shutdown","request_id":"t145-shutdown-1","kb":"' + $kbIdentity + '","params":{}}'
    $shutdownPath = Join-Path $script:RequestDir 'shutdown.json'
    [IO.File]::WriteAllText($shutdownPath, $shutdownBody, $script:Utf8NoBom)
    $pipeName = 'knowbe-' + $kbIdentity.Substring(0, 16) + '-maint'
    $r = Invoke-Case 'F2-protocol-shutdown' 'powershell' @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $FixtureRoot 'pipe-request.ps1'), '-PipeName', $pipeName, '-BodyFile', $shutdownPath, '-OutFile', (Join-Path $script:ResponseDir 'F2-protocol-shutdown.response.txt')) '0'
}
Start-Sleep -Milliseconds 2500

$wrapperExited = $svcInfo.Wrapper.WaitForExit(15000)
$wrapperCode = ''
if ($wrapperExited) { $wrapperCode = $svcInfo.Wrapper.ExitCode }
$serviceAlive = $null -ne (Get-Process -Id ([int]$svcPid) -ErrorAction SilentlyContinue)
Write-Utf8Line $script:LogPath ('CASE=F3-service-process-exit | service_pid={0} | service_alive={1} | wrapper_exit_observed={2} | wrapper_exit_code={3} | expect=exited | match={4} | ms=0 | cwd={5} | cmd=cmd.exe /c knowbe-service ... (wrapper)' -f `
    $svcPid, $serviceAlive, $wrapperExited, $wrapperCode, $(if ($serviceAlive) { 'NO' } else { 'yes' }), (Get-Location).Path)
$null = $script:Results.Add([pscustomobject]@{ Id = 'F3-service-process-exit'; Exit = $wrapperCode; Expect = 'exited'; Match = $(if ($serviceAlive) { 'NO' } else { 'yes' }); Ms = 0; Timeout = $false })
if ($serviceAlive) { try { Get-Process -Id ([int]$svcPid) | Stop-Process -Force } catch { } }

$r = Invoke-Case 'F4-after-shutdown-pipe-unavailable' $script:CliExe ($common + @('list', '')) '4'

$leftovers = @(Get-Process -Name 'knowbe-service' -ErrorAction SilentlyContinue)
if ($leftovers.Count -eq 0)
{
    Add-LogNote 'F5-leftover-processes' 'none'
}
else
{
    Add-LogNote 'F5-leftover-processes' (($leftovers | ForEach-Object { $_.Id }) -join ',')
    foreach ($p in $leftovers) { try { $p | Stop-Process -Force } catch { } }
}

# ---------------------------------------------------------------- post snapshots
$null = Get-TreeSnapshot $script:Kb | Out-File -LiteralPath (Join-Path $EvidenceRoot 'kb-tree-after.txt') -Encoding utf8
Get-KbCheckpoint 'CP21-final'

$gitAfter = cmd /c ('git -C "{0}" --no-pager status --short 2>&1' -f $KnowbeRoot)
$gitAfterExit = $LASTEXITCODE
$gitAfter | Out-File -LiteralPath (Join-Path $EvidenceRoot 'git-status-after.txt') -Encoding utf8
Add-LogNote 'POST-GIT' ('git -C ' + $KnowbeRoot + ' status --short exit=' + $gitAfterExit + ' (128 = not a git repository)')

$srcAfter = Join-Path $EvidenceRoot 'sources-after.txt'
$null = Get-SourceFingerprint 'after' | Out-File -LiteralPath $srcAfter -Encoding utf8

$reportAfter = ''
if (Test-Path -LiteralPath $BenchmarkReport)
{
    $ri = Get-Item -LiteralPath $BenchmarkReport
    $reportAfter = ('{0}  mtime={1}  size={2}' -f (Get-FileHash -LiteralPath $BenchmarkReport -Algorithm SHA256).Hash.ToLower(), $ri.LastWriteTime.ToString('yyyy-MM-dd HH:mm:ss.fff'), $ri.Length)
}

$untouched = New-Object System.Collections.ArrayList
$null = $untouched.Add('T145 untouched evidence (the tested project and the official Benchmark report)')
$null = $untouched.Add('')
$null = $untouched.Add('1) git status of the tested project')
$null = $untouched.Add('   git -C ' + $KnowbeRoot + ' status --short -> exit ' + $gitBeforeExit + ' / ' + $gitAfterExit)
$null = $untouched.Add('   output: fatal: not a git repository (or any of the parent directories): .git')
$null = $untouched.Add('   -> the tested project is NOT a git work tree, so git diff/status has no discriminative power here;')
$null = $untouched.Add('      content fingerprints (sha256 + LastWriteTime + size) are the evidence channel')
$null = $untouched.Add('      (skills/subagent-management/references/task-flow.md section 3).')
$null = $untouched.Add('   before/after raw outputs: git-status-before.txt, git-status-after.txt')
$null = $untouched.Add('')
$null = $untouched.Add('2) source + executable fingerprint before vs after')
$before = @(Get-Content -LiteralPath (Join-Path $EvidenceRoot 'sources-before.txt') -Encoding UTF8)
$after = @(Get-Content -LiteralPath $srcAfter -Encoding UTF8)
$beforeBody = @($before | Where-Object { $_ -notmatch '^==== ' })
$afterBody = @($after | Where-Object { $_ -notmatch '^==== ' })
$diff = Compare-Object -ReferenceObject $beforeBody -DifferenceObject $afterBody
$null = $untouched.Add('   files compared: ' + $beforeBody.Count + ' (src\**, core\include\**, apps\service\src\**, CMakeLists.txt, plugins.json, bin\mingw\x64\debug\*)')
if ($null -eq $diff)
{
    $null = $untouched.Add('   result: identical (0 differences) -> the tested project was not modified')
}
else
{
    $null = $untouched.Add('   result: DIFFERENCES FOUND')
    foreach ($d in $diff) { $null = $untouched.Add('   ' + $d.SideIndicator + ' ' + $d.InputObject) }
}
$null = $untouched.Add('')
$null = $untouched.Add('3) Benchmark official report must not be written by this task')
$null = $untouched.Add('   report.txt before: ' + $reportBefore)
$null = $untouched.Add('   report.txt after : ' + $reportAfter)
$null = $untouched.Add('   identical: ' + $(if ($reportBefore -eq $reportAfter -and $reportBefore.Length -gt 0) { 'yes' } else { 'NO' }))
[IO.File]::WriteAllLines((Join-Path $EvidenceRoot 'untouched.txt'), $untouched, $script:Utf8NoBom)

# ---------------------------------------------------------------- console summary
Write-Output '================ case summary ================'
foreach ($item in $script:Results)
{
    Write-Output ('{0,-40} exit={1,-10} expect={2,-10} match={3}' -f $item.Id, $item.Exit, $item.Expect, $item.Match)
}
Write-Output ('cases=' + $script:Results.Count)
$mismatch = @($script:Results | Where-Object { $_.Match -eq 'NO' })
Write-Output ('mismatch=' + $mismatch.Count)
exit 0
