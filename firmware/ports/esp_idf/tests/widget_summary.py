"""Compare the test console captures. Each timed batch contains 24 frames."""
from pathlib import Path
from statistics import median
import sys


def read(path):
    rows = []
    for line in Path(path).read_text(encoding="utf-8-sig").splitlines():
        row = dict(pair.split("=") for pair in line.split())
        rows.append({key: int(value, 16 if key == "crc" else 10) for key, value in row.items()})
    assert [(r["run"], r["m"]) for r in rows] == [(run, mode) for run in range(7) for mode in range(3)]
    return rows


baseline, candidate = map(read, sys.argv[1:])
for old, new in zip(baseline, candidate):
    assert (old["crc"], old["area"]) == (new["crc"], new["area"])
    assert old["area"] == (320 * 196, 104 * 44, 0)[old["m"]] * 24


def spread(values):
    return f"{median(values):.2f} [{min(values):.2f}, {max(values):.2f}]"


for mode in range(3):
    for name, rows in (("old", baseline), ("new", candidate)):
        samples = rows[6 + mode::3]
        assert len(samples) == 5
        print(mode, name, "us/frame", spread([r["us"] / 24 for r in samples]),
              "LCD calls", spread([r["io"] / 24 for r in samples]),
              "other", spread([(r["us"] - r["io"]) / 24 for r in samples]))
        if mode == 0:
            for key in ("setup", "ram", "ps", "tree"):
                print(key, spread([r[key] for r in samples]))
