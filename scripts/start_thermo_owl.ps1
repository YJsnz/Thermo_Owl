<#
.SYNOPSIS
    Thermo_Owl 电脑端物联网与服务端一键启动脚本（Mosquitto + OwlLAB 前端 + FastAPI）。
.DESCRIPTION
    自动加载本机环境变量文件（不打印任何密钥）、检测并按需拉起 Mosquitto MQTT Broker、
    检查 web/dist 构建产物、启动 FastAPI 服务，并显示本机局域网 IP 与 NFC 配网提示。
    仅在退出时清理本次脚本自己启动的 Mosquitto 子进程，不会误杀用户原有服务。
#>
param(
    [string]$EnvFile = "",
    [string]$MosquittoConf = "",
    [int]$Port = 8000,
    [int]$MqttPort = 1883,
    [switch]$RebuildWeb,
    [switch]$NoBrowser,
    [switch]$CheckOnly
)

$ErrorActionPreference = "Stop"

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
Set-Location $RepoRoot

function Test-TcpPort {
    param(
        [string]$HostName = "127.0.0.1",
        [int]$TargetPort,
        [int]$TimeoutMs = 500
    )
    $client = New-Object System.Net.Sockets.TcpClient
    try {
        $iar = $client.BeginConnect($HostName, $TargetPort, $null, $null)
        $connected = $iar.AsyncWaitHandle.WaitOne($TimeoutMs, $false)
        if (-not $connected) { return $false }
        $client.EndConnect($iar) | Out-Null
        return $true
    } catch {
        return $false
    } finally {
        $client.Close()
    }
}

function Resolve-FirstExisting {
    param([string[]]$Candidates)
    foreach ($c in $Candidates) {
        if ($c -and (Test-Path -LiteralPath $c -PathType Leaf)) {
            return (Resolve-Path -LiteralPath $c).Path
        }
    }
    return ""
}

function Get-LanIPv4List {
    try {
        $ips = Get-NetIPAddress -AddressFamily IPv4 -ErrorAction Stop |
            Where-Object {
                $_.IPAddress -notlike "127.*" -and
                $_.IPAddress -notlike "169.254.*" -and
                $_.InterfaceAlias -notmatch "Loopback|vEthernet|WSL|Hyper-V|Docker|VMware|VirtualBox|Tailscale|ZeroTier|Clash|Mihomo|TAP|TUN"
            } |
            Sort-Object -Property InterfaceMetric, IPAddress |
            Select-Object -Property InterfaceAlias, IPAddress
        return @($ips)
    } catch {
        return @()
    }
}

function Load-EnvFile {
    param([string]$Path)
    if (-not $Path -or -not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        return $false
    }
    $count = 0
    Get-Content -LiteralPath $Path -Encoding UTF8 | ForEach-Object {
        $line = $_.Trim()
        if (-not $line -or $line.StartsWith("#")) { return }
        $idx = $line.IndexOf("=")
        if ($idx -le 0) { return }
        $k = $line.Substring(0, $idx).Trim()
        $v = $line.Substring($idx + 1).Trim()
        if ($v.Length -ge 2) {
            if (($v.StartsWith('"') -and $v.EndsWith('"')) -or ($v.StartsWith("'") -and $v.EndsWith("'"))) {
                $v = $v.Substring(1, $v.Length - 2)
            }
        }
        Set-Item -Path "Env:$k" -Value $v
        $count += 1
    }
    Write-Host "[OwlLAB] Loaded $count env entries from $Path (secrets hidden)" -ForegroundColor Cyan
    return $true
}

function Find-MosquittoExe {
    $cmd = Get-Command "mosquitto" -ErrorAction SilentlyContinue
    if ($cmd -and $cmd.Source) { return $cmd.Source }
    $defaultPath = "C:\Program Files\mosquitto\mosquitto.exe"
    if (Test-Path -LiteralPath $defaultPath -PathType Leaf) { return $defaultPath }
    return ""
}

function Check-MqttFirewallRule {
    param([int]$TargetPort)
    try {
        $rules = Get-NetFirewallRule -ErrorAction Stop | Where-Object {
            $_.Enabled -eq "True" -and $_.Direction -eq "Inbound" -and $_.Action -eq "Allow" -and
            ($_.DisplayName -eq "ThermoOwl MQTT $TargetPort" -or $_.DisplayName -like "*MQTT*$TargetPort*" -or $_.DisplayName -like "*$TargetPort*")
        }
        if ($rules) {
            Write-Host "[MQTT] Firewall rule detected for port $TargetPort." -ForegroundColor DarkGreen
            return $true
        }
    } catch {
        # Skip silently when non-admin or firewall cmdlet unavailable
    }
    Write-Host "[WARN] No obvious inbound firewall rule found for TCP $TargetPort. If BearPi cannot connect, allow port $TargetPort in Windows Firewall (Admin PowerShell)." -ForegroundColor Yellow
    return $false
}

