"""Measure internal 8-bit heap after opening and closing the Drawer message screen."""

import argparse
import json
import re
import time
from pathlib import Path

import serial
from esptool.reset import HardReset

STATE = re.compile(r"ui-lcd: presented screen=(\d+) bar=(\d+) drawer=(\d+)")
HEAP = re.compile(r"ui-heap: free=(\d+) largest=(\d+)")


def until(port, parse, seconds=10):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        try:
            if not port.is_open:
                port.open()
            line = port.readline().decode(errors="replace")
        except serial.SerialException:
            port.close()
            time.sleep(0.2)
            continue
        if any(x in line for x in ("[trap]", "Guru Meditation", "assert failed")):
            raise RuntimeError(line.strip())
        match = parse(line)
        if match:
            return match
    raise TimeoutError("Expected display or memory measurement did not arrive")


def trial(port, count):
    HardReset(port, uses_usb=True)()
    port.reset_input_buffer()
    signals = set()

    def ready(line):
        for s in ("mod-boot: ready slot=", "Wi-Fi address"):
            if s in line:
                signals.add(s)
        return len(signals) == 2

    until(port, ready, 55)
    time.sleep(2)
    port.reset_input_buffer()

    def tap(x, y):
        port.write(f"tap {x} {y}\n".encode())

    def state(predicate):
        def matches(line):
            found = STATE.search(line)
            if found:
                value = tuple(map(int, found.groups()))
                if predicate(*value):
                    return value

        return until(port, matches)

    def cycle():
        tap(300, 22)
        screen, bar, drawer = state(lambda screen, bar, drawer: screen == 3 or drawer or bar)
        if screen == 0 and not drawer:
            tap(300, 22)
            screen, _, drawer = state(lambda screen, bar, drawer: screen == 3 or drawer)
        if drawer:
            port.write(b"watch 180 230\n")
            until(port, lambda line: "ui-pixel: presented x=180 y=230 rgb565=2125" in line)
            tap(235, 22)
        if screen != 3:
            state(lambda screen, bar, drawer: screen == 3)
        tap(55, 65)
        state(lambda screen, bar, drawer: screen == 0 and not drawer)

    def sample(n):
        port.write(b"proof 0 0\n")
        free, largest = map(int, until(port, HEAP.search).groups())
        return {"cycles": n, "free_bytes": free, "largest_block_bytes": largest}

    cycle()
    rows = [sample(0)]
    for n in range(1, count + 1):
        cycle()
        if n in (count // 2, count):
            rows.append(sample(n))
    return rows


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--port", required=True)
    cli.add_argument("--cycles", type=int, default=30)
    cli.add_argument("--output", type=Path, required=True)
    opts = cli.parse_args()
    with serial.Serial(port=None, baudrate=115200, timeout=0.2, write_timeout=1) as port:
        port.port = opts.port
        port.dtr = port.rts = False
        port.open()
        rows = trial(port, opts.cycles)
    opts.output.write_text(json.dumps(rows, indent=2), encoding="utf8")
    print(rows)
