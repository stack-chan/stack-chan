"""Replay the COM12 hotspot benchmark from a saved hotspot_benchmark.py output folder."""

import argparse
import hashlib
import json
import zlib
from pathlib import Path

from render_fixture import compare_runs


def load(path):
    return json.loads(path.read_text(encoding="utf-8"))


def replay(folder, label):
    run = load(folder / f"{label}.json")
    events = folder / f"{label}-events"
    records = [
        json.loads(line)
        for line in (events / "events.jsonl").read_text(encoding="utf8").splitlines()
    ]
    completed = {r["attempt"]: r for r in records if r["kind"] == "tts_done"}
    attempts = {row["attempt"] for row in run["turns"]}
    if len(attempts) != 3 or len(run["turns"]) != 3:
        raise ValueError(f"{label}: expected three distinct completed trials")
    for row in run["turns"]:
        index = completed[row["attempt"]]["turn"]
        payload = (events / f"reply-{index}.pcm").read_bytes()
        sent = load(events / f"reply-{index}.json")
        if not (
            hashlib.sha256(payload).hexdigest() == run["fixture"]["reply_sha256"]
            and zlib.crc32(payload) == sent["emitted_crc32"]
            and len(payload) == sent["pcm_bytes"] == row["submitted_samples"] * 2 == 515200
            and row["output_rate"] == 48000
            and row["output_samples"] == 772800
        ):
            raise ValueError(f"{label} playback {index}: inconsistent fixed reply")
        print(
            label,
            index,
            "frame max ms",
            row["max_frame_ms"],
            "audio gap ms",
            row["max_audio_gap_ms"],
            "underruns",
            row["underruns"],
        )
    heap = load(folder / f"{label}-heap.json")
    if [r["cycles"] for r in heap] != [0, 15, 30]:
        raise ValueError(f"{label}: expected Drawer measurements at 0/15/30 cycles")
    return heap


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    folder = parser.parse_args().folder
    compare_runs(argparse.Namespace(first=folder / "before.json", second=folder / "after.json"))
    before, after = [replay(folder, label) for label in ("before", "after")]
    for old, new in zip(before, after, strict=True):
        print(
            "cycles",
            old["cycles"],
            "candidate minus baseline bytes",
            "free",
            new["free_bytes"] - old["free_bytes"],
            "largest",
            new["largest_block_bytes"] - old["largest_block_bytes"],
        )


if __name__ == "__main__":
    main()