Write-Host "========================================================" -ForegroundColor Cyan
Write-Host "  Thermo_Owl LAN IoT & Workbench Launcher" -ForegroundColor Cyan
Write-Host "  Repo: $RepoRoot" -ForegroundColor DarkCyan
Write-Host "========================================================" -ForegroundColor Cyan

# 1. Resolve & load environment file
$resolvedEnv = ""
if ($EnvFile) {
    $resolvedEnv = Resolve-FirstExisting @($EnvFile)
    if (-not $resolvedEnv) {
        Write-Host "[WARN] Specified EnvFile not found: $EnvFile" -ForegroundColor Yellow
    }
} else {
    $resolvedEnv = Resolve-FirstExisting @(
        (Join-Path $HOME ".thermo_owl\server.env.local"),
        (Join-Path $RepoRoot "server\.env.local")
    )
}
if (-not (Load-EnvFile -Path $resolvedEnv)) {
    Write-Host "[WARN] No server.env.local found; using current process environment." -ForegroundColor Yellow
}
if ($env:THERMO_ALLOWED_DEVICES) {
    Write-Host "[OwlLAB] Allowed devices: $env:THERMO_ALLOWED_DEVICES" -ForegroundColor Cyan
} else {
    Write-Host "[WARN] THERMO_ALLOWED_DEVICES is not set." -ForegroundColor Yellow
}

# 2. Show LAN IPv4 addresses & NFC provisioning hints
$lanIps = Get-LanIPv4List
Write-Host ""
Write-Host "[LAN] Local IPv4 addresses for BearPi MQTT Broker:" -ForegroundColor White
if ($lanIps.Count -gt 0) {
    foreach ($entry in $lanIps) {
        Write-Host ("  - {0,-20} {1}:{2}" -f $entry.InterfaceAlias, $entry.IPAddress, $MqttPort) -ForegroundColor Green
    }
} else {
    Write-Host "  - (No active LAN IPv4 detected; check Wi-Fi/hotspot connection)" -ForegroundColor Yellow
}
Write-Host "[NFC] BearPi tips: connect PC and phone hotspot on 2.4GHz; set Broker IP above and port $MqttPort." -ForegroundColor DarkGray
Write-Host "[WEB] Workbench URL: http://127.0.0.1:$Port" -ForegroundColor DarkGray
Write-Host ""

# 3. Resolve Mosquitto config & check port
$resolvedMosqConf = ""
if ($MosquittoConf) {
    $resolvedMosqConf = Resolve-FirstExisting @($MosquittoConf)
} else {
    $resolvedMosqConf = Resolve-FirstExisting @(
        (Join-Path $HOME ".thermo_owl\mosquitto\mosquitto.conf"),
        (Join-Path $RepoRoot "config\mqtt\mosquitto.conf")
    )
}
$mosqExe = Find-MosquittoExe
$startedMosqProc = $null
$mqttListening = Test-TcpPort -HostName "127.0.0.1" -TargetPort $MqttPort

if ($mqttListening) {
    Write-Host "[MQTT] Port $MqttPort is already listening; reusing running broker." -ForegroundColor Green
} else {
    Write-Host "[MQTT] Port $MqttPort is NOT listening." -ForegroundColor Yellow
    if ($mosqExe) {
        Write-Host "[MQTT] Binary: $mosqExe" -ForegroundColor DarkGray
    } else {
        Write-Host "[WARN] mosquitto.exe not found (install via: winget install EclipseFoundation.Mosquitto)" -ForegroundColor Yellow
    }
    if ($resolvedMosqConf) {
        Write-Host "[MQTT] Config: $resolvedMosqConf" -ForegroundColor DarkGray
    } else {
        Write-Host "[WARN] mosquitto.conf not found under ~/.thermo_owl/mosquitto/ or config/mqtt/" -ForegroundColor Yellow
    }
}
Check-MqttFirewallRule -TargetPort $MqttPort | Out-Null

# 4. Check Web build artifact
$webDir = Join-Path $RepoRoot "web"
$webDistIndex = Join-Path $webDir "dist\index.html"
$webExists = Test-Path -LiteralPath $webDistIndex -PathType Leaf
if ($webExists) {
    Write-Host "[WEB] dist/index.html is ready." -ForegroundColor Green
} else {
    Write-Host "[WEB] dist/index.html not found (FastAPI will fall back to legacy page unless built)." -ForegroundColor Yellow
}

