# firmware/scan

管理可达区域、粗扫与复测规划、稳定等待和测温握手。取消后丢弃迟到响应。

## 已实现模块
- `scan_state_machine.{h,c}`：单点在途空间扫描状态机，覆盖未标定拦截、已取消 `scan_id` 拒绝、不可达点跳过（不钳位）、到位稳定等待、每次测量与重试唯一 `req_gen` 握手、严格样本校验（`OWL_CENTI_C`、`boot_id`、合理温度范围、非未来时标与过渡样本拒收）、重试超限记缺测、墙钟预算/运动超时进入 `STOPPING` 并等待 `OwlScanOnStopAck` 确认（确认前拒绝重启）、`uint32_t` 回绕安全与 `STOP` 后丢弃迟到回执。

## 主机验证

```powershell
gcc -std=c11 -O2 -Wall -Wextra -Werror -Ifirmware/scan -Ifirmware/core tests/host/scan_state_machine_test.c firmware/scan/scan_state_machine.c -o "$env:TEMP\scan_state_machine_test.exe"
& "$env:TEMP\scan_state_machine_test.exe"
```
