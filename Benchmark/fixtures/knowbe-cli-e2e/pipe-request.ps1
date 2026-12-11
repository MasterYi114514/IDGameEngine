## Protocol-level client used only by T145 e2e evidence gathering.
## It speaks the framing of the software contract section 9.2 directly over a named pipe:
##   u32 big-endian length prefix + UTF-8 JSON object, then reads one framed response.
## Reason for its existence: the knowbe CLI exposes no subcommand for "service.shutdown"
## and no subcommand for "kb.info", so those two methods can only be exercised below the CLI.
## ASCII only on purpose (PowerShell 5.1 reads BOM-less scripts as ANSI).
param(
    [Parameter(Mandatory = $true)][string]$PipeName,
    [Parameter(Mandatory = $true)][string]$BodyFile,
    [Parameter(Mandatory = $true)][string]$OutFile,
    [int]$TimeoutMs = 10000
)

$ErrorActionPreference = 'Stop'

$body = [IO.File]::ReadAllText($BodyFile, [Text.Encoding]::UTF8)
$payload = [Text.Encoding]::UTF8.GetBytes($body)
$length = $payload.Length
$prefix = [byte[]]@(
    [byte](($length -shr 24) -band 0xFF),
    [byte](($length -shr 16) -band 0xFF),
    [byte](($length -shr 8) -band 0xFF),
    [byte]($length -band 0xFF)
)

$pipe = New-Object System.IO.Pipes.NamedPipeClientStream('.', $PipeName, [System.IO.Pipes.PipeDirection]::InOut)
try
{
    $pipe.Connect($TimeoutMs)
}
catch
{
    "pipe-connect-failed: $($_.Exception.Message)" | Out-File -LiteralPath $OutFile -Encoding utf8
    exit 4
}

$pipe.ReadMode = [System.IO.Pipes.PipeTransmissionMode]::Byte
$pipe.Write($prefix, 0, 4)
$pipe.Write($payload, 0, $payload.Length)
$pipe.Flush()

$header = New-Object byte[] 4
$read = 0
while ($read -lt 4)
{
    $chunk = $pipe.Read($header, $read, 4 - $read)
    if ($chunk -le 0) { break }
    $read += $chunk
}
if ($read -lt 4)
{
    "pipe-read-failed: response header incomplete" | Out-File -LiteralPath $OutFile -Encoding utf8
    $pipe.Dispose()
    exit 4
}

$responseLength = ([int]$header[0] -shl 24) -bor ([int]$header[1] -shl 16) -bor ([int]$header[2] -shl 8) -bor [int]$header[3]
$buffer = New-Object byte[] $responseLength
$got = 0
while ($got -lt $responseLength)
{
    $chunk = $pipe.Read($buffer, $got, $responseLength - $got)
    if ($chunk -le 0) { break }
    $got += $chunk
}

$text = [Text.Encoding]::UTF8.GetString($buffer, 0, $got)
[IO.File]::WriteAllText($OutFile, $text, (New-Object Text.UTF8Encoding($false)))

$pipe.Dispose()
exit 0
