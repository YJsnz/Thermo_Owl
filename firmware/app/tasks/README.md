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
| OWL_NEED_CALIBRATION | F2 长按期间始终空闲，但至少一次未标定。OLED 提示待标定，标定完成后须松开重按 |
| OWL_START_REQUEST | 从首次读到 F2 按下到触发，所有观测均为空闲且已标定，才允许发出启动请求 |
| OWL_STOP_REQUEST | 同一次 F2 长按期间只要观测到扫描中，即使本轮已结束或标定失效，仍优先发出一次停止请求 |
| OWL_INPUT_NONE | 不投递 |

按键时间从消抖确认起算，释放也要消抖。双键从第二个键稳定起算，短组合不产生单键操作。由线程框架提供状态快照与投递，当前不创建线程、不直接写屏或启动电机。主机测试用模拟电平覆盖长按阈值、计时回绕、超时和读失败。

### 启停交接与回归

长按锁定后，需连续三次读到两键全松开才接受新手势。F2 短按仍只切换图层，双键长按仍只回首页。轮询只能记录调用方提供的状态，无法识别两次采样之间的会话或标定版本切换。

消费方须先分流 STOP，通过独立事件通知控制线程，禁止排入普通显示队列。按会话和扫描代次核对目标，已结束的扫描按幂等停止处理，禁止用切换命令代替 STOP。执行 START 前复核会话、权限、标定版本、空闲状态、链路和限位。本接口只产生请求，尚未验证跨线程投递、板端时延或实际停机，不提供硬件急停。

复现 Dot 对 093c5aa 的反例时，先连续三次读取全松开，再按住 F2，前 60 次处于扫描中，后 23 次空闲。第 83 次应只产生 OWL_STOP_REQUEST。测试另对 83 个位置逐一注入一次扫描中、未标定或两者同时出现，共 249 个用例，并覆盖松开不足三次、标定恢复和停止后持续按住。

```sh
gcc -std=c11 -O2 -Wall -Wextra -Werror -Ifirmware/board -Ifirmware/app/tasks tests/host/input_task_test.c firmware/board/button_debounce.c firmware/app/tasks/input_task.c -o input_test
./input_test
```

[开发清单](../../../TODO.md)

## 将按键交给显示和控制任务

[OwlDispatchPoll](input_dispatch.h) 在 InputTask 内部调用 OwlInputPoll。采用此入口时，启动调用一次 OwlDispatchInit，每 10 ms 传入按键电平、读状态及一致的扫描快照，勿同时调用旧轮询入口。状态由按键任务独占，ports 和状态指针必须有效。王嘉萌的线程框架提供四个非阻塞回调，按值复制参数，返回 true 仅代表接收成功。

- stop 独立唤醒控制任务，先于任何常规投递。通道暂满或接收方无法确定目标且未接管请求时返回 false，保留原会话、代次和请求时间，每轮优先重试。等待期间禁止启动，显示请求暂存。新一轮扫描的停止手势可替代已结束代次的待发通知。
- 控制方已接管 STOP 时返回 true。若控制方根据权威状态确认目标会话或代次已失效，或该次扫描已结束，幂等弃置并返回 true，禁止作用于新扫描。不能仅因超时、快照缺失或一次读失败就弃置。异步接管后执行前仍须复核目标。
- OWL_DISPATCH_STOP_SENT 仅表示本次投递无需重试。控制方按会话、代次和原请求时间分别记录接收、过期弃置、停机完成或失败。软件确认不证明设备已经停机，也不替代硬件急停。
- start 仅在整个手势期间均获准且会话、代次、标定版本不变时尝试一次。拒绝后不重放，须松开重按。控制方仍须复核请求有效期、权限、标定、链路、空闲状态和限位，撤销停止前的排队请求。快照中的 start_allowed 由控制方提供，缺省应为 false。
- oled 接收页面、时间窗和待标定提示，tft 接收图层。两个出口各自保留最新请求，失败时下一轮再试，双键首页同时替换两个待发值。禁止把 STOP 接到显示队列。
- 这里验证的是任务内分流。未接 RTOS 事件、UART 或舵机，不能以主机测试推断硬件停机时延。

```sh
gcc -std=c11 -O2 -Wall -Wextra -Werror -Ifirmware/board -Ifirmware/app/tasks tests/host/input_dispatch_test.c firmware/board/button_debounce.c firmware/app/tasks/input_task.c firmware/app/tasks/input_dispatch.c -o input_dispatch_test
./input_dispatch_test
```
