param(
    [string]$Port = "COM9",
    [int]$Baud = 115200,
    [switch]$ShowPong
)

$ErrorActionPreference = "Stop"

$sp = New-Object System.IO.Ports.SerialPort $Port, $Baud, None, 8, one
$sp.ReadTimeout = 100
$sp.DtrEnable = $false
$sp.RtsEnable = $false
$sp.Open()

function Get-UnixSeconds {
    return [uint32][Math]::Floor(([DateTime]::UtcNow - [DateTime]'1970-01-01').TotalSeconds)
}

function Get-NextSession {
    $nowSec = Get-UnixSeconds
    if ($script:session -lt $nowSec) {
        $script:session = $nowSec
    }
    $sid = $script:session
    if ($script:session -lt [uint32]::MaxValue) {
        $script:session++
    }
    return $sid
}

$session = Get-UnixSeconds
$autoPing = $true
$pingIntervalMs = 1500
$sw = [System.Diagnostics.Stopwatch]::StartNew()
$nextPingMs = $pingIntervalMs
$rxBuf = ""
$lineBuf = ""

Write-Host "=== Thermo_Owl ESP32 Gimbal Console ($Port @ $Baud) ===" -ForegroundColor Cyan
Write-Host "Shortcuts: init | rearm | h (HOME) | g <pan> <tilt> (GOTO) | sq [laps] | spd <20..120> | s (STOP) | ping on/off | q (quit)" -ForegroundColor DarkGray
Write-Host "Auto PING every 1.5s is ON (keeps 5s watchdog alive while you type)." -ForegroundColor DarkGray
Write-Host "> " -NoNewline

function Send-Raw([string]$cmd) {
    $sp.WriteLine($cmd)
}

function Flush-Rx {
    $chunk = $sp.ReadExisting()
    if (-not $chunk) { return }
    $script:rxBuf += $chunk
    while ($script:rxBuf -match "([^\r\n]*)\r?\n") {
        $t = $matches[1].Trim()
        $script:rxBuf = $script:rxBuf.Substring($matches[0].Length)
        if ($t -match "^OK ARM session=(\d+)$") {
            $ackSid = [uint32]$matches[1]
            if ($ackSid -ge $script:session -and $ackSid -lt [uint32]::MaxValue) {
                $script:session = $ackSid + 1
            }
        }
        if ($t -and ($ShowPong -or $t -ne "OK PONG")) {
            Write-Host ""
            Write-Host $t -ForegroundColor Green
            Write-Host ("> " + $script:lineBuf) -NoNewline
        }
    }
}

try {
    while ($true) {
        Flush-Rx

        if ($autoPing -and $sw.ElapsedMilliseconds -ge $nextPingMs) {
            Send-Raw "PING"
            $nextPingMs = $sw.ElapsedMilliseconds + $pingIntervalMs
        }

        if ([Console]::KeyAvailable) {
            $k = [Console]::ReadKey($true)
            if ($k.Key -eq [ConsoleKey]::Enter) {
                Write-Host ""
                $inputCmd = $lineBuf.Trim()
                $lineBuf = ""

                if ($inputCmd -eq "") {
                    Write-Host "> " -NoNewline
                    continue
                }

                $lower = $inputCmd.ToLowerInvariant()
                if ($lower -eq "q" -or $lower -eq "exit") {
                    Send-Raw "STOP"
                    Start-Sleep -Milliseconds 150
                    Flush-Rx
                    break
                } elseif ($lower -eq "init") {
                    $script:rxBuf = ""
                    Send-Raw "CAL_DEFAULT VERIFIED"
                    $calOk = $false
                    $waitSw = [System.Diagnostics.Stopwatch]::StartNew()
                    while ($waitSw.ElapsedMilliseconds -lt 600) {
                        $chunk = $sp.ReadExisting()
                        if ($chunk) {
                            $script:rxBuf += $chunk
                            while ($script:rxBuf -match "([^\r\n]*)\r?\n") {
                                $t = $matches[1].Trim()
                                $script:rxBuf = $script:rxBuf.Substring($matches[0].Length)
                                if ($t -match "^OK CAL_DEFAULT\b") { $calOk = $true }
                                if ($t -and ($ShowPong -or $t -ne "OK PONG")) {
                                    Write-Host ""
                                    Write-Host $t -ForegroundColor Green
                                    Write-Host ("> " + $script:lineBuf) -NoNewline
                                }
                            }
                        }
                        if ($calOk) { break }
                        Start-Sleep -Milliseconds 20
                    }
                    if ($calOk) {
                        Send-Raw ("ARM " + (Get-NextSession))
                    } else {
                        Write-Host "[console] CAL_DEFAULT did not succeed; skipped ARM" -ForegroundColor Red
                    }
                } elseif ($lower -eq "rearm") {
                    Send-Raw ("ARM " + (Get-NextSession))
                } elseif ($lower -eq "h" -or $lower -eq "home") {
                    Send-Raw "HOME"
                } elseif ($lower -eq "s") {
                    Send-Raw "STOP"
                } elseif ($lower -eq "ping on") {
                    $autoPing = $true
                    $nextPingMs = $sw.ElapsedMilliseconds + 100
                    Write-Host "[console] auto PING ON" -ForegroundColor Yellow
                } elseif ($lower -eq "ping off") {
                    $autoPing = $false
                    Write-Host "[console] auto PING OFF" -ForegroundColor Yellow
                } elseif ($lower -match "^g\s+(.+)$") {
                    Send-Raw ("GOTO " + $matches[1])
                } elseif ($lower -match "^spd\s+(.+)$") {
                    Send-Raw ("SQSPEED " + $matches[1])
                } elseif ($lower -match "^sq(\s+.+)?$") {
                    $arg = if ($matches[1]) { $matches[1] } else { "" }
                    Send-Raw ("SQUARE" + $arg)
                } else {
                    Send-Raw $inputCmd
                }
                Write-Host "> " -NoNewline
            } elseif ($k.Key -eq [ConsoleKey]::Backspace) {
                if ($lineBuf.Length -gt 0) {
                    $lineBuf = $lineBuf.Substring(0, $lineBuf.Length - 1)
                    Write-Host "`b `b" -NoNewline
                }
            } elseif ($k.KeyChar -ne [char]0) {
                $lineBuf += $k.KeyChar
                Write-Host $k.KeyChar -NoNewline
            }
        }

        Start-Sleep -Milliseconds 20
    }
} finally {
    if ($sp.IsOpen) {
        try { $sp.WriteLine("STOP") } catch {}
        $sp.Close()
    }
    Write-Host "`n[console] Closed $Port." -ForegroundColor Cyan
}
