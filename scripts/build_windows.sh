#!/usr/bin/env bash
# Compile Thermo_Owl Windows skeleton (Git Bash / MSYS2, gcc directly).
# cd to project root and use RELATIVE paths so gcc never receives non-ASCII args.
set -e
cd "$(cd "$(dirname "$0")/.." && pwd)"
mkdir -p build

echo "[build] compiling thermo_owl.exe ..."
gcc -std=c11 -Wall -Wextra -O2 -Ifirmware/include \
    firmware/platform/windows/osal_windows.c firmware/app/main_windows.c \
    -o build/thermo_owl.exe

echo "[build] compiling test_osal.exe ..."
gcc -std=c11 -Wall -Wextra -O2 -Ifirmware/include \
    firmware/platform/windows/osal_windows.c firmware/tests/test_osal.c \
    -o build/test_osal.exe

echo "[build] compiling test_task_manager.exe ..."
gcc -std=c11 -Wall -Wextra -O2 -Ifirmware/include -Ifirmware/runtime \
    firmware/platform/windows/osal_windows.c firmware/runtime/task_manager.c firmware/tests/test_task_manager.c \
    -o build/test_task_manager.exe

echo "[build] compiling test_task_runtime.exe ..."
gcc -std=c11 -Wall -Wextra -O2 -Ifirmware/include -Ifirmware/runtime \
    firmware/platform/windows/osal_windows.c firmware/runtime/task_manager.c \
    firmware/runtime/task_config.c firmware/runtime/task_runtime.c \
    firmware/tests/test_task_runtime.c \
    -o build/test_task_runtime.exe

echo "[build] compiling test_scheduler.exe ..."
gcc -std=c11 -Wall -Wextra -O2 -Ifirmware/include -Ifirmware/ads \
    firmware/ads/ads_heap.c firmware/ads/sched_core.c firmware/ads/sched_common.c firmware/ads/sched_fifo.c firmware/ads/sched_fp.c firmware/ads/sched_edf.c firmware/ads/sched_ads.c firmware/tests/test_scheduler.c \
    -o build/test_scheduler.exe

echo "[build] compiling test_sched_exec.exe ..."
gcc -std=c11 -Wall -Wextra -O2 -Ifirmware/include -Ifirmware/runtime -Ifirmware/ads \
    firmware/platform/windows/osal_windows.c firmware/runtime/task_manager.c \
    firmware/runtime/task_config.c firmware/runtime/sched_exec.c \
    firmware/ads/ads_heap.c firmware/ads/sched_core.c firmware/ads/sched_common.c firmware/ads/sched_fifo.c firmware/ads/sched_fp.c firmware/ads/sched_edf.c firmware/ads/sched_ads.c \
    firmware/tests/test_sched_exec.c \
    -o build/test_sched_exec.exe

echo "[build] OK: build/thermo_owl.exe, build/test_osal.exe, build/test_task_manager.exe, build/test_task_runtime.exe, build/test_scheduler.exe, build/test_sched_exec.exe"
