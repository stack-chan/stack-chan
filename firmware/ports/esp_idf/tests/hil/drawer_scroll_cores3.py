"""Compare full-frame and panel-first Drawer presentation on CoreS3."""

import argparse
import re
import time
from pathlib import Path

import serial
from serial.tools.list_ports import comports

FAILED = re.compile(
    r"Guru Meditation|stack overflow|assert failed|MOD event .* failed|"
    r"mod-boot: (reject|recovery)|abort\(\)|Brownout|UI event queue full"
)
PANEL = r"edge=(\d+) page=(-?\d+) rows=(\d+) scroll=(\d+)"


class Trace:
    def __init__(self, port, log):
        self.port = port
        self.log = log
        self.buffer = bytearray()
        self.offsets = []

    def send(self, command):
        self.port.write((command + "\n").encode())

    def read(self, seconds, pattern=None):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            self.buffer.extend(self.port.readline())
            if not self.buffer.endswith(b"\n"):
                continue
            line = self.buffer.decode(errors="replace").strip()
            self.buffer.clear()
            if FAILED.search(line):
                raise RuntimeError("Device reported a boot/runtime fault")
            if any(tag in line for tag in ("ui-scroll:", "ui-panel:", "ui-touch:", "ui-lcd:")):
                self.log.write(line + "\n")
                self.log.flush()
            if move := re.search(r"ui-scroll: t_us=.* scroll=(\d+)", line):
                self.offsets.append(int(move[1]))
            if pattern and (match := re.search(pattern, line)):
                return match
        if pattern:
            raise TimeoutError(pattern)

    def panel(self):
        self.send("panel 0 0")
        return tuple(map(int, self.read(5, PANEL).groups()))

    def open_drawer(self):
        for _ in range(3):
            edge, page, rows, offset = self.panel()
            if edge == 160:
                assert rows >= 6 and offset == 0
                return rows
            self.send("tap 80 125")
            self.read(0.35)
            self.send("tap 300 18")
            self.read(0.6)
        raise AssertionError("Expected a scrollable drawer on the face")

    def sample(self, mode, interval):
        rows = self.open_drawer()
        self.offsets.clear()
        self.send(f"scrl {mode} 0")
        self.read(5, rf"ui-scroll: enabled={mode}")
        self.send("down 225 205")
        self.read(0.15)
        start = time.monotonic()
        travel = min(150, 44 * rows - 240)
        steps = list(range(10, travel, 10)) + [travel]
        expected = steps + list(reversed(steps[:-1])) + [0]
        jitter = []
        for i, offset in enumerate(expected):
            due = start + i * interval
            self.read(max(0, due - time.monotonic()))
            jitter.append(abs(time.monotonic() - due))
            self.send(f"move 225 {205 - offset}")
        self.read(interval)
        self.send("up 225 205")
        self.read(2, r"ui-touch: release .*event=0")
        self.send("scrl 0 0")
        match = self.read(5, rf"ui-scroll: mode={mode} updates=(\d+) span_us=\d+ frames=\d+")
        self.read(5, r"ui-scroll: enabled=0")
        assert self.offsets == expected, (self.offsets, expected)
        assert int(match[1]) == len(expected) and self.panel()[3] == 0
        print(f"mode={mode} updates={match[1]} max_send_jitter_ms={max(jitter) * 1000:.1f}")


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--port", required=True)
    cli.add_argument("--serial-number", required=True)
    cli.add_argument("--log", type=Path, required=True)
    cli.add_argument("--runs", type=int, default=3)
    cli.add_argument("--interval-ms", type=int, default=65)
    args = cli.parse_args()
    assert args.runs > 0 and args.interval_ms >= 60
    if not any(p.device == args.port and p.serial_number == args.serial_number for p in comports()):
        raise RuntimeError("Serial identity mismatch; nothing sent")
    with serial.Serial(port=None, baudrate=115200, timeout=0.005, write_timeout=2) as port:
        port.port = args.port
        port.dtr = port.rts = False
        port.open()
        with args.log.open("w", encoding="utf-8") as log:
            trace = Trace(port, log)
            try:
                for _ in range(args.runs):
                    trace.sample(2, args.interval_ms / 1000)
                    trace.sample(1, args.interval_ms / 1000)
            finally:
                trace.send("up 225 205")
                trace.read(0.2)
                trace.send("scrl 0 0")
                trace.read(0.2)
            trace.send("tap 80 125")
            trace.read(0.6)
            assert trace.panel()[0] == 321


if __name__ == "__main__":
    main()
