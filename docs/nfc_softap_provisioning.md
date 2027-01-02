# NTAG213 碰一碰 + SoftAP 配网与局域网 MQTT 联调指南

普通 **NTAG213** 是纯无源射频贴纸（144 字节用户存储，无 I²C 引脚），因此采用 **方案 A（NFC 碰一碰引导 → 小熊派 SoftAP 配网页 → 连接局域网 MQTT）**。

> **当前默认行为说明**：本软件模块默认**关闭** SoftAP 配网门户（`firmware/app/sched_bringup/BUILD.gn` 未定义 `THERMO_OWL_ENABLE_SOFTAP_PORTAL`），且**不提供任何公开默认口令或 MAC 派生口令**。Flash 无有效配置的新板启动后，网络线程会直接退出，不会自动开启热点。受控实验室进行实板配网时，须在本地构建期显式定义 `THERMO_OWL_ENABLE_SOFTAP_PORTAL` 与私有 WPA2-PSK 口令 `THERMO_OWL_AP_PSK="<至少8位私有口令>"`（严禁提交到 Git）。

## 1. 给 NTAG213 贴纸写入数据

使用手机 **NFC Tools** App 向 NTAG213 写入 **URI 记录**（推荐）或 **Wi-Fi 记录**：

- 方式 1（最简单，19 字节）：添加 **URL/URI** 记录 → `http://192.168.4.1`
- 方式 2（双记录，一步到位）：
  1. 添加 **Wi-Fi 网络** 记录：`SSID = ThermoOwl_Setup`，认证方式 = `WPA2-PSK`（使用本地构建时私下指定的 `THERMO_OWL_AP_PSK`）
  2. 添加 **URL/URI** 记录：`http://192.168.4.1`

## 2. 本机安装并启动 Mosquitto（MQTT Broker）

```powershell
# 安装 Mosquitto
winget install EclipseFoundation.Mosquitto

# 复制模板并创建用户密码文件（请勿提交到 Git）
New-Item -ItemType Directory -Force .\config\mqtt\data | Out-Null
Copy-Item config\mqtt\mosquitto.conf.example config\mqtt\mosquitto.conf
Copy-Item config\mqtt\acl.conf.example config\mqtt\acl.conf

& "C:\Program Files\mosquitto\mosquitto_passwd.exe" -c config\mqtt\mosquitto.passwd thermo-owl-server
& "C:\Program Files\mosquitto\mosquitto_passwd.exe" config\mqtt\mosquitto.passwd bearpi-01

# 启动 Broker（监听 0.0.0.0:1883）
& "C:\Program Files\mosquitto\mosquitto.exe" -c config\mqtt\mosquitto.conf -v
```

> 若 Windows 防火墙弹窗，请勾选「专用网络」允许小熊派访问本机 1883 端口。

## 3. 配置并启动 FastAPI 后端

```powershell
Copy-Item server\.env.example server\.env.local
# 编辑 server\.env.local 填入刚才设置的 THERMO_MQTT_USERNAME / THERMO_MQTT_PASSWORD
powershell -ExecutionPolicy Bypass -File scripts\start_lan_iot.ps1
```

## 4. 手机碰一碰给小熊派配网（需显式启用受控实验构建）

> 默认构建**不会**自动开启 `ThermoOwl_Setup`。仅在受控实验室本地构建同时定义了 `THERMO_OWL_ENABLE_SOFTAP_PORTAL` 和私有 `THERMO_OWL_AP_PSK`（≥8 位）时，才按下列步骤配网；真实配网与实板回归需在受控硬件环境下另行验收。

1. 以受控实验参数编译烧录后，Flash 无有效配置的小熊派才会开启带 WPA2-PSK 保护的热点 **`ThermoOwl_Setup`**。
2. 手机碰一下 NTAG213 贴纸（或手动连上 `ThermoOwl_Setup` 并输入本地构建口令，再打开 `http://192.168.4.1`）。
3. 填入你的 **2.4GHz Wi-Fi 名称/密码**、电脑局域网 IP（例如 `10.223.136.177`）、端口 `1883`、设备 ID `bearpi-01` 及 MQTT 账号密码，点击「保存并连接局域网」。
4. 小熊派保存配置到 Flash，自动切换 STA 连接局域网并向 `ts/v1/bearpi-01/env` 与 `ts/v1/bearpi-01/os` 上报 QoS 1 遥测。
5. 打开 `http://127.0.0.1:8000/environment` 与 `/diagnostics`，收到真实 MQTT 数据后页面自动从 `SIM` 切换为 **`LIVE`**。

## 5. 无板快速自测（可选，使用独立模拟设备名）

```powershell
py scripts\sim_bearpi_mqtt.py --host 127.0.0.1 --port 1883 --device bearpi-sim-01 --username bearpi-sim-01 --password <你的模拟账号密码>
```
