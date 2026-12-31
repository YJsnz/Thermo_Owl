# firmware/motion

负责小熊派端的坐标变换、可达性检查与扫描目标规划。目标经 UART 下发，ESP32 根据本地标定和限位执行轨迹并输出 PWM。

## 已实现模块
- `gimbal_geometry.{h,c}`：标定有效性校验（`cal_id`、`clearance_verified`、有限数值、±360° 角度范围与奇异矩阵检查）、解析法与单应性两种模型的地面坐标 ↔ 关节角正逆解（64 位防溢出）、照片像素投影 `OwlMotionPhotoToGround`（校验有限性与非奇异行列式）、软限位/轴对齐 ROI 可达性拒绝（绝不钳位伪装可达）及三次同步轨迹耗时下限估算（防 `uint32_t` 溢出）。
- 接口边界：`reachable == 1` 仅表示纯数学与轴对齐 ROI/软限位通过，不等同于整机机械清障安全；仍需保留 ESP32 本地标定、限位保护与实物清障验收。

## 主机验证

```powershell
gcc -std=c11 -O2 -Wall -Wextra -Werror -Ifirmware/motion tests/host/gimbal_geometry_test.c firmware/motion/gimbal_geometry.c -lm -o "$env:TEMP\gimbal_geometry_test.exe"
& "$env:TEMP\gimbal_geometry_test.exe"
```
