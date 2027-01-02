@echo off
REM Build then run OSAL + task_manager + task_runtime tests; return non-zero if any fails.
setlocal
call "%~dp0build_windows.bat" || exit /b 1
pushd "%~dp0.." || exit /b 1
set "RC=0"
echo === test_osal ===
build\test_osal.exe
if errorlevel 1 set "RC=1"
echo === test_task_manager ===
build\test_task_manager.exe
if errorlevel 1 set "RC=1"
echo === test_task_runtime ===
build\test_task_runtime.exe
if errorlevel 1 set "RC=1"
echo === test_scheduler ===
build\test_scheduler.exe
if errorlevel 1 set "RC=1"
echo === test_sched_exec ===
build\test_sched_exec.exe
if errorlevel 1 set "RC=1"
echo === test_sim ===
build\test_sim.exe
if errorlevel 1 set "RC=1"
echo === test_osal_openharmony ===
build\test_osal_openharmony.exe
if errorlevel 1 set "RC=1"
echo === test_ads_bridge ===
build\test_ads_bridge.exe
if errorlevel 1 set "RC=1"
echo === test_ads_enhanced ===
build\test_ads_enhanced.exe
if errorlevel 1 set "RC=1"
popd
echo [test] combined exit code = %RC%
endlocal & exit /b %RC%
