#!/usr/bin/env bash
set -euo pipefail

# Run in Linux with the BearPi-HM_Nano SDK and its toolchain on PATH.
root="$(cd "$(dirname "$0")/../.." && pwd)"
sdk="$(cd -- "${1:?usage: build-sdk.sh /path/to/bearpi}" && pwd -P)"
sample="$sdk/applications/BearPi/BearPi-HM_Nano/sample"
build_gn="$sample/BUILD.gn"
out_bin="$sdk/out/BearPi-HM_Nano/Hi3861_wifiiot_app_allinone.bin"

if [[ ! -f "$build_gn" ]]; then
  echo "ERROR: missing $build_gn" >&2
  exit 1
fi

lock_file="$sdk/.thermo_sched_bringup.lock"
if ! command -v flock >/dev/null 2>&1; then
  echo "ERROR: flock is required to serialize SDK builds safely" >&2
  exit 1
fi
exec 9>"$lock_file"
if ! flock -n 9; then
  echo "ERROR: another build-sdk.sh run holds $lock_file" >&2
  exit 1
fi

backup="$(mktemp)"
stamp="$(mktemp)"
demo="$(mktemp -d "$sample/thermo_sched_bringup.XXXXXX")"
demo_name="$(basename "$demo")"
cp "$build_gn" "$backup"

cleanup() {
  cp "$backup" "$build_gn"
  rm -rf "$demo"
  rm -f "$backup" "$stamp"
}
trap cleanup EXIT

mkdir -p "$demo"/{app/sched_bringup,platform/openharmony,runtime,ads,include,network,core,board,drivers,history,render,firmware/signal,config}
cp "$root/app/sched_bringup/BUILD.gn" "$demo/BUILD.gn"
cp "$root/app/sched_bringup/sched_bringup.c" "$demo/app/sched_bringup/"
cp "$root/platform/openharmony/osal_openharmony.c" "$demo/platform/openharmony/"
cp "$root/runtime/"{task_manager,task_config,task_runtime,ads_bridge,owl_shared_state}.[ch] "$demo/runtime/"
cp "$root/ads/"{ads_heap,sched_core,sched_common,sched_fifo,sched_fp,sched_edf,sched_ads}.c "$demo/ads/"
cp "$root/ads/"{ads_types,sched_internal}.h "$demo/ads/"
cp "$root/include/"{thermo_owl,osal,task,scheduler}.h "$demo/include/"
cp "$root/network/"{net_provision_cfg,mqtt_v1_codec,hi3861_wifi_mqtt}.[ch] "$demo/network/"
cp "$root/core/"{quality,sample}.h "$demo/core/"
cp "$root/board/oled_i2c".[ch] "$demo/board/"
cp "$root/drivers/"{ssd1309,bh1750,dht11}.[ch] "$demo/drivers/"
cp "$root/history/temperature_history".[ch] "$demo/history/"
cp "$root/render/oled_curve".[ch] "$demo/render/"
cp "$root/signal/kalman_temp".[ch] "$demo/firmware/signal/"
cp "$root/../config/thermo_owl_config.h" "$demo/config/"

python - "$build_gn" "$demo_name" <<'PY'
import pathlib, re, sys
path = pathlib.Path(sys.argv[1])
demo_name = sys.argv[2]
text = path.read_text(encoding="utf-8")
text, count = re.subn(r'features\s*=\s*\[[^\]]*\]',
                      f'features = [ "{demo_name}:thermo_sched_bringup" ]', text)
if count != 1:
    raise SystemExit("Expected exactly one features list")
path.write_text(text, encoding="utf-8")
PY

touch "$stamp"
cd "$sdk"
python build.py BearPi-HM_Nano

if [[ ! -f "$out_bin" ]]; then
  echo "ERROR: expected output binary not found: $out_bin" >&2
  exit 1
fi
if [[ ! "$out_bin" -nt "$stamp" ]]; then
  echo "ERROR: output binary is stale (not updated by this build): $out_bin" >&2
  exit 1
fi
sha256sum "$out_bin"
