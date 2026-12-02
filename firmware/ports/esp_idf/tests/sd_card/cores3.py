"""Confirm two read-only probes and LCD rendering with the servo-none fixture host."""

import argparse
import sys
from pathlib import Path

import serial

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "hil"))
from drawer_screen_cores3 import Console


def run(port):
    with serial.Serial(port=None, baudrate=115200, timeout=0.15) as uart:
        uart.port = port
        uart.rts = uart.dtr = False
        uart.open()
        console = Console(uart)
        for step in (1, 2):
            console.send("proof 0 0")
            assert int(console.wait(r"ui-proof: crc=(\w+)", 10)[1], 16)
            m = console.wait(
                rf"sd-probe: pass={step} list=(\d+) entries=(\d+) read=(-?\d+) bytes=(\d+)", 50
            )
            result, entries, outcome, size = map(int, m.groups())
            assert result in (0, 1, 2)
            if entries:
                assert result == 0 and (
                    (outcome == 0 and size > 0) or (outcome in (3, 4) and size == 0)
                )
            elif result == 0:
                assert outcome == 2 and size == 0
            else:
                assert outcome == -1 and size == 0
            print(m[0], flush=True)
        console.send("proof 0 0")
        assert int(console.wait(r"ui-proof: crc=(\w+)", 10)[1], 16)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    run(parser.parse_args().port)
