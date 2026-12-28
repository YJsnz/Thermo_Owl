# 应用线程

存放九个任务的入口、消息收发与唤醒逻辑，资源归属见项目结构设计。

调度线程只派发许可。传感器、双屏和网络各自在线程内执行 I/O。

## InputTask 与显示请求

任务启动调用 OwlButtonsInit 和 OwlInputInit，各自只初始化一次。每 10 ms 读取一次两键，在任务内处理，复用 board 的三次采样消抖。启动、读失败、采样间隔超过 30 ms 或长按触发后，须先读到连续三次全松开。下例放在任务循环中，now_ms 由单调时钟提供。

```c
unsigned int mask = 0;
bool ok = OwlButtonsRead(&mask) == 0;
OwlInputEvent e = OwlInputPoll(&input, now_ms, ok, mask, calibrated, scan_active);
```

| 事件 | 接收方与处理 |
|---|---|
| OWL_OLED_REQUEST | 清宇的 OLEDTask 按值复制 e.oled。F1 短按轮换温度、湿度、照度，长按轮换 300、1800、7200、86400 秒 |
| OWL_TFT_REQUEST | F2 短按只变更 e.layer，依次为热场、等温、差分、可信度、风险。不改变温标 |
| OWL_HOME | 两键同时稳定按住 800 ms 后同时发送 e.oled 和 e.layer，不改标定或运动 |
| OWL_NEED_CALIBRATION | OLED 提示待标定 |
| OWL_START_REQUEST | 已标定且空闲时 F2 长按。云台任务仍需复核标定、权限、限位、链路及忙闲 |
| OWL_STOP_REQUEST | 扫描中 F2 长按，含标定已失效时。交给独立停止通知，不能排在显示队列之后 |
| OWL_INPUT_NONE | 不投递 |

按键时间从消抖确认起算，释放也要消抖。双键从第二个键稳定起算，短组合不产生单键操作。由线程框架提供状态快照与投递，当前不创建线程、不直接写屏或启动电机。主机测试用模拟电平覆盖长按阈值、计时回绕、超时和读失败。

```sh
gcc -std=c11 -Wall -Wextra -Werror -Ifirmware/board -Ifirmware/app/tasks tests/host/input_task_test.c firmware/board/button_debounce.c firmware/app/tasks/input_task.c -o input_test
./input_test
```

[开发清单](../../../TODO.md)
