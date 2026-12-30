"""Check V2.9 binary STL geometry and prepare only the BearPi and screen gauges."""
import argparse
import csv
import io
import math
from collections import Counter
from pathlib import Path
import struct
from zipfile import ZipFile, ZIP_DEFLATED


ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "docs" / "ThermoOwl_V2.9_全套图纸.zip"
GAUGES = ["Tests/T3_OLEDGauge.stl", "Tests/T4_TFTGauge.stl", "Tests/T5_HM_Nano_LED.stl"]
GAUGES.extend(f"STL/09_Clamp_{i}.stl" for i in range(1, 5))
PARTS = ["STL/01_Base.stl", "STL/02_Hood.stl"]
BED_MM = 180


def inspect(data):
    if len(data) < 84:
        raise ValueError("truncated STL")
    count, = struct.unpack_from("<I", data, 80)
    if not count or len(data) != 84 + 50 * count:
        raise ValueError("unexpected binary STL size")
    low, high = [math.inf] * 3, [-math.inf] * 3
    edges = Counter()
    for row in struct.iter_unpack("<12fH", data[84:]):
        a, b, c = row[3:6], row[6:9], row[9:12]
        for p in (a, b, c):
            for i, value in enumerate(p):
                if not math.isfinite(value):
                    raise ValueError("nonfinite vertex")
                low[i] = min(low[i], value)
                high[i] = max(high[i], value)
        for start, end in ((a, b), (b, c), (c, a)):
            edges[tuple(sorted((start, end)))] += 1
    return [hi - lo for hi, lo in zip(high, low)], sum(n != 2 for n in edges.values())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--export", type=Path, help="New zip with seven unscaled STLs and a blank measurement log")
    args = parser.parse_args()
    selected = {}
    rows = []
    with ZipFile(SOURCE) as archive:
        for name in GAUGES + PARTS:
            data = archive.read(name)
            dims, bad = inspect(data)
            fits = max(dims) <= BED_MM
            values = [f"{v:.2f}" for v in dims]
            print(name, " x ".join(values), "mm", "fits" if fits else "oversize",
                  f"edges with count != 2: {bad}")
            if name in GAUGES:
                if bad or not fits or min(dims) <= 0:
                    raise ValueError(f"check mesh before slicing: {name}")
                selected[Path(name).name] = data
                rows.append([Path(name).name, *values, "", "", "", "", ""])
    if args.export:
        with ZipFile(args.export, "x", compression=ZIP_DEFLATED) as out:
            for name, data in selected.items():
                out.writestr(name, data)
            buf = io.StringIO()
            writer = csv.writer(buf)
            writer.writerow(["文件", "设计X_mm", "设计Y_mm", "设计Z_mm", "实测X_mm",
                             "实测Y_mm", "实测Z_mm", "干涉或偏差", "试装结论"])
            writer.writerows(rows)
            out.writestr("measurements.csv", buf.getvalue().encode("utf-8-sig"))
        with ZipFile(args.export) as check:
            for name, data in selected.items():
                if check.read(name) != data:
                    raise ValueError(f"export mismatch: {name}")


if __name__ == "__main__":
    main()
