# BearPi-HM Nano 串口自检

仅在独立的 SDK 测试副本中使用。将本目录复制到 applications/BearPi/BearPi-HM_Nano/sample/thermo_bringup，在 sample/BUILD.gn 的 app 组件中仅保留以下功能，避免与默认示例同时运行。

```gn
features = [ "thermo_bringup:thermo_bringup" ]
```

在配置好配套工具链的 SDK 根目录运行 `python build.py BearPi-HM_Nano`。检查构建结果及镜像时间，避免误用旧产物。烧录会覆盖原固件，先确认备份需求。

以 115200 8N1 监听调试串口。按 RESET 后应出现带 bringup-v1 的启动行和从 0 递增的心跳，每秒约一行。连续观察 10 秒，再次复位确认计数归零。只出现旧程序的 errno 或线程报错均不算通过。

此程序仅验证应用启动、串口和系统计时，不操作外接设备。首次测试只连接 USB。按键与板级安全初始化仍需单独验证。