# 5. Check FastAPI port
$apiListening = Test-TcpPort -HostName "127.0.0.1" -TargetPort $Port
if ($apiListening) {
    Write-Host "[API] Port $Port is already listening." -ForegroundColor Green
} else {
    Write-Host "[API] Port $Port is free and ready to start." -ForegroundColor Cyan
}

if ($CheckOnly) {
    Write-Host ""
    Write-Host "[CheckOnly] Diagnostics complete; no processes were started." -ForegroundColor Cyan
    exit 0
}

try {
    # Start Mosquitto if needed
    if (-not $mqttListening -and $mosqExe -and $resolvedMosqConf) {
        $dataDir = Join-Path $RepoRoot "data"
        if (-not (Test-Path -LiteralPath $dataDir)) {
            New-Item -ItemType Directory -Path $dataDir -Force | Out-Null
        }
        $mosqLog = Join-Path $dataDir "mosquitto.log"
        Write-Host "[MQTT] Starting Mosquitto broker (log: $mosqLog)..." -ForegroundColor Green
        $startedMosqProc = Start-Process -FilePath $mosqExe `
            -ArgumentList @("-c", $resolvedMosqConf, "-v") `
            -RedirectStandardOutput $mosqLog `
            -RedirectStandardError (Join-Path $dataDir "mosquitto.err.log") `
            -WindowStyle Minimized `
            -PassThru
        $ready = $false
        for ($i = 0; $i -lt 25; $i++) {
            Start-Sleep -Milliseconds 200
            if (Test-TcpPort -HostName "127.0.0.1" -TargetPort $MqttPort) {
                $ready = $true
                break
            }
            if ($startedMosqProc.HasExited) { break }
        }
        if ($ready) {
            Write-Host "[MQTT] Broker is ready on port $MqttPort (PID $($startedMosqProc.Id))." -ForegroundColor Green
        } else {
            Write-Host "[WARN] Mosquitto did not open port $MqttPort in time; check $mosqLog" -ForegroundColor Yellow
        }
    }

    # Build web dist if missing or explicitly requested
    if ($RebuildWeb -or -not $webExists) {
        $nodeModules = Join-Path $webDir "node_modules"
        if (Test-Path -LiteralPath $nodeModules) {
            Write-Host "[WEB] Running npm.cmd run build..." -ForegroundColor Green
            Push-Location $webDir
            try {
                & npm.cmd run build
                if ($LASTEXITCODE -ne 0) {
                    Write-Host "[WARN] Web build exited with code $LASTEXITCODE." -ForegroundColor Yellow
                }
            } finally {
                Pop-Location
            }
        } else {
            Write-Host "[WARN] web/node_modules missing; run 'cd web; npm ci' to build the OwlLAB UI." -ForegroundColor Yellow
        }
    }

    # If FastAPI already running, optionally open browser and exit cleanly
    $targetUrl = "http://127.0.0.1:$Port"
    if ($apiListening) {
        Write-Host "[API] Reusing existing FastAPI server at $targetUrl" -ForegroundColor Green
        if (-not $NoBrowser) {
            Start-Process $targetUrl | Out-Null
        }
        exit 0
    }

    # Background health-check helper to open browser once FastAPI is ready
    $browserJob = $null
    if (-not $NoBrowser) {
        $healthUrl = "$targetUrl/api/v1/health"
        $browserJob = Start-Job -ScriptBlock {
            param($hUrl, $openUrl)
            for ($i = 0; $i -lt 40; $i++) {
                try {
                    $resp = Invoke-WebRequest -Uri $hUrl -TimeoutSec 1 -UseBasicParsing
                    if ($resp.StatusCode -eq 200) {
                        Start-Process $openUrl | Out-Null
                        return
                    }
                } catch {
                    # wait for server startup
                }
                Start-Sleep -Milliseconds 300
            }
        } -ArgumentList $healthUrl, $targetUrl
    }

    Write-Host "[API] Starting FastAPI on $targetUrl (Ctrl+C to stop)..." -ForegroundColor Green
    & py -m uvicorn server.app.main:app --host 127.0.0.1 --port $Port
    $exitCode = $LASTEXITCODE

    if ($browserJob) {
        Stop-Job -Job $browserJob -ErrorAction SilentlyContinue | Out-Null
        Remove-Job -Job $browserJob -Force -ErrorAction SilentlyContinue | Out-Null
    }
    exit $exitCode
} finally {
    if ($startedMosqProc -and -not $startedMosqProc.HasExited) {
        Write-Host "[MQTT] Stopping Mosquitto started by this launcher (PID $($startedMosqProc.Id))..." -ForegroundColor DarkGray
        Stop-Process -Id $startedMosqProc.Id -Force -ErrorAction SilentlyContinue
    }
}
