# 小熊派、双键与四针 OLED 联调

联调分支为 `feat/bearpi-panel-integration`。仅使用 BearPi-HM Nano、板载 F1/F2 和 SSD1309 128×64 四针 I²C OLED。无 ESP32、舵机及传感器时可运行。默认数值均为模拟，屏幕显示 SIM。未启用 SPI、UART 控制协议或运动输出。

## 先接 OLED

按[原实测记录](../../../traces/oled-simulation/README.md)核对模块背面型号和丝印。断电后按名称连接，勿按排针顺序猜测。仅适用已确认支持 3.3 V 的模块。

| OLED | 小熊派 |
|---|---|
| VCC | VCC3.3 / 3V3 |
| GND | GND |
| SDA | IO00 / IIC_SDA |
| SCL | IO01 / IIC_SCL |

默认地址为 0x3C，使用板载 F1（IO11）和 F2（IO12）。SPI 彩屏暂不接入。彩屏的 D18 等标记属于 ESP32 方案。

## 电脑端检查

在这个工作目录根部执行。Windows 使用 Python 3.12 和 MinGW GCC。

```powershell
python3.12.exe tests/host/run_panel.py
python3.12.exe tests/host/panel_sdk_test.py
```

第一条在本地生成八帧预览，见[回放说明](../../../traces/panel-demo/README.md)，第二条检查安装到 SDK 的源码、模拟头文件下的 C 语法、构建失败和配置恢复。两者均不生成设备镜像。

## 在 Linux BearPi SDK 中构建

使用[仓库指定版本](../../../README.md)的独立 SDK 副本（提交 275854412f9d3f1b8fae62aeef25b81095b449ac），将配套 GN、Ninja、SCons 和 RISC-V 工具链放入 PATH。在本工作目录根部运行，参数指向含 build.py 的 SDK 根目录。

```sh
python3 firmware/app/panel_demo/build_sdk.py /path/to/bearpi
```

脚本临时启用 thermo_panel_demo，构建 BearPi-HM_Nano 并恢复 sample/BUILD.gn。已有同名目录时退出。使用独立副本，勿与其他 SDK 构建并行。若没有新镜像，脚本会报错。真实 SDK 链接、数学库、消息队列支持和线程栈余量仍需实测。

成功后镜像位于 SDK 的 `out/BearPi-HM_Nano/Hi3861_wifiiot_app_allinone.bin`。烧录会覆盖当前固件，事先保留恢复镜像。按[下载自检说明](../bringup/README.md)选择当前串口，勿套用旧日志的端口号。下载完成后复位，以 115200 8N1 查看启动输出 `[panel] BearPi SIM, F1/F2, no motion`。

## 上板验收顺序

1. 上电松开双键，观察 SIM、TEMP 和 5M。没有变化时先检查启动行、OLED 型号、地址和 SDA/SCL。
2. F1 短按依次显示 RH、LIGHT、TEMP。长按至少 800 ms，轮换 30M、2H、24H、5M。长窗左侧留空表示尚无更早样本。
3. F2 短按，屏幕底部短暂显示 TFT REQ，右下角依次为 LINES、DIFF、CONF、RISK、HEAT。这里只显示请求，未发送到实体彩屏。F2 长按显示 NEED CAL，无运动。
4. 双键同时按住至少 800 ms，返回 TEMP、5M、HEAT。长按结束要先松开两键。
5. 保持温度页约 90 秒，不按键。对照串口中 seq、raw、flags 和 change。下面的秒数以第一点为零，实际时间受任务调度影响。

| seq | 约秒数 | OLED 预期 | change |
|---|---:|---|---:|
| 10 | 30 | CUSUM UP | 1 |
| 18 | 54 | TEMP INVALID，读数留空 | 0 |
| 21 | 63 | TEMP STALE，读数留空 | 0 |
| 26 | 78 | CUSUM DOWN | -1 |

