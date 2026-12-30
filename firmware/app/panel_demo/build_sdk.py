"""Build this demo as the only sample in a separate BearPi SDK checkout."""
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
FW = HERE.parents[2]
PRODUCT = "BearPi-HM_Nano"


def build(sdk):
    sdk = sdk.resolve(strict=True)
    sample = sdk / "applications" / "BearPi" / PRODUCT / "sample"
    config = sample / "BUILD.gn"
    demo = sample / "thermo_panel_demo"
    image = sdk / "out" / PRODUCT / "Hi3861_wifiiot_app_allinone.bin"
    if demo.exists() or demo.is_symlink():
        raise SystemExit("thermo_panel_demo already exists; use a clean SDK sample directory")
    before = config.read_bytes()
    modified, count = re.subn(rb'\bfeatures\s*=\s*\[[^\]]*\]',
                              b'features = [ "thermo_panel_demo:thermo_panel_demo" ]', before)
    if count != 1:
        raise SystemExit("Expected exactly one features list")
    old_stat = image.stat().st_mtime_ns if image.exists() else None
    gn = (HERE / "BUILD.gn").read_text(encoding="utf-8")
    with tempfile.TemporaryDirectory(dir=sample, prefix="owl_stage_") as tmp:
        stage = Path(tmp)
        shutil.copyfile(HERE / "BUILD.gn", stage / "BUILD.gn")
        sources = re.findall(r'"([a-z0-9_/]+\.c)"', gn)
        for name in sources:
            dest = stage / name
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(FW / name, dest)
            if (FW / name).with_suffix(".h").is_file():
                shutil.copyfile((FW / name).with_suffix(".h"), dest.with_suffix(".h"))
        (stage / "firmware/core").mkdir()
        for header in ("sample.h", "quality.h"):
            shutil.copyfile(FW / "firmware/core" / header, stage / "firmware/core" / header)
        (stage / "config").mkdir()
        config_header = "config/thermo_owl_config.h"
        shutil.copyfile(FW / config_header, stage / config_header)
        if not (stage / "firmware/drivers/ssd1309.c").is_file():
            raise SystemExit("Driver missing from GN sources")
        try:
            stage.rename(demo)
            try:
                config.write_bytes(modified)
                subprocess.run([sys.executable, "build.py", PRODUCT], cwd=sdk, check=True)
            finally:
                config.write_bytes(before)
        finally:
            if not stage.exists() and demo.exists():
                demo.rename(stage)
    if not image.is_file() or not image.stat().st_size or image.stat().st_mtime_ns == old_stat:
        raise SystemExit("No fresh image; check the SDK build and output directory")
    print("New image:", image)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("usage: python3 build_sdk.py /path/to/bearpi")
    build(Path(sys.argv[1]))
