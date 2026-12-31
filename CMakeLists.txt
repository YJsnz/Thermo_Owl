# Thermo_Owl 通用构建（供有 cmake 的环境使用；本机无 cmake，请用 scripts/build_windows.*）
cmake_minimum_required(VERSION 3.16)
project(thermo_owl C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# 平台层：Windows（第二阶段替换为 platform/openharmony 实现）
add_library(platform_windows firmware/platform/windows/osal_windows.c)
target_include_directories(platform_windows PUBLIC firmware/include)
if(MSVC)
    target_compile_options(platform_windows PRIVATE /W4)
else()
    target_compile_options(platform_windows PRIVATE -Wall -Wextra)
endif()

# Runtime 任务管理器 + 九任务配置/依赖编排（M1 第一批 + 第二批）
add_library(owl_runtime
    firmware/runtime/task_manager.c
    firmware/runtime/task_config.c
    firmware/runtime/task_runtime.c
)
target_include_directories(owl_runtime PUBLIC firmware/include firmware/runtime)
target_link_libraries(owl_runtime PUBLIC platform_windows)

# 骨架入口
add_executable(thermo_owl firmware/app/main_windows.c)
target_link_libraries(thermo_owl PRIVATE platform_windows)

# ADS scheduler core (M2-1A only; independent from M1 Runtime)
add_library(owl_ads
    firmware/ads/ads_heap.c
    firmware/ads/sched_core.c
    firmware/ads/sched_common.c
    firmware/ads/sched_fifo.c
    firmware/ads/sched_fp.c
    firmware/ads/sched_edf.c
    firmware/ads/sched_ads.c
)
target_include_directories(owl_ads PUBLIC firmware/include firmware/ads)
if(MSVC)
    target_compile_options(owl_ads PRIVATE /W4)
else()
    target_compile_options(owl_ads PRIVATE -Wall -Wextra)
endif()

# ADS real execution layer (M2 batch 2; independent thread driving scheduler core)
add_library(owl_sched_exec firmware/runtime/sched_exec.c)
target_include_directories(owl_sched_exec PUBLIC firmware/include firmware/runtime firmware/ads)
target_link_libraries(owl_sched_exec PUBLIC owl_ads owl_runtime platform_windows)
if(MSVC)
    target_compile_options(owl_sched_exec PRIVATE /W4)
else()
    target_compile_options(owl_sched_exec PRIVATE -Wall -Wextra)
endif()

# 测试
add_executable(test_osal firmware/tests/test_osal.c)
target_link_libraries(test_osal PRIVATE platform_windows)

add_executable(test_task_manager firmware/tests/test_task_manager.c)
target_link_libraries(test_task_manager PRIVATE owl_runtime platform_windows)

add_executable(test_task_runtime firmware/tests/test_task_runtime.c)
target_link_libraries(test_task_runtime PRIVATE owl_runtime platform_windows)

add_executable(test_scheduler firmware/tests/test_scheduler.c)
target_link_libraries(test_scheduler PRIVATE owl_ads)

add_executable(test_sched_exec firmware/tests/test_sched_exec.c)
target_link_libraries(test_sched_exec PRIVATE owl_sched_exec)

add_library(owl_sim firmware/ads/sim/sim_core.c)
target_include_directories(owl_sim PUBLIC firmware/include firmware/ads firmware/ads/sim)
target_link_libraries(owl_sim PUBLIC owl_ads)
add_executable(sim_main firmware/ads/sim/sim_main.c)
target_link_libraries(sim_main PRIVATE owl_sim)
add_executable(test_sim firmware/tests/test_sim.c)
target_link_libraries(test_sim PRIVATE owl_sim)

enable_testing()
add_test(NAME osal_smoke COMMAND test_osal)
add_test(NAME task_manager COMMAND test_task_manager)
add_test(NAME task_runtime COMMAND test_task_runtime)
add_test(NAME scheduler COMMAND test_scheduler)
add_test(NAME sched_exec COMMAND test_sched_exec)
add_test(NAME sim COMMAND test_sim)
