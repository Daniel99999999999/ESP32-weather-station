param(
    [Parameter(Mandatory = $true)]
    [ValidateSet('sd', 'png', 'https', 'integrated', 'stage1', 'stage1b', 'stage2', 'stage2b', 'stage3', 'stage4radar', 'stage4', 'stage5a')]
    [string] $Test,
    [ValidatePattern('^COM[0-9]+$')]
    [string] $Port = 'COM15',
    [ValidateRange(1, 1800)]
    [int] $Seconds = 600,
    [switch] $Reset,
    [ValidatePattern('^[a-zA-Z0-9+?\[\]\-]{1,8}$')]
    [string] $Send
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$logDir = Join-Path $root 'logs'
$control = Join-Path $root ".pio\map-diag-$Test-$Port.cmd.txt"

if ($Send) {
    [IO.File]::WriteAllText($control, $Send)
    return
}

[void][IO.Directory]::CreateDirectory($logDir)
$logPath = Join-Path $logDir "weather_maps_$Test.log"
$serial = [IO.Ports.SerialPort]::new($Port, 115200)
$serial.DtrEnable = $false
$serial.RtsEnable = $false
$serial.ReadTimeout = 500
$serial.WriteTimeout = 1000
$log = $null

try {
    $serial.Open()
    $log = [IO.File]::Open($logPath, [IO.FileMode]::Append, [IO.FileAccess]::Write, [IO.FileShare]::Read)
    [IO.File]::Delete($control)
    Write-Output "Capturing $Port at 115200 to $logPath"
    if ($Reset) {
        $serial.RtsEnable = $true
        Start-Sleep -Milliseconds 100
        $serial.RtsEnable = $false
    }

    $buffer = [byte[]]::new(4096)
    $tail = ''
    $probeAt = 0L
    $watch = [Diagnostics.Stopwatch]::StartNew()
    while ($watch.Elapsed.TotalSeconds -lt $Seconds) {
        if ([IO.File]::Exists($control)) {
            $command = [IO.File]::ReadAllText($control).Trim()
            [IO.File]::Delete($control)
            if ($command -eq 'q') { break }
            if ($command -match '^[a-zA-Z0-9+?\[\]\-]{1,8}$') {
                if ($command -ceq 'J') { $probeAt = [Diagnostics.Stopwatch]::GetTimestamp() }
                $serial.Write($command)
            }
        }

        try { $count = $serial.Read($buffer, 0, $buffer.Length) }
        catch [TimeoutException] { continue }
        $log.Write($buffer, 0, $count)
        $log.Flush()

        # Preserve every byte on disk; print only diagnostic lines to the host console.
        $lines = ($tail + [Text.Encoding]::ASCII.GetString($buffer, 0, $count)).Split("`n")
        for ($i = 0; $i -lt $lines.Length - 1; ++$i) {
            if ($lines[$i] -match '^\[PLAY\] probe .*state=(\d+)' -and $probeAt) {
                $delta = [Diagnostics.Stopwatch]::GetTimestamp() - $probeAt
                $us = [long](1000000.0 * $delta / [Diagnostics.Stopwatch]::Frequency)
                $measurement = "[HOST] probe rttUs=$us state=$($Matches[1])"
                $bytes = [Text.Encoding]::ASCII.GetBytes("`n$measurement`n")
                $log.Write($bytes, 0, $bytes.Length)
                $log.Flush()
                Write-Output $measurement
                $probeAt = 0L
            }
            if ($lines[$i] -match '\[(SD|PNG|HTTPS|MEM|DIAG|MAP|ANIM|PLAY|API|STORM)\]|^rst:|Guru Meditation') {
                Write-Output $lines[$i].TrimEnd("`r")
            }
        }
        $tail = $lines[-1]
    }
} finally {
    if ($log) { $log.Dispose() }
    $serial.Dispose()
}
