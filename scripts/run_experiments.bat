@echo off
setlocal
pushd "%~dp0.." || exit /b 1
call scripts\build_windows.bat || exit /b 1
if not exist experiments\results mkdir experiments\results
for %%P in (fifo fp edf ads) do (
  build\sim_main.exe %%P experiments\configs\task_set_s2_medium.json experiments\results\s2_%%P_seed2026.csv || exit /b 1
  build\sim_main.exe %%P experiments\configs\task_set_s3_overload.json experiments\results\s3_%%P_seed2026.csv || exit /b 1
)
py -m experiments.analyze experiments\results
if errorlevel 1 exit /b 1
popd
endlocal
