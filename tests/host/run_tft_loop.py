"""Build the real sketch against host recording stubs, with C files compiled as C."""
import os
from pathlib import Path
import subprocess
import tempfile
import sys

host = Path(__file__).resolve().parent
src = host.parents[1] / "esp32" / "tft_isotherm_demo"
flags = ["-O2", "-Wall", "-Wextra", "-Werror", "-pedantic", "-I" + str(src)]
if "--ubsan" in sys.argv:
    flags.extend(["-fsanitize=undefined", "-fsanitize-undefined-trap-on-error"])
with tempfile.TemporaryDirectory() as tmp:
    objects = []
    for name in ("field_grid", "simulated_field", "tft_isotherms", "display_wire"):
        obj = Path(tmp) / (name + ".o")
        subprocess.run([os.getenv("CC", "gcc"), "-std=c11", *flags, "-c",
                        src / (name + ".c"), "-o", obj], check=True)
        objects.append(obj)
    exe = Path(tmp) / ("loop.exe" if os.name == "nt" else "loop")
    subprocess.run([os.getenv("CXX", "g++"), "-std=c++14", *flags,
                    "-I" + str(host / "tft_stubs"), host / "tft_loop_test.cpp",
                    *objects, "-o", exe], check=True)
    subprocess.run([exe], check=True)
    subprocess.run([os.getenv("CXX", "g++"), "-std=c++14", *flags,
                    "-DOWL_DISPLAY_UART", "-DOWL_DISPLAY_RX=32", "-DOWL_DISPLAY_TX=33",
                    "-DOWL_DISPLAY_SESSION=7", "-I" + str(host / "tft_stubs"),
                    host / "display_uart_test.cpp", *objects, "-o", exe], check=True)
    subprocess.run([exe], check=True)
