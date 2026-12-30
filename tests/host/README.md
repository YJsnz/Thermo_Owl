# 主机测试

用可控时钟和固定输入测试纯 C 算法和数据契约。

覆盖计时回绕、缺测、预算耗尽、轨迹限位和迟到响应。

## 数据契约校验

在仓库根目录安装依赖并运行：

```powershell
python -m pip install -r tests/host/requirements.txt
python -B tests/host/contracts_v1_test.py
```

需要 Python 3.9 及以上；依赖版本见 [requirements.txt](requirements.txt)。

[开发清单](../../TODO.md)

## 联调前置条件

以下三组回放依赖 #31 信号交接、#32 按键分流和 #33 彩屏图层。三项合入后直接在集成版本运行。合入前如需复现，请在检出本 PR 的仓库根目录执行以下 PowerShell 命令。它们会单独建立一个临时工作区，仅在其中引入受测版本的源码。请在该工作区继续执行下方测试命令，勿将临时依赖提交到本分支。

```powershell
git fetch origin refs/pull/31/head refs/pull/32/head refs/pull/33/head
git worktree add --detach ../Thermo_Owl_replay_check HEAD
if ($LASTEXITCODE) { throw "无法创建独立测试目录" }
Set-Location ../Thermo_Owl_replay_check
git restore --worktree --source=1f06c7ebdb426af69662961a6bb1acc738fa6216 -- firmware/signal/air_handoff.c firmware/signal/air_handoff.h
git restore --worktree --source=4371cc4be6b8ef1e7c13bd5585880e05f6cba30c -- firmware/app/tasks/input_dispatch.c firmware/app/tasks/input_dispatch.h
git restore --worktree --source=6e4bc069e0f17191b2c77bb50e92d02f266ac2df -- esp32/tft_isotherm_demo
```

## 七天模拟采样

运行 `python3.12.exe tests/host/run_dual_screen.py --soak`，追加 `--ubsan` 可启用未定义行为陷阱。可选 `--capture oled.bin` 输出第二轮的 120 帧原始 SSD1309 页数据，每帧 1024 字节。请将临时数据保存在仓库外。

[采样回放](sampling_soak_test.c)按 3 秒一个槽，周期 120 槽，槽号从 0 计。温度在 23°C 附近做 ±0.04°C 的确定性波动，槽 24 升至 26°C，52 回落。70–72 连续断线，73 恢复，83 校验错，90 丢失，96 延迟 550 ms，100 重复，106 延迟 350 ms，112 过期。调度在 500 ms 结算，样本有效期 600 ms，故 550 ms 的记录虽新鲜仍跳过。序号和时钟各跨越一次 32 位回绕。

2026-12-30 主机常规及 UBSan 回放均通过。201600 槽内各有 1680 次上升、下降和恢复，11760 次缺测，5040 次迟到或重复被抑制。每槽从驱动数据包还原页显存并检查 UP、DOWN、GAP、OFF 或 OK 字形。模拟状态栏仅用于主机测试。加速执行的固定序列只能验证预期事件，不代表实机连续运行七天或真实误报率。

## 双屏联合回放（本地主机）

在三个功能都可用的联调目录根部执行以下命令。其他平台可用 Python 3 和 GCC 运行同一脚本。编译产物位于临时目录。

```powershell
python3.12.exe tests/host/run_dual_screen.py
python3.12.exe tests/host/run_dual_screen.py --ubsan
```

[固定输入与断言](dual_screen_test.c)按 10 ms 虚拟步长运行 20 秒，每 3 秒采样一次。第 3 个点发生温升，第 4 个点校验失败。向滤波器交接测量或缺测，在 OLED 历史中保留缺口。OLED 仅在温度页调用原有曲线和 SSD1309 驱动，其他页面只检查请求。TFT 每步绘制 8 行，完成一帧后与同一网格、同一图层的整帧逐字节比较。

模拟 F2 短按切图，随后阻塞 OLED 请求。扫描中按住 F2，前 60 次轮询处于扫描中，随后本轮结束。第 83 次触发的 STOP 仍指向原代次。控制出口首次拒收，下一轮确认旧代次已结束并弃置。保持按键不能重启，双键长按回首页。

随后两次短按切到差分层。仅风险层有值，差分层的分块输出应与无附加数组时的 NO DATA 整帧完全相同。15 秒槽未收到样本，15.5 秒时结算缺测，16 秒才到的 27°C 读数被跳过，OLED 历史保留缺口，18 秒正常恢复。

