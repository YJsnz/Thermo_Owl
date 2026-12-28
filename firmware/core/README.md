# firmware/core

定义 Sample、Point、Frame、质量位和单位。只依赖标准 C，不引入 SDK。

已实现 [OwlSample](sample.h) 和[质量位](quality.h)。SensorTask 原样填写 boot_id、seq、启动内单调毫秒、通道、原始值、单位和驱动错误。温度使用 0.01°C，湿度使用整数 %RH，照度使用整数 lx。空气温度和表面温度分开。Point、Frame 待对应模块定义。

AlgorithmTask 按通道配置 OwlSamplePolicy，调用 [OwlValidate](../signal/validate.h) 获取标记副本。上下限与最大年龄均含端点。过期置 STALE，跨启动同时置 INVALID，半周期外或未来时间拒收。驱动超时、校验失败、通信失败、遮挡和饱和分别保留原因。不要把缺测改成 0。

清宇的滤波入口只对校验后且 OwlSampleUsable(&s) 的新测量更新。SUSPECT 保留给滤波模块调整权重。队列积压时以消费时刻复核新鲜度。板端时钟差值须小于 2³¹ ms。

```sh
gcc -std=c11 -Wall -Wextra -Werror -Ifirmware/core -Ifirmware/signal tests/host/sample_test.c firmware/signal/validate.c -o sample_test
./sample_test
```
