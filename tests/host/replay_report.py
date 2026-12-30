"""Build a standalone review page directly from the two host capture streams."""
import base64
import json
from pathlib import Path
import struct
import zlib

ROOT = Path(__file__).resolve().parents[2] / "build" / "replay"


def chunk(tag, data):
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))


def image(data, tft=False):
    width, height = (480, 320) if tft else (128, 64)
    rows = bytearray()
    for y in range(height):
        rows.append(0)
        for x in range(width):
            if tft:
                i = 2 * (width*y + x)
                px = data[i] * 256 + data[i+1]
                rows.extend(((px >> 11)*255//31, (px >> 5 & 63)*255//63, (px & 31)*255//31))
            else:
                lit = data[(y//8)*width + x] & (1 << (y%8))
                rows.extend((189, 247, 255) if lit else (6, 18, 26))
    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header)
           + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))
    return "data:image/png;base64," + base64.b64encode(png).decode("ascii")


def main():
    curves = (ROOT / "curve.bin").read_bytes()
    screens = (ROOT / "screens.bin").read_bytes()
    stride = 1024 + 480 * 320 * 2
    if len(curves) != 120 * 1024 or len(screens) != 6 * stride:
        raise ValueError("Run run_dual_screen.py with both captures first")
    data = {"samples": [image(curves[i:i+1024]) for i in range(0, len(curves), 1024)],
            "pairs": [[image(screens[i:i+1024]), image(screens[i+1024:i+stride], True)]
                      for i in range(0, len(screens), stride)]}
    template = Path(__file__).with_name("replay_template.html").read_text(encoding="utf-8")
    (ROOT / "ThermoOwl_Replay.html").write_text(template.replace("__DATA__", json.dumps(data)),
                                                encoding="utf-8")


if __name__ == "__main__":
    main()
