"""Dry-run the display UART stream. A named serial port is strictly opt-in."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile
import time

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--session", type=int, default=7)
parser.add_argument("--port", help="dedicated display UART, requires pyserial")
args = parser.parse_args()
if not 0 < args.session <= 0xffffffff:
    parser.error("supply a nonzero uint32 session")
host = Path(__file__).resolve().parent
src = host.parents[1] / "esp32" / "tft_isotherm_demo"
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / ("send.exe" if os.name == "nt" else "send")
    path = Path(tmp) / "stream.bin"
    subprocess.run([os.getenv("CC", "gcc"), "-std=c11", "-O2", "-Wall", "-Wextra",
                    "-Werror", "-DOWL_WIRE_TX_ONLY", "-I" + str(src),
                    host / "display_sender.c", src / "display_wire.c",
                    src / "simulated_field.c", "-o", exe], check=True)
    subprocess.run([exe, str(args.session), path], check=True)
    data = path.read_bytes()
packets = data.split(b"\x00")
if packets.pop() or [len(p)+1 for p in packets] != ([120]*14 + [84, 27])*6:
    raise RuntimeError("unexpected packet boundaries")
print(f"6 snapshots, {len(packets)} packets, {len(data)} bytes, max 120 B")
if args.port:
    import serial
    with serial.Serial(args.port, 115200, timeout=0, write_timeout=1) as uart:
        for i, packet in enumerate(packets, 1):
            if uart.write(packet + b"\x00") != len(packet)+1:
                raise OSError("short write")
            uart.flush()
            if i % 16 == 0:
                time.sleep(1)
else:
    print("Dry run only, no serial port opened")
