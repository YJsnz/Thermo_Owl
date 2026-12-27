# Thermo_Owl

小熊派 Hi3861 环境监测与地面热场扫描课设。第一项可独立验收的功能是断开电脑后，SSD1309 仍持续绘制空气温度随时间变化的曲线。

当前仓库包含方案和目录骨架，尚无可编译固件、服务或页面。

- [总体设计](docs/Thermo_Owl_总体设计方案.md) 包含设备清单、接线、交互和验收顺序。
- [技术设计](docs/Thermo_Owl_技术设计说明书.md) 包含接口、算法、调度和实验约束。
- [项目结构](docs/项目结构设计.md) 说明代码归属、线程协作和测试安排。

开发从 firmware/board 与 firmware/app 开始。接入实际 BearPi 源码树后，在本文件补录源码提交、工具链版本、产品名、GN 目标、构建与下载命令，并链接首份串口记录。

[开发任务与验收清单](TODO.md) · [固件](firmware/README.md) · [服务端](server/README.md) · [工作台](web/README.md) · [测试](tests/README.md)
