"""Run the integrated panel and record actual SSD1309 page writes as a PNG."""
from pathlib import Path
import os
import struct
import subprocess
import tempfile
import zlib
import sys
sys.dont_write_bytecode = True
from render_oled_preview import chunk

root = Path(__file__).resolve().parents[2]
fw = root / "firmware"
sources = ["app/panel_demo/panel.c", "app/tasks/input_task.c", "board/button_debounce.c",
           "signal/air_handoff.c", "signal/kalman_temp.c", "app/tasks/input_dispatch.c",
           "signal/cusum.c", "signal/validate.c", "drivers/ssd1309.c"]
inc = ["-I" + str(fw / path) for path in ("app/panel_demo", "app/tasks", "board", "core",
                                         "signal", "drivers")]
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / ("panel.exe" if os.name == "nt" else "panel")
    frames = Path(tmp) / "frames"
    flags = [os.environ.get("CC", "gcc"), "-std=c11", "-O2", "-pedantic",
             "-Wall", "-Wextra", "-Werror"]
    if "--ubsan" in sys.argv:
        flags.extend(["-fsanitize=undefined", "-fsanitize-undefined-trap-on-error"])
    common = [*inc, *(fw / s for s in sources)]
    subprocess.run([*flags, *common, root / "tests/host/panel_test.c",
                    "-lm", "-o", exe], check=True)
    subprocess.run([exe, frames], check=True)
    data = frames.read_bytes()
    if "--dht11" in sys.argv:
        # Keep the unmerged driver isolated. Never install it into the SDK.
        rev = "200b296a4fe92e20b6356526742677a85958e783"
        for file in ("dht11.c", "dht11.h"):
            (Path(tmp) / file).write_bytes(subprocess.check_output(
                ["git", "show", rev + ":firmware/drivers/" + file], cwd=root))
        subprocess.run([*flags, "-I" + tmp, *common,
                        fw / "app/panel_demo/panel_dht11.c", Path(tmp) / "dht11.c",
                        root / "tests/host/panel_dht11_test.c", "-lm", "-o", exe], check=True)
        subprocess.run([exe], check=True)
assert len(data) == 8 * 1024
rows = bytearray()
for pair in range(4):
    for y in range(72):
        line = bytearray([0])
        for j in range(2):
            start = (pair * 2 + j) * 1024
            for x in range(136):
                if x < 4 or x >= 132 or y < 4 or y >= 68:
                    color = (26, 39, 47)
                elif data[start + (y-4)//8 * 128 + x-4] & (1 << ((y-4)%8)):
                    color = (161, 236, 255)
                else:
                    color = (3, 10, 17)
                line.extend(bytes(color)*3)
        rows.extend(line*3)
header = struct.pack(">IIBBBBB", 272*3, 288*3, 8, 2, 0, 0, 0)
output = root / "traces/panel-demo/preview.png"
output.parent.mkdir(exist_ok=True)
output.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header)
                   + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))
