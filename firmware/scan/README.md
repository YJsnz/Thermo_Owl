# firmware/scan

管理可达区域、粗扫与复测规划、稳定等待和测温握手。取消后丢弃迟到响应。

## 已实现模块
- `scan_state_machine.{h,c}`：单点在途空间扫描状态机，覆盖未标定拦截、已取消 `scan_id` 拒绝、不可达点跳过（不钳位）、到位稳定等待、基于单调 `req_gen` 的新物温握手、过渡样本拒收、重试超限记缺测、墙钟预算结束、`uint32_t` 回绕安全与 `STOP` 后丢弃迟到回执。

## 主机验证

```powershell
gcc -std=c11 -O2 -Wall -Wextra -Werror -Ifirmware/scan -Ifirmware/core tests/host/scan_state_machine_test.c firmware/scan/scan_state_machine.c -o "$env:TEMP\scan_state_machine_test.exe"
& "$env:TEMP\scan_state_machine_test.exe"
```
