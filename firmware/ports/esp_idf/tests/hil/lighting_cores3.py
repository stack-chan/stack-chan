"""Verify acknowledged PY32 refreshes and AppBar battery reporting on a CoreS3."""
import argparse
import re
import time

import serial
from esptool.reset import HardReset
from appbar_cores3 import wait_for


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    args = parser.parse_args()
    with serial.Serial(port=None, baudrate=115200, timeout=.25) as port:
        port.port = args.port
        port.dtr = port.rts = False
        port.open()
        HardReset(port, uses_usb=True)()
        wait_for(port, r"screen=0 bar=0 drawer=0 apps=1", 45)
        port.write(b"tap 100 120\n")
        wait_for(port, r"screen=0 bar=1 drawer=0 apps=1")
        port.write(b"tap 254 22\n")
        wait_for(port, r"screen=1 bar=1 drawer=0 apps=1")
        port.write(b"tap 130 74\n")
        samples = []
        deadline = time.monotonic() + 15
        while time.monotonic() < deadline:
            line = port.readline().decode(errors="replace")
            if re.search(r"Guru Meditation|assert failed|MOD event .* failed|\[trap\]", line):
                raise RuntimeError(line)
            observed = re.search(r"led-proof: mode=(\d+) phase=(\d+) first=([\da-f]+) start=(\d+) end=(\d+)", line)
            if observed:
                mode, phase, color, start, end = observed.groups()
                samples.append((int(mode), int(phase), int(color,16), int(start), int(end)))
            if "view=Head LEDs OK, battery " in line:
                print(line.strip(), flush=True)
                break
        else:
            raise TimeoutError("Missing lighting and battery result")
        expected = [(1,0,0x0200,2,5),(1,0,0,2,5),
                    (2,0,0x0008,2,5),(2,1,0,2,5),(2,0,0x0008,2,5),
                    (3,0,0xffe0,2,5),(3,1,0x07e0,2,5),(3,2,0x021f,2,5),
                    (0,0,0,0,12)]
        iterator = iter(samples)
        for sample in expected:
            if not any(actual == sample for actual in iterator):
                raise AssertionError(f"Missing acknowledged refresh {sample} in {samples}")
        print(f"Verified {len(samples)} acknowledged PY32 updates", flush=True)
        port.write(b"tap 22 22\n")
        wait_for(port, r"screen=0 bar=1 drawer=0 apps=1 active=0")


if __name__ == "__main__":
    main()
