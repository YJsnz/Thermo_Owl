<p align="center">
  <img src="docs/photo/%E6%B5%B7%E6%8A%A5.png" width="900" alt="Thermo_Owl 项目展示海报">
</p>

<img src="docs/assets/branding/project-logo.png" width="480" alt="Thermo_Owl 项目总标识">

# Thermo_Owl

小熊派 Hi3861 环境监测与地面热场扫描课设。第一项可独立验收的功能是断开电脑后，SSD1309 仍持续绘制空气温度随时间变化的曲线。

已实现 BearPi-HM Nano 串口心跳自检，并在替换开发板上验证。其余板级功能、服务和页面仍在开发。

- [总体设计](docs/设计方案.md) 包含设备清单、接线、交互和验收顺序。
- [技术设计](docs/技术说明.md) 包含接口、算法、调度和实验约束。
- [项目结构](docs/项目结构设计.md) 说明代码归属、线程协作和测试安排。

## 板级自检构建与下载

使用 [BearPi SDK](https://gitee.com/bearpi/bearpi-hm_nano) 提交 `275854412f9d3f1b8fae62aeef25b81095b449ac`，产品名为 `BearPi-HM_Nano`。首次构建使用 Ubuntu 24.04、Python 3.12.3、RISC-V GCC 7.3.0、GN 1000、Ninja 1.13.2 和 SCons 4.5.2。

将 `firmware/app/bringup/BUILD.gn` 和 `bringup.c` 复制到 SDK 的 `applications/BearPi/BearPi-HM_Nano/sample/thermo_bringup/`。将 `firmware/board/` 下的 `buttons.c`、`buttons.h`、`button_debounce.c`、`button_debounce.h` 复制到该目录的 `board/` 子目录。在其上级 `sample/BUILD.gn` 的 features 中仅启用 `thermo_bringup:thermo_bringup`，移出旧 out 后在 SDK 根目录执行

```sh
python build.py BearPi-HM_Nano
```

构建成功后使用 `out/BearPi-HM_Nano/Hi3861_wifiiot_app_allinone.bin` 完整镜像。Windows 连接板载 USB 串口，使用 HiBurn 选择镜像和对应 COM 口开始下载，按 RESET 进入下载窗口。下载会覆盖原程序。完成后以 115200 8N1 监听。实际传输遇到的握手问题见[自检说明](firmware/app/bringup/README.md)，实测范围见[串口记录](traces/board-bringup/README.md)。

[开发任务与验收清单](TODO.md) · [固件](firmware/README.md) · [服务端](server/README.md) · [工作台](web/README.md) · [测试](tests/README.md)

[品牌标识使用规范](docs/design_system/品牌标识使用规范.md)提供总标识与产品标识素材及使用说明。
