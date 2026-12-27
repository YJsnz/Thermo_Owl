# BearPi-HM Nano 串口自检

仅在独立的 SDK 测试副本中使用。将本目录的 BUILD.gn 和 bringup.c 复制到 applications/BearPi/BearPi-HM_Nano/sample/thermo_bringup。将 `firmware/board/` 中的 `buttons.c`、`buttons.h`、`button_debounce.c` 和 `button_debounce.h` 复制到该目录的 `board/` 子目录。在 sample/BUILD.gn 的 app 组件中仅保留以下功能，避免与默认示例同时运行。

```gn
features = [ "thermo_bringup:thermo_bringup" ]
```

在配置好配套工具链的 SDK 根目录运行 `python build.py BearPi-HM_Nano`。检查构建结果及镜像时间，避免误用旧产物。烧录会覆盖原固件，先确认备份需求。

以 115200 8N1 监听调试串口。按 RESET 后应出现带 bringup-v1 的启动行和从 0 递增的心跳，每秒约一行。连续观察 10 秒，再次复位确认计数归零。只出现旧程序的 errno 或线程报错均不算通过。

此程序仅验证应用启动、串口和系统计时，不操作外接设备。首次测试只连接 USB。按键与板级安全初始化仍需单独验证。

## F1/F2 输入自检

当前自检同时运行按键轮询线程。GPIO 11 和 12 分别对应 F1、F2，使用上拉输入。连续三次相同采样确认状态，采样间隔约 10 ms，实际间隔受系统节拍影响。

主机消抖测试可在仓库根目录执行

```sh
gcc -std=c11 -Wall -Wextra -Werror -Ifirmware/board firmware/board/button_debounce.c tests/host/button_debounce_test.c -o button_test
./button_test
```

Windows 可将输出路径改为临时目录并运行对应的 exe。上板结果见[按键实测](../../../traces/board-buttons/README.md)。本次仅验证按下和松开事件，长短按及显示模式切换由输入任务后续实现。

## 首次编译记录

- 板型为 BearPi-HM Nano Rev.A02。使用 [BearPi SDK](https://gitee.com/bearpi/bearpi-hm_nano) 的提交 `275854412f9d3f1b8fae62aeef25b81095b449ac`，构建目标为 `thermo_bringup`。原有 sample 配置启用 Z2 Flash 示例，必须替换。
- WSL2 Ubuntu 24.04，Python 3.12.3，RISC-V GCC 7.3.0，GN 1000，Ninja 1.13.2，SCons 4.5.2。将上游自带的 out 移出测试目录后执行上述构建命令。
- 构建日志出现 xdevice 用户目录 .pth 支持检查失败，后续依赖处理和固件构建均完成。已确认链接产物及烧录分区包含本项目启动标识。
- 输出 `out/BearPi-HM_Nano/Hi3861_wifiiot_app_allinone.bin`，首次构建 778824 字节，SHA-256 为 `14fe7200e43174356a431a81a4a33402c09fbadeb692c526c99b03e49111d46f`。重新构建时记录各自产物的哈希。

## 上板前的串口基线

CH340 在本机枚举为 COM10。首次写入前已反复收到 `errno=0x3612` 和 `errno=0x3611`。按 SDK 的 `vendor/hisi/hi3861/hi3861/boot/loaderboot/include/hi_boot_rom.h`，两者分别表示主 Flash 引导程序完整性校验失败、备用引导程序尾部魔数或长度校验失败。仅凭这些输出不能判断 Flash 器件是否损坏，也不能证明应用启动成功。

## 替换开发板后的烧录验证

- 使用另一块 BearPi-HM Nano，通过 COM10、115200 波特率烧录上述完整镜像。烧录前核对 SHA-256 与构建记录一致。
- 修正传输流程后，设备确认 ROM 握手，接收签名加载器，再确认 Flash 下载命令。YMODEM 数据传输完成后收到完成确认并发送复位命令。
- 重启后串口连续输出 `[Thermo_Owl] heartbeat=2` 至 `[Thermo_Owl] heartbeat=15`，验证应用运行和系统延时。后续复位采集到启动标识及心跳 1 至 12，见[实测日志](../../../traces/board-bringup/README.md)。采集未捕获心跳 0。
- 本次仅完成串口心跳自检。GPIO、按键、外设和长时间稳定性仍待验证。
