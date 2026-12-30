# Thermo_Owl: one-click build & test on Windows (run in a NORMAL terminal).
# Usage: powershell -ExecutionPolicy Bypass -File scripts\build_and_test.ps1
$ErrorActionPreference = 'Stop'
Set-Location -Path (Join-Path $PSScriptRoot '..')
New-Item -ItemType Directory -Force -Path 'build' | Out-Null

Write-Host '[env] gcc version:' -ForegroundColor Cyan
$gcc = Get-Command gcc -ErrorAction SilentlyContinue
if (-not $gcc) { throw 'gcc not found in PATH. Install MSYS2/MinGW-w64 and add its bin directory to PATH.' }
& gcc --version | Select-Object -First 1

function Invoke-Gcc([string]$outFile, [string[]]$inc, [string[]]$sources) {
    # NOTE: must build an explicit array; a single-element pipeline result becomes
    # a plain string, and splatting a string expands it character by character.
    $gccArgs = @('-std=c11', '-Wall', '-Wextra', '-O2')
    foreach ($dir in $inc) { $gccArgs += "-I$dir" }
    $gccArgs += $sources
    $gccArgs += @('-o', $outFile)
    & gcc @gccArgs
    if ($LASTEXITCODE -ne 0) { throw "compile failed: $outFile (exit $LASTEXITCODE)" }
}

Write-Host '[build] thermo_owl.exe' -ForegroundColor Cyan
Invoke-Gcc 'build/thermo_owl.exe' @('firmware/include') @('firmware/platform/windows/osal_windows.c', 'firmware/app/main_windows.c')

Write-Host '[build] test_osal.exe' -ForegroundColor Cyan
Invoke-Gcc 'build/test_osal.exe' @('firmware/include') @('firmware/platform/windows/osal_windows.c', 'firmware/tests/test_osal.c')

Write-Host '[build] test_task_manager.exe' -ForegroundColor Cyan
Invoke-Gcc 'build/test_task_manager.exe' @('firmware/include', 'firmware/runtime') @('firmware/platform/windows/osal_windows.c', 'firmware/runtime/task_manager.c', 'firmware/tests/test_task_manager.c')

Write-Host '[build] test_task_runtime.exe' -ForegroundColor Cyan
Invoke-Gcc 'build/test_task_runtime.exe' @('firmware/include', 'firmware/runtime') @('firmware/platform/windows/osal_windows.c', 'firmware/runtime/task_manager.c', 'firmware/runtime/task_config.c', 'firmware/runtime/task_runtime.c', 'firmware/tests/test_task_runtime.c')

Write-Host '[build] test_scheduler.exe' -ForegroundColor Cyan
Invoke-Gcc 'build/test_scheduler.exe' @('firmware/include', 'firmware/ads') @('firmware/ads/ads_heap.c', 'firmware/ads/sched_core.c', 'firmware/ads/sched_common.c', 'firmware/ads/sched_fifo.c', 'firmware/ads/sched_fp.c', 'firmware/ads/sched_edf.c', 'firmware/ads/sched_ads.c', 'firmware/tests/test_scheduler.c')

Write-Host '[run] thermo_owl.exe' -ForegroundColor Cyan
& .\build\thermo_owl.exe

$failed = $false
Write-Host '[test] test_osal.exe' -ForegroundColor Cyan
& .\build\test_osal.exe
if ($LASTEXITCODE -ne 0) { $failed = $true; Write-Host "[test] test_osal FAILED ($LASTEXITCODE)" -ForegroundColor Red }

Write-Host '[test] test_task_manager.exe' -ForegroundColor Cyan
& .\build\test_task_manager.exe
if ($LASTEXITCODE -ne 0) { $failed = $true; Write-Host "[test] test_task_manager FAILED ($LASTEXITCODE)" -ForegroundColor Red }

Write-Host '[test] test_task_runtime.exe' -ForegroundColor Cyan
& .\build\test_task_runtime.exe
if ($LASTEXITCODE -ne 0) { $failed = $true; Write-Host "[test] test_task_runtime FAILED ($LASTEXITCODE)" -ForegroundColor Red }

Write-Host '[test] test_scheduler.exe' -ForegroundColor Cyan
& .\build\test_scheduler.exe
if ($LASTEXITCODE -ne 0) { $failed = $true; Write-Host "[test] test_scheduler FAILED ($LASTEXITCODE)" -ForegroundColor Red }

if ($failed) { throw 'one or more tests FAILED' }
Write-Host '[done] build & test OK' -ForegroundColor Green
