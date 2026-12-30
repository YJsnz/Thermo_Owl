# 主机测试

用可控时钟和固定输入测试纯 C 算法和数据契约。

覆盖计时回绕、缺测、预算耗尽、轨迹限位和迟到响应。

## V2.9 局部试印预检

在项目根目录运行 `python3.12.exe tools/check_fit.py`。使用 `--export fit.zip` 可导出七件原比例 STL 和空白测量表。脚本拒绝覆盖同名文件，逐件回读核对字节。仅检查二进制 STL 长度、有限坐标、每条无向边的三角形计数和原方向外接尺寸，不判断自交、支撑、切片留边或真实装配公差。

根据[拓竹 A1 mini 快速入门手册](https://cdn1.bambulab.com/documentation/quick-start-f507128172bdf/Quick%20start%20guide%20-%20A1%20mini-EN.pdf)采用 180 × 180 × 180 mm 名义范围。原方向底盘和上壳的长度均为 204 mm，请勿整体缩放，否则安装孔和窗口也会变化。以下尺寸取自仓库 V2.9 图纸包，单位 mm，均为样件外接尺寸。

| 顺序 | 样件 | X × Y × Z | 试装记录 |
|---|---|---|---|
| 1 | T3 OLED | 78 × 51 × 1.6 | 对准窗口，检查玻璃边缘、插头和线束 |
| 2 | T4 TFT | 104 × 65 × 1.6 | 对准显示区，检查玻璃是否受压、排针有无干涉 |
| 3 | T5 小熊派 | 93 × 70 × 17 | 核对 F1、F2、RESET、指示灯、USB-C 和焊点 |
| 4 | 09 压片各一件 | 10.6 × 6.4 × 2.7 | 配合 T5，长端朝内，避开元件和焊点 |

每件按 100% 比例单独确认切片范围。断电试装，在 measurements.csv 记录实测尺寸和干涉位置。OLED 和 TFT 玻璃对上壳的设计间隙分别为 0.40 和 0.45 mm，来自图纸包 CAD/fit.json，不能由量规外接尺寸推断实物间隙。发生干涉时先查尺寸，勿强行锁紧。

## 数据契约校验

在仓库根目录安装依赖并运行：

```powershell
python -m pip install -r tests/host/requirements.txt
python -B tests/host/contracts_v1_test.py
```

需要 Python 3.9 及以上；依赖版本见 [requirements.txt](requirements.txt)。

[开发清单](../../TODO.md)
