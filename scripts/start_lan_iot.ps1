param(
  [string]$EnvFile = "server\.env.local"
)

$ErrorActionPreference = "Stop"

if (Test-Path $EnvFile) {
  Get-Content $EnvFile | ForEach-Object {
    $line = $_.Trim()
    if (-not $line -or $line.StartsWith("#")) { return }
    $idx = $line.IndexOf("=")
    if ($idx -gt 0) {
      $k = $line.Substring(0, $idx).Trim()
      $v = $line.Substring($idx + 1).Trim()
      Set-Item -Path "Env:$k" -Value $v
    }
  }
  Write-Host "[OwlLAB] Loaded env from $EnvFile" -ForegroundColor Cyan
} else {
  Write-Host "[OwlLAB] $EnvFile not found; using current process environment." -ForegroundColor Yellow
}

Write-Host "[OwlLAB] Starting FastAPI on http://127.0.0.1:8000 ..." -ForegroundColor Green
py -m uvicorn server.app.main:app --host 127.0.0.1 --port 8000