GCC C11 常规和 UBSan 陷阱模式实测均得到 50 帧、2000 块、95 次 OLED 曲线绘制、122 次 OLED 投递失败（同一请求重试）、2 次缺测、1 次迟到跳过、1 次变化和 0 次启动。控制回调确认不代表物理停机。单线程回放不测量真实时间、任务抢占、总线争用、双板通信或供电。

## 模拟双板通信与可视回放

在联调分支根目录执行下列 PowerShell 命令。需要 Python 3.12 和 GCC，无需安装第三方 Python 包。省略截图输出时直接运行最后一条命令即可做带 UBSan 的综合回归。

```powershell
New-Item -ItemType Directory -Force build/replay | Out-Null
python3.12.exe tests/host/run_dual_screen.py --capture build/replay/curve.bin --screens build/replay/screens.bin
python3.12.exe tests/host/replay_report.py
python3.12.exe tests/host/run_dual_screen.py --link --soak --ubsan
```

用浏览器打开 `build/replay/ThermoOwl_Replay.html`。上半部分读取 SSD1309 驱动输出，支持拖动时间轴。下半部分展示六组双屏状态，包括 F1 切页、F2 切图、未标定提示、双键回首页及进度。两组测试分别运行。状态条属于模拟夹具，TFT 仅在顶部 16 行指定范围叠加提示，其他像素与原渲染输出逐字节比较。

### 传输边界

[模拟字节流](sim_link.c)按[双板方案草案](../../docs/双板通信与执行方案.md)使用 COBS、零分隔、小端字段和 CRC16-CCITT-FALSE。校验输入 123456789 对应 0x29B1。以下约定仅供主机回放，未定义正式协议编号、握手、串口驱动或运动控制。

- 头部为 1 字节版本、1 字节类型、4 字节会话、4 字节序号、2 字节负载长度。负载开头为 4 字节网格版本、2 字节偏移、2 字节总长。末尾两字节 CRC 覆盖头部和整个负载。
- FIELD 类型 1。网格体 1404 字节，含列、行、温度单位、保留位各 1 字节，宽深各 2 字节，起止时标各 4 字节，完成量和总量各 2 字节，82 字节有效掩码与 651 个 16 位百分之一摄氏度读数。模拟接收范围为 −50 至 150°C。按顺序每片最多 96 字节数据，每次发一片，整帧 15 片。首片后 500 ms 超时，缺片不发布，较新的首片可替换未完成的旧帧。
- UI 类型 2。页面、图层、异常各 1 字节，必须匹配最新已接收的网格版本。仅帧边界接管，旧会话、重复序号、旧版本、损坏包、非法尺寸、无效进度或单位不覆盖已显示画面。完整网格等到匹配 UI 才显示。当前模拟不传输附加层数组，也不模拟真实握手、自动重发或失联停机。

### 主机测量记录

2026-12-30，Windows x64，MinGW GCC 15.2.0，C11 -O2 严格告警。常规和 UBSan 陷阱模式均通过。[测试入口](display_link_test.c)进行 6 组状态、各 10 帧，共 2400 个 8 行块。FIELD 合计 10584 字节，单片最大 120 字节。实际程序未接入 UART、SPI 或 I²C，以下单次主机结果受机器负载影响。

| 项目 | 结果 | 测量口径 |
|---|---:|---|
| OLED 状态页 | 1.22 µs | 60 次平均，含记录总线与重复页跳过 |
| TFT 每帧 | 1.20 ms | 每帧 40 块 CPU 绘制时间之和的平均值 |
| 最大分块耗时 | 164.20 µs | 常规模式单次运行，不含存档和对照渲染 |
| 短按、长按 | 20 ms、820 ms | 分别从原始松开、按下算起，10 ms 虚拟轮询至请求回调 |
| 接收端、显示网格、单块 | 5384、3808、7680 B | 主机 sizeof，接收端已含待显示网格 |
| 输入状态、OLED 驱动 | 128、1048 B | 主机 sizeof，不含任务栈、记录桩及测试参考缓冲 |

上述时间不含实体按键至屏幕的端到端时延，尺寸也不能直接作为板端内存余量。分块传输未使用整屏发送缓冲。异常样例包含拆包、粘包、超长帧、错会话、丢片、重复、乱序、超时和过期网格。常规回放的模拟串口按 115200 8N1 推进虚拟时钟。
