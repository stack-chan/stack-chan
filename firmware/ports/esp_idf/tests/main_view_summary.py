"""Compare two main_view_bench.py captures, with fixed warm-up exclusions."""
import re
import sys
from pathlib import Path
from statistics import median


def capture(path):
    text = Path(path).read_text(encoding="utf-8-sig")
    rows = [
        {k: int(v, 16 if k == "crc" else 10) for k, v in re.findall(r"(\w+)=([0-9a-f]+)", line)}
        for line in text.splitlines() if line.startswith(("m=", "part="))
    ]
    assert len(rows) == 38
    assert all(r["m"] == i // 6 + 2 and r["av"] == r["n"] > 0 for i, r in enumerate(rows[:24]))
    assert all(r["part"] == i % 2 for i, r in enumerate(rows[24:]))
    return rows


def stats(values):
    return f"{median(values):.3f} [{min(values):.3f}, {max(values):.3f}]"


old, new = map(capture, sys.argv[1:])
assert all(a["crc"] == b["crc"] for a, b in zip(old[24:], new[24:]))
for name, rows in (("old", old), ("new", new)):
    print(name, "MainView bytes", rows[-1]["tree"])
    for mode in range(2, 6):
        trial = [r for r in rows if r.get("m") == mode][1:]
        print(mode, "ms", stats([r["lcd"] / r["n"] / 1000 for r in trial]),
              "fps", stats([1e6 * r["n"] / r["us"] for r in trial]),
              "slow", sum(r["slow"] for r in trial), "/", sum(r["n"] for r in trial),
              "free", median(r["ram"] for r in trial), median(r["ps"] for r in trial),
              "stack", min(r["stack"] for r in trial))
    for part in range(2):
        trial = [r for r in rows if r.get("part") == part][2:]
        print(("AppBar", "DrawerMenu")[part], "ms", stats([r["us"] / 24000 for r in trial]),
              "non-IO ms", stats([(r["us"] - r["io"]) / 24000 for r in trial]),
              "stack", min(r["stack"] for r in trial), "crc", hex(trial[0]["crc"]))
