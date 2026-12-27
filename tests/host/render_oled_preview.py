"""Render the board's simulated page buffer to a nearest-neighbor PNG."""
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
    if len(sys.argv) != 2:
        raise SystemExit("usage: python render_oled_preview.py output.png")
    root = Path(__file__).resolve().parents[2]
    with tempfile.TemporaryDirectory() as directory:
        executable = Path(directory) / ("preview.exe" if os.name == "nt" else "preview")
        buffer = Path(directory) / "frame.bin"
        subprocess.run([
            os.environ.get("CC", "gcc"), "-std=c11",
            "-I" + str(root / "firmware/history"), "-I" + str(root / "firmware/render"),
            str(root / "tests/host/oled_preview.c"),
            str(root / "firmware/history/temperature_history.c"),
            str(root / "firmware/render/oled_curve.c"), "-o", str(executable),
        ], check=True)
        subprocess.run([str(executable), str(buffer)], check=True)
        frame = buffer.read_bytes()
    if len(frame) != 1024:
        raise SystemExit("unexpected frame size")
    background, foreground = bytes((9, 18, 22)), bytes((123, 231, 255))
    rows = bytearray()
    for y in range(64):
        row = b"\x00" + b"".join(
            (foreground if frame[(y // 8) * 128 + x] & (1 << (y % 8))
             else background) * 6 for x in range(128))
        rows.extend(row * 6)
    header = struct.pack(">IIBBBBB", 768, 384, 8, 2, 0, 0, 0)
    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header)
           + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))
    Path(sys.argv[1]).write_bytes(png)


if __name__ == "__main__":
    main()
