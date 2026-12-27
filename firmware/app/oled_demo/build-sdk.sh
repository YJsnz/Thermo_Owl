#!/usr/bin/env bash
set -euo pipefail

# Run in Linux with the BearPi SDK and its toolchain on PATH.
root="$(cd "$(dirname "$0")/../.." && pwd)"
sdk="$(cd -- "${1:?usage: build-sdk.sh /path/to/bearpi}" && pwd -P)"
sample="$sdk/applications/BearPi/BearPi-HM_Nano/sample"
demo="$sample/thermo_oled_demo"
backup="$(mktemp)"
cp "$sample/BUILD.gn" "$backup"
restore_sample() { cp "$backup" "$sample/BUILD.gn"; rm -f "$backup"; }
trap restore_sample EXIT
mkdir -p "$demo"/{app/oled_demo,board,drivers,history,render}
cp "$root/BUILD.gn" "$demo/BUILD.gn"
cp "$root/app/oled_demo/oled_demo.c" "$demo/app/oled_demo/"
cp "$root/board/"oled_i2c.[ch] "$demo/board/"
cp "$root/board/gpio_ready.h" "$demo/board/"
cp "$root/drivers/"ssd1309.[ch] "$demo/drivers/"
cp "$root/history/"temperature_history.[ch] "$demo/history/"
cp "$root/render/"oled_curve.[ch] "$demo/render/"
python - "$sample/BUILD.gn" <<'PY'
import pathlib, re, sys
path = pathlib.Path(sys.argv[1])
text = path.read_text(encoding="utf-8")
text, count = re.subn(r'features\s*=\s*\[[^\]]*\]',
                      'features = [ "thermo_oled_demo:thermo_oled_demo" ]', text)
if count != 1:
    raise SystemExit("Expected exactly one features list")
path.write_text(text, encoding="utf-8")
PY
cd "$sdk"
python build.py BearPi-HM_Nano
sha256sum out/BearPi-HM_Nano/Hi3861_wifiiot_app_allinone.bin
