"""Exercise GN staging with a disposable SDK. This is not a board build."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

script = Path(__file__).resolve().parents[2] / "firmware/app/panel_demo/build_sdk.py"
with tempfile.TemporaryDirectory() as tmp:
    sdk = Path(tmp)
    sample = sdk / "applications/BearPi/BearPi-HM_Nano/sample"
    sample.mkdir(parents=True)
    before = b'features = [ "original:original" ]\r\n'
    cfg = sample / "BUILD.gn"
    cfg.write_bytes(before)
    (sdk / "build.py").write_text(r'''
from pathlib import Path
import os, re, subprocess, sys
assert sys.argv[1] == "BearPi-HM_Nano"
s = Path("applications/BearPi/BearPi-HM_Nano/sample")
assert "thermo_panel_demo:thermo_panel_demo" in (s / "BUILD.gn").read_text()
d = s / "thermo_panel_demo"
gn = (d / "BUILD.gn").read_text()
files = re.findall(r'"([a-z0-9_/]+\.c)"', gn)
light = os.environ["CASE"] == "light"
sensor = light or os.environ["CASE"] == "sensor"
assert ("OWL_PANEL_LIGHT" in gn) == light
assert ("OWL_PANEL_DHT11" in gn) == sensor
assert len(files) == (18 if light else 15 if sensor else 12) and all((d / f).exists() for f in files)
inc = ["-I" + str(d / p) for p in re.findall(r'"([a-z_/]+)"', gn) if not p.startswith("/")]
if os.environ["CASE"] == "fail":
    sys.exit(3)
if os.environ["CASE"] == "no_image":
    sys.exit(0)
subprocess.run([os.getenv("CC", "gcc"), "-std=c11", "-Wall", "-Wextra", "-Werror",
                "-fsyntax-only", "-I.", *(["-DOWL_PANEL_DHT11"] if sensor else []),
                *(["-DOWL_PANEL_LIGHT"] if light else []), *inc, *(d / f for f in files)], check=True)
image = Path("out/BearPi-HM_Nano/Hi3861_wifiiot_app_allinone.bin")
image.parent.mkdir(parents=True, exist_ok=True)
image.write_bytes(b"not firmware")
''', encoding="utf-8")
    headers = {
        "ohos_init.h": "#define APP_FEATURE_INIT(fn) void run_test(void) { fn(); }",
        "cmsis_os2.h": """
#include <stdint.h>
typedef void *osMessageQueueId_t;
typedef struct { const char *name; uint32_t stack_size; int priority; } osThreadAttr_t;
enum { osOK = 0, osPriorityNormal, osPriorityAboveNormal };
uint32_t osKernelGetTickCount(void), osKernelGetTickFreq(void);
int osDelay(uint32_t);
void *osThreadNew(void (*)(void *), void *, const osThreadAttr_t *);
osMessageQueueId_t osMessageQueueNew(uint32_t, uint32_t, const void *);
int osMessageQueuePut(osMessageQueueId_t, const void *, uint8_t, uint32_t);
int osMessageQueueGet(osMessageQueueId_t, void *, uint8_t *, uint32_t);
""",
        "wifiiot_gpio.h": """
typedef int WifiIotGpioValue;
enum { WIFI_IOT_GPIO_IDX_11, WIFI_IOT_GPIO_IDX_12, WIFI_IOT_GPIO_DIR_IN,
       WIFI_IOT_GPIO_VALUE0 };
int GpioInit(void), GpioSetDir(int, int), GpioGetInputVal(int, WifiIotGpioValue *);
""",
        "wifiiot_gpio_ex.h": """
enum { WIFI_IOT_IO_NAME_GPIO_0, WIFI_IOT_IO_FUNC_GPIO_0_I2C1_SDA,
       WIFI_IOT_IO_NAME_GPIO_1, WIFI_IOT_IO_FUNC_GPIO_1_I2C1_SCL,
       WIFI_IOT_IO_NAME_GPIO_11, WIFI_IOT_IO_FUNC_GPIO_11_GPIO,
       WIFI_IOT_IO_NAME_GPIO_12, WIFI_IOT_IO_FUNC_GPIO_12_GPIO, WIFI_IOT_IO_PULL_UP };
int IoSetFunc(int, int), IoSetPull(int, int);
""",
        "wifiiot_i2c.h": """
typedef struct { unsigned char *sendBuf; unsigned int sendLen; } WifiIotI2cData;
enum { WIFI_IOT_I2C_IDX_1 };
int I2cInit(int, int), I2cWrite(int, int, WifiIotI2cData *);
"""
    }
    for name, contents in headers.items():
        (sdk / name).write_text(contents, encoding="utf-8")
    hal = sdk / "hal.c"
    hal.write_text('#include "panel_dht11.h"\n'
                   'bool OwlPanelDht11Platform(OwlDht11Hal *h, uint32_t *b) '
                   '{ (void)h; (void)b; return false; }\n')
    light_hal = sdk / "light_hal.c"
    light_hal.write_text('#include "panel_light.h"\n'
                         'bool OwlPanelLightPlatform(OwlBh1750Hal *h, uint8_t *a) '
                         '{ (void)h; (void)a; return false; }\n')
    for case in ("success", "sensor", "light", "light_only", "fail", "no_image", "occupied"):
        demo = sample / "thermo_panel_demo"
        if case == "occupied":
            demo.mkdir()
            (demo / "keep").write_text("keep")
        args = [sys.executable, script, sdk]
        if case in ("sensor", "light"):
            args.extend(["--dht11-hal", hal])
        if case in ("light", "light_only"):
            args.extend(["--bh1750-hal", light_hal])
        proc = subprocess.run(args, env=dict(os.environ, CASE=case),
                              capture_output=True, text=True)
        assert (proc.returncode == 0) == (case in ("success", "sensor", "light")), proc.stderr
        assert cfg.read_bytes() == before
        if case == "occupied":
            assert (demo / "keep").read_text() == "keep"
        else:
            assert not demo.exists()
        assert not list(sample.glob("owl_stage_*"))
        print("mock SDK:", case, "OK")
