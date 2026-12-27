#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd -P)"
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
sample="$tmp/sdk/applications/BearPi/BearPi-HM_Nano/sample"
mkdir -p "$sample" "$tmp/bin"
printf 'features = [ "original:original" ]\n' > "$sample/BUILD.gn"
cp "$sample/BUILD.gn" "$tmp/original"
printf '#!/usr/bin/env bash\nexec python3 "$@"\n' > "$tmp/bin/python"
chmod +x "$tmp/bin/python"
cat > "$tmp/sdk/build.py" <<'PY'
import os
from pathlib import Path
sample = Path("applications/BearPi/BearPi-HM_Nano/sample/BUILD.gn")
assert "thermo_oled_demo:thermo_oled_demo" in sample.read_text()
if os.environ.get("FAIL_BUILD"):
    raise SystemExit(1)
output = Path("out/BearPi-HM_Nano/Hi3861_wifiiot_app_allinone.bin")
output.parent.mkdir(parents=True, exist_ok=True)
output.write_bytes(b"test")
PY
export PATH="$tmp/bin:$PATH"
cd "$tmp"
bash "$root/firmware/app/oled_demo/build-sdk.sh" sdk
cmp "$sample/BUILD.gn" "$tmp/original"
if FAIL_BUILD=1 bash "$root/firmware/app/oled_demo/build-sdk.sh" sdk; then
    echo "Expected build failure" >&2
    exit 1
fi
cmp "$sample/BUILD.gn" "$tmp/original"
