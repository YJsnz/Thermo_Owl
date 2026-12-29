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
