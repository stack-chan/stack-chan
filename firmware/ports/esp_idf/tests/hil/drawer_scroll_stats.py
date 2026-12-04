"""Summarize saved CoreS3 Drawer timing logs without opening a device."""

import argparse
import re
from itertools import pairwise
from math import ceil
from pathlib import Path
from statistics import median


def summarize(path):
    updates = []
    captures = 0
    for line in path.read_text(errors="replace").splitlines():
        if "ui-scroll:" not in line:
            continue
        fields = {key: int(value) for key, value in re.findall(r"(\w+)=(\d+)", line)}
        if "t_us" in fields:
            updates.append(fields)
        if "mode" not in fields:
            continue
        count = fields["updates"]
        if len(updates) != count or fields["dropped"] or count < 2:
            raise ValueError(
                f"{path}: incomplete capture ({len(updates)}/{count}, {fields['dropped']} dropped)"
            )
        captures += 1
        print(path, line.split("ui-scroll:", 1)[1].strip())
        print(f"  face_fps={1_000_000 * fields['frames'] / fields['span_us']:.2f}")
        measurements = {
            "read": [u["read_us"] for u in updates],
            "sample_to_scroll": [u["apply_us"] for u in updates],
            "scroll_to_pixels": [u["render_us"] for u in updates],
            "pixels_to_lcd": [u["lcd_us"] for u in updates],
            "sample_to_lcd": [u["apply_us"] + u["render_us"] + u["lcd_us"] for u in updates],
            "update_interval": [b["t_us"] - a["t_us"] for a, b in pairwise(updates)],
        }
        for name, values in measurements.items():
            p95 = sorted(values)[ceil(0.95 * len(values)) - 1]
            print(
                f"  {name}_us p50={median(values):g} p95={p95} range={min(values)}..{max(values)}"
            )
        print(f"  panel_only_updates={sum(not u['full'] for u in updates)}")
        updates.clear()
    if updates:
        raise ValueError(f"{path}: missing capture summary")
    if not captures:
        raise ValueError(f"{path}: no scroll traces")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", type=Path, nargs="+")
    for log in parser.parse_args().logs:
        summarize(log)
