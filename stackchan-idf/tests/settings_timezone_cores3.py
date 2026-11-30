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

    @property
    def first(self):
        for i in range(len(MINUTES) - 2):
            if self.rows == MINUTES[i : i + 3]:
                return i
        return -1


def snapshot(c, command=0):
    c.send(f"zone {command} 0")
    m = c.wait(r"ui-zone: utc=(\d+) offset=(-?\d+) clock=(-?\d+),(-?\d+) rows=([^ ]+) mark=(-?\d+)")

    def offset(s):
        if s == "-":
            return None
        return (int(s[4:6]) * 60 + int(s[7:9])) * (-1 if s[3] == "-" else 1)

    return State(*map(int, m.groups()[:4]), tuple(map(offset, m[5].split(","))), int(m[6]))


def wait(c, condition):
    end = time.monotonic() + 7
    while time.monotonic() < end:
        s = snapshot(c)
        if condition(s):
            return s
        time.sleep(0.1)
    raise AssertionError(f"Unexpected timezone screen: {s}")


def screen(c):
    c.pixel(5, 180, 0xEF7D)
    tap(c, 160, 180)
    c.pixel(12, 218, 0xB6D6)
    return wait(c, lambda s: s.first >= 0 and s.mark >= 0 and s.rows[s.mark] == s.offset)


def reboot(c):
    HardReset(c.port, uses_usb=True)()
    c.wait(r"mod-boot: ready slot=", 45)
    tap(c, 160, 100)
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
    while s.first != destination:
        step = max(-2, min(2, destination - s.first))
        start = 179 if step > 0 else 100
        stop = start - step * 38
        expected = s.first + step
        c.send(f"down 160 {start}")
        time.sleep(0.12)
        c.send(f"move 160 {stop}")
        time.sleep(0.12)
        c.send(f"up 160 {stop}")
        s = wait(c, lambda current, expected=expected: current.first == expected)
        seen.update(s.rows)
    return s


def select(c, s, value):
    i = MINUTES.index(value)
    s = scroll(c, s, max(0, min(14, i - 1)), set())
    tap(c, 160, 99 + 38 * (i - s.first))
    return wait(
        c,
        lambda state: (
            state.first == s.first and state.mark >= 0 and state.rows[state.mark] == value
        ),
    )


def run(c):
    initial = reboot(c)
    clock(c, initial.offset)
    seen = set(initial.rows)
    first = scroll(c, initial, 0, seen)
    last = scroll(c, first, 14, seen)
    assert seen == set(MINUTES), seen
    draft = select(c, last, 720 if initial.offset != 720 else -600)
    assert draft.offset == initial.offset
    tap(c, 20, 60)
    s = screen(c)
    assert s.offset == initial.offset
    for choice in [0, 330] if initial.offset == 330 else [330]:
        select(c, s, choice)
        tap(c, 160, 218)
        c.pixel(5, 180, 0xEF7D)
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
    args = parser.parse_args()
    with firmware.device_lock(args.port), firmware.Device(args.port) as device:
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
