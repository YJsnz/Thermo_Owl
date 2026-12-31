#!/usr/bin/env bash
set -euo pipefail

# Run in Linux with the BearPi-HM_Nano SDK and its toolchain on PATH.
root="$(cd "$(dirname "$0")/../.." && pwd)"
sdk="$(cd -- "${1:?usage: build-sdk.sh /path/to/bearpi}" && pwd -P)"
sample="$sdk/applications/BearPi/BearPi-HM_Nano/sample"
demo="$sample/thermo_sched_bringup"
backup="$(mktemp)"
cp "$sample/BUILD.gn" "$backup"
restore_sample() { cp "$backup" "$sample/BUILD.gn"; rm -f "$backup"; }
trap restore_sample EXIT

rm -rf "$demo"
mkdir -p "$demo"/{app/sched_bringup,platform/openharmony,runtime,ads,include}
cp "$root/app/sched_bringup/BUILD.gn" "$demo/BUILD.gn"
cp "$root/app/sched_bringup/sched_bringup.c" "$demo/app/sched_bringup/"
cp "$root/platform/openharmony/osal_openharmony.c" "$demo/platform/openharmony/"
cp "$root/runtime/"{task_manager,task_config,task_runtime,ads_bridge,owl_shared_state}.[ch] "$demo/runtime/"
cp "$root/ads/"{ads_heap,sched_core,sched_common,sched_fifo,sched_fp,sched_edf,sched_ads}.c "$demo/ads/"
cp "$root/ads/"{ads_types,sched_internal}.h "$demo/ads/"
cp "$root/include/"{thermo_owl,osal,task,scheduler}.h "$demo/include/"

python - "$sample/BUILD.gn" <<'PY'
import pathlib, re, sys
path = pathlib.Path(sys.argv[1])
text = path.read_text(encoding="utf-8")
text, count = re.subn(r'features\s*=\s*\[[^\]]*\]',
                      'features = [ "thermo_sched_bringup:thermo_sched_bringup" ]', text)
if count != 1:
    raise SystemExit("Expected exactly one features list")
path.write_text(text, encoding="utf-8")
PY

cd "$sdk"
python build.py BearPi-HM_Nano
sha256sum out/BearPi-HM_Nano/Hi3861_wifiiot_app_allinone.bin
