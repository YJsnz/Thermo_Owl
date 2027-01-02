@echo off
REM Compile Thermo_Owl Windows skeleton (call gcc directly; no make/cmake here).
REM pushd to project root and use RELATIVE paths so gcc never sees non-ASCII args.
setlocal
pushd "%~dp0.." || exit /b 1
if not exist build mkdir build

echo [build] compiling thermo_owl.exe ...
gcc -std=c11 -Wall -Wextra -O2 -Ifirmware\include firmware\platform\windows\osal_windows.c firmware\app\main_windows.c -o build\thermo_owl.exe
if errorlevel 1 goto fail

echo [build] compiling test_osal.exe ...
gcc -std=c11 -Wall -Wextra -O2 -Ifirmware\include firmware\platform\windows\osal_windows.c firmware\tests\test_osal.c -o build\test_osal.exe
if errorlevel 1 goto fail

echo [build] compiling test_task_manager.exe ...
gcc -std=c11 -Wall -Wextra -O2 -Ifirmware\include -Ifirmware\runtime firmware\platform\windows\osal_windows.c firmware\runtime\task_manager.c firmware\tests\test_task_manager.c -o build\test_task_manager.exe
if errorlevel 1 goto fail

echo [build] compiling test_task_runtime.exe ...
gcc -std=c11 -Wall -Wextra -O2 -Ifirmware\include -Ifirmware\runtime firmware\platform\windows\osal_windows.c firmware\runtime\task_manager.c firmware\runtime\task_config.c firmware\runtime\task_runtime.c firmware\tests\test_task_runtime.c -o build\test_task_runtime.exe
if errorlevel 1 goto fail

echo [build] compiling test_scheduler.exe ...
gcc -std=c11 -Wall -Wextra -O2 -Ifirmware\include -Ifirmware\ads firmware\ads\ads_heap.c firmware\ads\sched_core.c firmware\ads\sched_common.c firmware\ads\sched_fifo.c firmware\ads\sched_fp.c firmware\ads\sched_edf.c firmware\ads\sched_ads.c firmware\tests\test_scheduler.c -o build\test_scheduler.exe
if errorlevel 1 goto fail

echo [build] compiling test_sched_exec.exe ...
gcc -std=c11 -Wall -Wextra -O2 -Ifirmware\include -Ifirmware\runtime -Ifirmware\ads firmware\platform\windows\osal_windows.c firmware\runtime\task_manager.c firmware\runtime\task_config.c firmware\runtime\sched_exec.c firmware\ads\ads_heap.c firmware\ads\sched_core.c firmware\ads\sched_common.c firmware\ads\sched_fifo.c firmware\ads\sched_fp.c firmware\ads\sched_edf.c firmware\ads\sched_ads.c firmware\tests\test_sched_exec.c -o build\test_sched_exec.exe
if errorlevel 1 goto fail

echo [build] compiling sim_main.exe ...
gcc -std=c11 -Wall -Wextra -O2 -Ifirmware\include -Ifirmware\ads -Ifirmware\ads\sim firmware\ads\ads_heap.c firmware\ads\sched_core.c firmware\ads\sched_common.c firmware\ads\sched_fifo.c firmware\ads\sched_fp.c firmware\ads\sched_edf.c firmware\ads\sched_ads.c firmware\ads\sim\sim_core.c firmware\ads\sim\sim_main.c -o build\sim_main.exe
if errorlevel 1 goto fail

echo [build] compiling test_sim.exe ...
gcc -std=c11 -Wall -Wextra -O2 -Ifirmware\include -Ifirmware\ads -Ifirmware\ads\sim firmware\ads\ads_heap.c firmware\ads\sched_core.c firmware\ads\sched_common.c firmware\ads\sched_fifo.c firmware\ads\sched_fp.c firmware\ads\sched_edf.c firmware\ads\sched_ads.c firmware\ads\sim\sim_core.c firmware\tests\test_sim.c -o build\test_sim.exe
if errorlevel 1 goto fail

echo [build] compiling test_osal_openharmony.exe ...
gcc -std=c11 -Wall -Wextra -Werror -O2 -Ifirmware\include -Ifirmware\tests\mock_cmsis firmware\platform\openharmony\osal_openharmony.c firmware\tests\test_osal_openharmony.c -o build\test_osal_openharmony.exe
if errorlevel 1 goto fail

echo [build] compiling test_ads_bridge.exe ...
gcc -std=c11 -Wall -Wextra -Werror -O2 -Ifirmware\include -Ifirmware\runtime -Ifirmware\ads firmware\platform\windows\osal_windows.c firmware\runtime\task_manager.c firmware\runtime\task_config.c firmware\runtime\task_runtime.c firmware\runtime\ads_bridge.c firmware\runtime\owl_shared_state.c firmware\ads\ads_heap.c firmware\ads\sched_core.c firmware\ads\sched_common.c firmware\ads\sched_fifo.c firmware\ads\sched_fp.c firmware\ads\sched_edf.c firmware\ads\sched_ads.c firmware\tests\test_ads_bridge.c -o build\test_ads_bridge.exe
if errorlevel 1 goto fail

echo [build] compiling test_ads_enhanced.exe ...
gcc -std=c11 -Wall -Wextra -Werror -O2 -Ifirmware\include -Ifirmware\ads -Ifirmware\ads\sim firmware\ads\ads_heap.c firmware\ads\sched_core.c firmware\ads\sched_common.c firmware\ads\sched_fifo.c firmware\ads\sched_fp.c firmware\ads\sched_edf.c firmware\ads\sched_ads.c firmware\ads\sim\sim_core.c firmware\tests\test_ads_enhanced.c -o build\test_ads_enhanced.exe
if errorlevel 1 goto fail

echo [build] OK: thermo_owl, nine test executables, and sim_main
popd
goto :eof

:fail
echo [build] FAILED
popd
exit /b 1
