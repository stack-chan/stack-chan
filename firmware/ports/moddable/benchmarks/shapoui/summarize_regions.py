"""Summarize complete, single-boot CoreS3 UIT logs (Piu, XS, C++)."""
import re
import sys
from pathlib import Path
from statistics import median


def samples(path):
    groups = {}
    for line in Path(path).read_text(encoding="utf-8").splitlines():
        match = re.search(r"UIT (\S+) mode=(\d+) batch=(\d+)", line)
        if not match:
            continue
        engine, mode, batch = match.groups()
        group = groups.setdefault((engine, int(mode)), {})
        if batch in group:
            raise ValueError(f"duplicate batch in {line}")
        group[batch] = {k: int(v) for k, v in re.findall(r"(\w+)=(\d+)", line)}
    return groups


def summarize(label, groups, engine, start):
    frames = []
    for action in range(3):
        group = groups[engine, start + action]
        if set(group) != set("0123456"):
            raise ValueError(f"incomplete {label} mode {action}")
        frames.append([group[str(i)] for i in range(2, 7)])
    rows = sum(frames, [])
    times = [median(r["us"] for r in group) / 24000 for group in frames]
    slow = [sum(r["slow"] for r in group) for group in frames]
    vm = max(r["slotsB"] + r["chunksB"] for r in rows) if "slotsB" in rows[0] else "-"
    print(label, *(f"{ms:.3f}" for ms in times), *slow, min(r["ram"] for r in rows),
          min(r["ps"] for r in rows), vm, max(r["peak"] for r in rows), sep="\t")


if __name__ == "__main__":
    piu, xs, cpp = map(samples, sys.argv[1:])
    print("engine\tmouth_ms\teyes_ms\tidle_ms\tslow_mouth\tslow_eyes\tslow_idle\tram_B\tps_B\tvm_B\tpeak_us")
    summarize("Piu", piu, "region-piu", 0)
    summarize("XS-full", xs, "region-full", 0)
    summarize("XS-dirty", xs, "region-xs", 0)
    summarize("CPP-full", cpp, "cpp", 0)
    summarize("CPP-dirty", cpp, "cpp", 3)
