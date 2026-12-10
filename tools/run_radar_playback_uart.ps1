param(
    [ValidatePattern('^COM[0-9]+$')] [string] $Port = 'COM15',
    [ValidateRange(1, 200)] [int] $FramesPerSpeed = 40,
    [switch] $HistoryReady
)

$ErrorActionPreference = 'Stop'
$recorder = Join-Path $PSScriptRoot 'record_map_diag_uart.ps1'
$log = Join-Path (Split-Path $PSScriptRoot) 'logs/weather_maps_stage2b.log'

function Send-Radar([string] $Keys) {
    & $recorder -Test stage2b -Port $Port -Send $Keys
}

function Wait-Change([scriptblock] $Condition, [int] $MaxSeconds) {
    $deadline = (Get-Date).AddSeconds($MaxSeconds)
    do {
        if (& $Condition) { return }
        Start-Sleep -Milliseconds 500
    } while ((Get-Date) -lt $deadline)
    throw 'Timed out waiting for the recorder. Check the UART log and device state.'
}

$initial = (Get-Content $log | Measure-Object).Count
if (-not $HistoryReady) {
    Send-Radar 'mrH'
    Wait-Change {
        (Get-Content $log | Select-Object -Skip $initial | Select-String '\[MAP\] history complete=(?:[2-9]|1[0-3])/').Count -gt 0
    } 300
}

$playStarted = $false
try {
    Send-Radar 'P'
    $playStarted = $true
    foreach ($period in 750, 500, 1000) {
        $seq = 0
        Wait-Change {
            $section = Get-Content $log | Select-Object -Skip $initial
            if ($section -match '^rst:|Guru Meditation') { throw 'Device reset during playback.' }
            $frames = ($section | Select-String "\[PLAY\] frame=[1-9]\d* .*set=$period ").Count
            if ($frames -ge $FramesPerSpeed) { return $true }
            if (($script:seq++ % 5) -eq 1) { Send-Radar 'J' }
            return $false
        } 100
        Write-Output "$FramesPerSpeed complete playback records at $period ms"
        if ($period -ne 1000) { Send-Radar 'S' }
    }
} finally {
    if ($playStarted) { Send-Radar 'P' }
}
