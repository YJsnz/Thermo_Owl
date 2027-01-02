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


def build(sdk, hal=None, light_hal=None):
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
        if hal is not None:
            gn = gn.replace("  sources = [", """  defines = [ "OWL_PANEL_DHT11" ]
  sources = [
    "firmware/app/panel_demo/panel_dht11.c",
    "firmware/drivers/dht11.c",
    "firmware/board/panel_hal.c",""")
        if light_hal is not None:
            gn = gn.replace('"OWL_PANEL_DHT11" ]', '"OWL_PANEL_DHT11", "OWL_PANEL_LIGHT" ]')
            gn = gn.replace("  sources = [", """  sources = [
    "firmware/app/panel_demo/panel_light.c",
    "firmware/drivers/bh1750.c",
    "firmware/board/light_hal.c",""")
        (stage / "BUILD.gn").write_text(gn, encoding="utf-8")
        sources = re.findall(r'"([a-z0-9_/]+\.c)"', gn)
        for name in sources:
            dest = stage / name
            dest.parent.mkdir(parents=True, exist_ok=True)
            if name == "firmware/board/light_hal.c":
                shutil.copyfile(light_hal, dest)
                continue
            if name == "firmware/board/panel_hal.c":
                shutil.copyfile(hal, dest)
                continue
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
    import argparse
    parser = argparse.ArgumentParser()
    parser.add_argument("sdk", type=Path)
    parser.add_argument("--dht11-hal", type=Path, help="board implementation of OwlPanelDht11Platform")
    parser.add_argument("--bh1750-hal", type=Path, help="board implementation of OwlPanelLightPlatform")
    args = parser.parse_args()
    if args.bh1750_hal and not args.dht11_hal:
        parser.error("--bh1750-hal requires sensor mode (--dht11-hal)")
    build(args.sdk, args.dht11_hal, args.bh1750_hal)