显示任务独占 OLED 和检测器。按键任务每 10 ms 轮询一次，通过容量为 8 的消息队列提交请求。模拟曲线按 3 秒采样，每个时间窗用 100 列记录范围，启动时预填 99 个模拟历史点。检测器和卡尔曼滤波器只接收启动后的样本。原始值保留在 air.sample 中，曲线显示滤波估计。过期、重复与跨启动数据不更新滤波器。到期仍无数据时，每个时段只记一次缺测。

按键由 OwlDispatchPoll 分别投递 OLED 和 TFT 请求。队列已满时保留每个通道的最新请求并重试。演示不注册启停回调。显示任务每 20 ms 检查一次，只有新样本、显示请求、提示到期或重新初始化才渲染。I²C 刷新失败后等 3 秒重试。20 ms 是检查间隔，未测板端响应时间。

分桶按采样次数计数，适用于本演示，真实长期历史仍由 history 模块负责。

## DHT11 适配边界

主机运行 python3.12.exe tests/host/run_panel.py --dht11 --ubsan。直接编译 main 已合入的 DHT11 驱动，模拟引脚脉冲。有效波形下 0°C 和 0%RH 均可保留。过短脉冲、超时、校验失败和 IO 错误记为缺测。

构建默认 SIM 时不需要传感器。传感器模式需板级负责人提供独立的 HAL 源文件，实现 panel_dht11.h 中的 OwlPanelDht11Platform，填写非零启动号、引脚读写、延时和微秒时钟。须先确认引脚复用，保留现有 I²C 和按键 GPIO 配置。再运行以下命令。

~~~sh
python3 firmware/app/panel_demo/build_sdk.py /path/to/bearpi --dht11-hal /path/to/panel_hal.c
~~~

传感器模式从空图表开始，每 3 秒在采样时点读取一次。若上一轮被延迟导致当前到期仍受限频，驱动不产生事件，由面板单独结算一次缺测。驱动返回的超时、校验或 IO 故障已结算，不重复补缺。未接入光照时显示空值。初始化失败会终止演示，不会悄悄改用模拟值。两种构建路径已在替代头文件下通过语法检查，尚无真实 Hi3861 HAL、SDK 编译或实板时序证据。

## BH1750 光照与温湿度并行回放

在仓库根目录运行以下命令。电脑测试使用驱动原码和模拟总线，不访问串口。

~~~powershell
python3.12.exe tests/host/run_panel.py --light --dht11 --ubsan
python3.12.exe tests/host/panel_sdk_test.py
~~~

光照每 1 秒启动一次单次高分辨率测量，180 ms 转换期间释放总线。显示任务每次轮询只发起命令或读取一次。光照、温湿度分别推进时间窗，同一任务串行访问 OLED 和光照总线。LIGHT 页显示 0 至 1000 lx 曲线，超过图轴范围的有效读数仍在标题栏显示原值。传感器模式下的温湿度缺测不会清空光照，光照错误不会向温度滤波器补零。

光照默认接受 0 lx。只有显式打开驱动遮挡策略才显示 OCCLUDED。饱和、过期、总线错误依次显示 SATURATED、LUX STALE、LUX IO。光照变化使用独立 CUSUM，预热 8 点，噪声下限 5 lx，冷却和长间断阈值均为 3 秒。参数仅用于模拟验证，尚未用实测照度标定。

在已有 DHT11 HAL 的传感器构建上可附加以下参数，默认构建仍为纯模拟。板级适配需实现 panel_light.h 中的 OwlPanelLightPlatform，提供共用 I²C 控制器的读写回调和七位地址，不能重复初始化 GPIO。初始化失败时温湿度仍工作。仅验证了模拟 SDK 源码清单和语法。

~~~sh
python3 firmware/app/panel_demo/build_sdk.py /path/to/bearpi --dht11-hal /path/to/panel_hal.c --bh1750-hal /path/to/light_hal.c
~~~
