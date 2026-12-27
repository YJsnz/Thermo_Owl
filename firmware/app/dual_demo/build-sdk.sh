#!/usr/bin/env bash
set -euo pipefail

root="$(cd "$(dirname "$0")/../.." && pwd)"
sdk="$(cd -- "${1:?usage: build-sdk.sh /path/to/bearpi}" && pwd -P)"
sample="$sdk/applications/BearPi/BearPi-HM_Nano/sample"
demo="$sample/thermo_dual_demo"
backup="$(mktemp)"
config="$sdk/vendor/hisi/hi3861/hi3861/build/config/usr_config.mk"
config_backup="$(mktemp)"
io_init="$sdk/vendor/hisi/hi3861/hi3861/app/wifiiot_app/init/app_io_init.c"
io_backup="$(mktemp)"
cp "$sample/BUILD.gn" "$backup"
cp "$config" "$config_backup"
cp "$io_init" "$io_backup"
restore_sample() {
    cp "$backup" "$sample/BUILD.gn"
    cp "$config_backup" "$config"
    cp "$io_backup" "$io_init"
    rm -f "$backup" "$config_backup" "$io_backup"
}
trap restore_sample EXIT
mkdir -p "$demo"/{app/oled_demo,app/dual_demo,board,drivers,field,history,render}
cp "$root/dual-demo.gn" "$demo/BUILD.gn"
cp "$root/app/oled_demo/oled_demo.c" "$demo/app/oled_demo/"
cp "$root/app/dual_demo/dual_demo.c" "$demo/app/dual_demo/"
cp "$root/board/"{oled_i2c,tft_spi}.[ch] "$demo/board/"
cp "$root/board/gpio_ready.h" "$demo/board/"
cp "$root/drivers/"{ssd1309,st7796s}.[ch] "$demo/drivers/"
cp "$root/field/"simulated_field.[ch] "$demo/field/"
cp "$root/history/"temperature_history.[ch] "$demo/history/"
cp "$root/render/"{oled_curve,tft_isotherms}.[ch] "$demo/render/"
python - "$sample/BUILD.gn" "$config" "$io_init" <<'PY'
import pathlib, re, sys
path = pathlib.Path(sys.argv[1])
text = path.read_text(encoding="utf-8")
text, count = re.subn(r'features\s*=\s*\[[^\]]*\]',
                      'features = [ "thermo_dual_demo:thermo_dual_demo" ]', text)
if count != 1:
    raise SystemExit("Expected exactly one features list")
path.write_text(text, encoding="utf-8")
config = pathlib.Path(sys.argv[2])
text = config.read_text(encoding="utf-8")
text, count = re.subn(r'^# CONFIG_SPI_SUPPORT is not set$', 'CONFIG_SPI_SUPPORT=y', text, flags=re.M)
if count != 1 and not re.search(r'^CONFIG_SPI_SUPPORT=y$', text, flags=re.M):
    raise SystemExit("Cannot determine SPI configuration")
config.write_text(text, encoding="utf-8")
io = pathlib.Path(sys.argv[3])
text = io.read_text(encoding="utf-8")
# Keep the unused SPI RX/CS pins on F1/F2 and TFT reset out of PWM mode.
for pin, function in [(11, "SPI0_RXD"), (12, "SPI0_CSN"), (8, "PWM1_OUT")]:
    line = f"    hi_io_set_func(HI_IO_NAME_GPIO_{pin}, HI_IO_FUNC_GPIO_{pin}_{function});"
    if text.count(line) != 1:
        raise SystemExit(f"Unexpected SDK IO configuration for GPIO {pin}")
    text = text.replace(line, f"    /* GPIO {pin} reserved by Thermo_Owl. */")
io.write_text(text, encoding="utf-8")
PY
cd "$sdk"
python build.py BearPi-HM_Nano
sha256sum out/BearPi-HM_Nano/Hi3861_wifiiot_app_allinone.bin
