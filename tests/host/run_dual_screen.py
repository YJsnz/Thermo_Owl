"""Build the host replay in a temporary directory. No SDK or hardware required."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--ubsan", action="store_true", help="Trap undefined behavior with GCC")
parser.add_argument("--soak", action="store_true", help="Also simulate seven days of sampling")
parser.add_argument("--capture", type=Path, help="Write one six-minute loop of SSD1309 pages")
parser.add_argument("--link", action="store_true", help="Exercise a simulated UART and dual displays")
parser.add_argument("--screens", type=Path, help="Write six pairs of OLED and TFT frames")
args = parser.parse_args()
root = Path(__file__).resolve().parents[2]
modules = {
    "firmware/board": ["button_debounce"],
    "firmware/app/tasks": ["input_task", "input_dispatch"],
    "firmware/signal": ["validate", "cusum", "air_handoff", "kalman_temp"],
    "firmware/history": ["temperature_history"],
    "firmware/drivers": ["ssd1309"],
    "firmware/render": ["oled_curve"],
    "esp32/tft_isotherm_demo": ["field_grid", "simulated_field", "tft_isotherms"],
}
flags = ["-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-Ifirmware/core"]
if args.ubsan:
    flags.extend(["-fsanitize=undefined", "-fsanitize-undefined-trap-on-error",
                  "-fno-sanitize-recover=all"])
sources = []
for folder, names in modules.items():
    flags.append("-I" + folder)
    sources.extend(f"{folder}/{name}.c" for name in names)
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / ("dual.exe" if os.name == "nt" else "dual")
    def run(test, extra=(), args=()):
        subprocess.run([os.environ.get("CC", "gcc"), *flags, *sources,
                        f"tests/host/{test}_test.c", *extra, "-lm", "-o", exe],
                       cwd=root, check=True)
        subprocess.run([exe, *args], check=True)

    run("dual_screen")
    if args.soak or args.capture:
        run("sampling_soak", ["tests/host/sim_panel.c"],
            [args.capture.resolve()] if args.capture else [])
    if args.link or args.screens:
        run("display_link", ["tests/host/sim_link.c", "tests/host/sim_panel.c"],
            [args.screens.resolve()] if args.screens else [])
        # The frozen host fixture and the board codec must pass the same cases.
        run("display_link", ["-DOWL_BOARD_CODEC", "esp32/tft_isotherm_demo/display_wire.c",
                             "tests/host/sim_panel.c"])
        run("display_load", ["esp32/tft_isotherm_demo/display_wire.c"])
