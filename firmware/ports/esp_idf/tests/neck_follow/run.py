"""Install the fixture in the inactive MOD slot, measure BaseMotion, restore both slot generations."""

import argparse
import csv
import json
import math
import re
import sys
import time
from importlib import import_module
from pathlib import Path

tools = Path(__file__).resolve().parents[2] / "tools"
sys.path.insert(0, str(tools))
firmware = import_module("firmware")
mod = import_module("mod")

READ = r"neck-hil: read t=(\d+),(\d+),(\d+) raw=(\d+),(\d+)"
GOAL = r"neck-hil: goal t=(\d+),(\d+) rad=([-\d.]+),([-\d.]+) raw=(\d+),(\d+) ms=(\d+) ok=1"


def pitch(raw):
    return (620 - raw) * math.pi / 576


def capture(port, report, expected_slot):
    import serial
    from esptool.reset import HardReset

    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "hil"))
    from drawer_screen_cores3 import Console

    class Recorder(Console):
        def wait(self, pattern, timeout=5):
            deadline = time.monotonic() + timeout
            while time.monotonic() < deadline:
                try:
                    if not self.port.is_open:
                        self.port.open()
                    line = self.port.readline().decode(errors="replace").strip()
                except (serial.SerialException, OSError):
                    self.port.close()
                    time.sleep(0.1)
                    continue
                if not line:
                    continue
                report.write(line + "\n")
                report.flush()
                if re.search(
                    r"Guru Meditation|abort\(\)|\[trap\]|mod-boot: reject|MOD event .*failed", line
                ):
                    raise RuntimeError(line)
                match = re.search(pattern, line)
                if match:
                    return match
            raise TimeoutError(pattern)

    with serial.Serial(port=None, baudrate=115200, timeout=0.15) as stream:
        stream.port = port
        stream.dtr = stream.rts = False
        stream.open()
        c = Recorder(stream)
        HardReset(stream, uses_usb=True)()
        c.wait(r"neck-hil: source=BaseMotion\.read_present_position", 45)
        name, gen = expected_slot
        c.wait(rf"mod-boot: ready slot={name} generation={gen}\b", 30)
        c.send("tap 120 150")
        c.send("tap 300 22")
        c.wait(r"ui-lcd: presented screen=0 bar=1 drawer=1")
        time.sleep(0.25)
        c.send("tap 280 22")
        probe = list(map(int, c.wait(READ).groups()))
        c.wait(r"neck-hil: off ok=1")
        if not (51 <= probe[3] <= 869 and 635 <= probe[4] <= 893):
            raise RuntimeError(
                f"Initial physical positions outside the calibrated range: {probe[3:]}"
            )
        c.send("tap 280 22")
        c.wait(READ)
        c.wait(GOAL)
        for _ in range(10):
            c.wait(READ)
        c.wait(GOAL)
        for _ in range(10):
            c.wait(READ)
        c.wait(r"neck-hil: off ok=1")


def analyze(log, dest):
    records = []
    goals = []
    initial = None
    for line in log.splitlines():
        read, goal = re.search(READ, line), re.search(GOAL, line)
        if goal:
            start, end, yaw, target, raw_y, raw_p, duration = goal.groups()
            goals.append((int(start), int(end), float(target), int(raw_p), int(duration)))
        if not read:
            continue
        before, between, after, y, p = map(int, read.groups())
        if not goals:
            initial = p
            continue
        start, end, target, raw_target, duration = goals[-1]
        if not start <= end <= before <= between <= after or duration != 200:
            raise ValueError("invalid command or feedback interval")
        origin = initial if len(goals) == 1 else goals[0][3]
        elapsed = ((between + after) / 2 - end) / 1000
        ratio = max(0.0, min(1.0, elapsed / duration))
        nominal = (
            pitch(origin)
            + (pitch(raw_target) - pitch(origin)) * (1 - math.cos(math.pi * ratio)) / 2
        )
        measured = pitch(p)
        records.append(
            (
                len(goals),
                start,
                end,
                before,
                between,
                after,
                y,
                p,
                target,
                raw_target,
                elapsed,
                nominal,
                measured,
                measured - nominal,
                measured - pitch(raw_target),
            )
        )
    if initial is None or len(goals) != 2 or [r[0] for r in records] != [1] * 10 + [2] * 10:
        raise ValueError("incomplete physical sweep")
    with dest.open("w", newline="", encoding="utf-8") as stream:
        out = csv.writer(stream)
        out.writerow(
            (
                "leg",
                "cmd_begin_us",
                "cmd_end_us",
                "yaw_begin_us",
                "pitch_begin_us",
                "pitch_end_us",
                "yaw_raw",
                "pitch_raw",
                "command_pitch_rad",
                "command_pitch_raw",
                "elapsed_ms",
                "half_cosine_reference_rad",
                "encoder_pitch_rad",
                "reference_error_rad",
                "goal_error_rad",
            )
        )
        out.writerows(records)
    delta = goals[0][3] - initial
    if not (25 <= abs(delta) <= 31 and abs(goals[1][3] - initial) <= 2):
        raise ValueError("commanded A/B excursion was not approximately 0.16 rad")
    print("leg  elapsed_ms  peak_reference_error_rad  settled_goal_error_rad")
    for n in (1, 2):
        leg = [r for r in records if r[0] == n]
        print(
            n, round(leg[-1][10], 1), round(max(abs(r[-2]) for r in leg), 5), round(leg[-1][-1], 5)
        )
        if leg[-1][10] < 250 or abs(leg[-1][7] - leg[-1][9]) > 6:
            raise ValueError(f"leg {n}: endpoint not within 6 encoder ticks after settling")


def run(args):
    args.output.mkdir(parents=True, exist_ok=False)
    wasm, _ = mod.unpack(args.package.read_bytes())
    with firmware.device_lock(args.port), firmware.Device(args.port) as device:
        slots = device.slots()
        gens = [mod.inspect_slot(device.read, s.offset) for s in slots]
        prev = mod.boot_selection(args.port)
        if not prev:
            raise RuntimeError("No previously active MOD to restore")
        idx, generation = mod.update_slot(gens, prev)
        dst = slots[idx]
        backup = device.read(dst.offset, dst.size)
        (args.output / "original-slot.bin").write_bytes(backup)
        (args.output / "slots.json").write_text(
            json.dumps(
                dict(
                    previous=prev,
                    name=dst.name,
                    offset=dst.offset,
                    size=dst.size,
                    generation=generation,
                )
            )
        )
        try:
            device.write(dst.offset, mod.package(wasm, generation))
            with (args.output / "serial.log").open("w", encoding="utf-8") as report:
                capture(args.port, report, (dst.name, generation))
            analyze(
                (args.output / "serial.log").read_text(encoding="utf-8"),
                args.output / "tracking.csv",
            )
        finally:
            # A disconnected USB reader can miss the completion message. The guest finishes autonomously.
            time.sleep(2)
            device.write(dst.offset, backup)
            restored = mod.boot_selection(args.port)
            if restored != prev:
                raise RuntimeError(f"MOD restore failed, expected {prev}, got {restored}")
            print("Restored", restored)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--port", required=True)
    cli.add_argument("--package", type=Path, required=True)
    cli.add_argument(
        "--output",
        type=Path,
        required=True,
        help="New directory for slot backup, serial log and CSV",
    )
    run(cli.parse_args())
