# firmware/motion

负责小熊派端的坐标变换、可达性检查与扫描目标规划。目标经 UART 下发，ESP32 根据本地标定和限位执行轨迹并输出 PWM。
