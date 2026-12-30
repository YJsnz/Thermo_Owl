"""Generate a PNG from the same RGB565 tiles used by the firmware."""
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zlib


def chunk(kind, data):
    return (struct.pack(">I", len(data)) + kind + data
            + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF))


def main():
    layers = sys.argv[2:] == ["--layers"]
    if len(sys.argv) != 2 and not layers:
        raise SystemExit("usage: python render_tft_preview.py output.png [--layers]")
    root = Path(__file__).resolve().parents[2]
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / ("preview.exe" if os.name == "nt" else "preview")
        raw = Path(tmp) / "frame.bin"
        subprocess.run([
            os.environ.get("CC", "gcc"), "-std=c11",
            "-I" + str(root / "esp32/tft_isotherm_demo"),
            str(root / "tests/host/tft_preview.c"),
            str(root / "esp32/tft_isotherm_demo/simulated_field.c"),
            str(root / "esp32/tft_isotherm_demo/field_grid.c"),
            str(root / "esp32/tft_isotherm_demo/tft_isotherms.c"), "-o", str(exe),
        ], check=True)
        subprocess.run([str(exe), str(raw), *sys.argv[2:]], check=True)
        pixels = raw.read_bytes()
    width, height = (1440, 640) if layers else (480, 320)
    if len(pixels) != width * height * 2:
        raise SystemExit("unexpected frame size")
    rows = bytearray()
    for y in range(height):
        rows.append(0)
        for x in range(width):
            index = (y // 320) * (width // 480) + x // 480
            i = ((index * 320 + y % 320) * 480 + x % 480) * 2
            p = (pixels[i] << 8) | pixels[i + 1]
            r, g, b = (p >> 11) & 31, (p >> 5) & 63, p & 31
            rows.extend((r * 255 // 31, g * 255 // 63, b * 255 // 31))
    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    Path(sys.argv[1]).write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header)
                                  + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


if __name__ == "__main__":
    main()
