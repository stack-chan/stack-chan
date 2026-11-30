"""Verify all 17 timezone choices and the AppBar on CoreS3 and restore the original NVS."""

import argparse
import importlib
import sys
import time
from pathlib import Path
from typing import NamedTuple

import serial
from drawer_screen_cores3 import Console
from esptool.reset import HardReset
from settings_volume_cores3 import tap

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
firmware = importlib.import_module("firmware")
MINUTES = (-600, -480, -420, -360, -300, -180, 0, 60, 120, 180, 240, 330, 420, 480, 540, 600, 720)


class State(NamedTuple):
    utc: int
    offset: int
    hour: int
    minute: int
    rows: tuple
    mark: int
    top: int

    @property
    def first(self):
        for i in range(len(MINUTES) - 3):
            if self.rows == MINUTES[i : i + 4]:
                return i
        return -1

    @property
    def scroll(self):
        return self.first * 44 - self.top


def snapshot(c, command=0):
    c.send(f"zone {command} 0")
    m = c.wait(
        r"ui-zone: utc=(\d+) offset=(-?\d+) clock=(-?\d+),(-?\d+) rows=([^ ]+) mark=(-?\d+) top=(-?\d+)"
    )

    def offset(s):
        if s == "-":
            return None
        return (int(s[4:6]) * 60 + int(s[7:9])) * (-1 if s[3] == "-" else 1)

    return State(
        *map(int, m.groups()[:4]), tuple(map(offset, m[5].split(","))), int(m[6]), int(m[7])
    )


def wait(c, condition):
    end = time.monotonic() + 7
    while time.monotonic() < end:
        s = snapshot(c)
        if condition(s):
            return s
        time.sleep(0.1)
    raise AssertionError(f"Unexpected timezone screen: {s}")


def screen(c):
    c.pixel(5, 150, 0x2125)
    tap(c, 160, 150)
    c.pixel(12, 214, 0x464F)
    return wait(c, lambda s: s.first == 0 and s.top == 0)


def reboot(c):
    HardReset(c.port, uses_usb=True)()
    c.wait(r"mod-boot: ready slot=", 45)
    c.pixel(170, 205, 0x2125)
    tap(c, 238, 206)
    s = screen(c)
    if s.utc < 1577836800:
        print("RTC unset; testing the AppBar with UTC 2024-01-01 20:00", flush=True)
        snapshot(c, 1)
    return s


def clock(c, expected):
    return wait(
        c,
        lambda s: (
            s.offset == expected
            and s.utc >= 1577836800
            and s.hour * 60 + s.minute == (s.utc // 60 + expected) % 1440
        ),
    )


def scroll(c, s, destination, seen):
    while s.scroll != destination:
        step = max(-96, min(96, destination - s.scroll))
        if abs(step) < 8:
            step = 16 if step < 0 else -16
        start = 165 if step > 0 else 52
        stop = start - step
        expected = max(0, min(608, s.scroll + step))
        c.send(f"down 160 {start}")
        time.sleep(0.12)
        c.send(f"move 160 {stop}")
        time.sleep(0.12)
        c.send(f"up 160 {stop}")
        s = wait(
            c, lambda current, expected=expected: current.first >= 0 and current.scroll == expected
        )
        seen.update(s.rows)
    return s


def select(c, s, value):
    i = MINUTES.index(value)
    s = scroll(c, s, max(0, min(608, (i - 1) * 44)), set())
    tap(c, 160, 62 + 44 * i - s.scroll)
    return wait(
        c,
        lambda state: (
            state.first == s.first and state.mark >= 0 and state.rows[state.mark] == value
        ),
    )


def run(c, selection_only=False):
    initial = reboot(c)
    clock(c, initial.offset)
    seen = set(initial.rows)
    first = scroll(c, initial, 0, seen)
    last = scroll(c, first, 608, seen)
    assert seen == set(MINUTES), seen
    draft = select(c, last, 720 if initial.offset != 720 else -600)
    assert draft.offset == initial.offset
    tap(c, 20, 20)
    s = screen(c)
    assert s.offset == initial.offset
    if selection_only:
        print(f"Verified all {len(seen)} cities, 608 px of scrolling, selection and cancellation.")
        return
    for choice in [0, 330] if initial.offset == 330 else [330]:
        select(c, s, choice)
        tap(c, 160, 210)
        c.pixel(5, 150, 0x2125)
        applied = clock(c, choice)
        s = reboot(c)
        assert s.offset == choice
        persisted = clock(c, choice)
        print(
            f"Saved UTC offset {choice} minutes: AppBar {applied.hour:02d}:{applied.minute:02d}; after reset {persisted.hour:02d}:{persisted.minute:02d}",
            flush=True,
        )
    print(
        f"Verified {len(seen)} cities and cancellation at original UTC offset {initial.offset} minutes.",
        flush=True,
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    parser.add_argument(
        "--selection-only",
        action="store_true",
        help="Verify selection and cancellation without saving",
    )
    args = parser.parse_args()
    with firmware.device_lock(args.port), firmware.Device(args.port) as device:
        if args.selection_only:
            with serial.Serial(port=None, baudrate=115200, timeout=0.2) as port:
                port.port = args.port
                port.dtr = port.rts = False
                port.open()
                run(Console(port), selection_only=True)
            return
        partition = firmware.partitions(device.read(firmware.TABLE, firmware.SECTOR))["nvs"]
        if partition.type != 1 or partition.subtype != 2:
            raise ValueError("expected a data/nvs partition")
        before = device.read(partition.offset, partition.size)
        try:
            with serial.Serial(port=None, baudrate=115200, timeout=0.2) as port:
                port.port = args.port
                port.dtr = port.rts = False
                port.open()
                run(Console(port))
        finally:
            if device.read(partition.offset, partition.size) != before:
                device.write(partition.offset, before)
                if device.read(partition.offset, partition.size) != before:
                    raise RuntimeError("Original NVS snapshot did not verify")


if __name__ == "__main__":
    main()
