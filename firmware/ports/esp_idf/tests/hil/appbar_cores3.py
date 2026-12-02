"""Exercise the conversation MOD's AppBar on a CoreS3 with the test USB console enabled."""
import argparse
import re
import time

import serial
from esptool.reset import HardReset


def wait_for(port, pattern, seconds=15):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        line = port.readline().decode("utf-8", errors="replace").strip()
        if any(token in line for token in ("Guru Meditation", "assert failed", "[trap]", "stack overflow")) or re.search(r"MOD event \d+ failed", line):
            raise RuntimeError(line)
        if ("ui-lcd:" in line or "ui-pixel:" in line) and re.search(pattern, line):
            print(line, flush=True)
            return line
    raise TimeoutError(f"No completed LCD frame matched {pattern}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    args = parser.parse_args()
    with serial.Serial(port=None, baudrate=115200, timeout=.25) as port:
        port.port = args.port
        port.dtr = port.rts = False
        port.open()
        HardReset(port, uses_usb=True)()
        wait_for(port, r"screen=0 bar=0 drawer=0 apps=[12]", 45)
        for x, y, expected in [
            (100, 120, r"screen=0 bar=1 drawer=0 apps=[12]"),
            (298, 22, r"screen=0 .*drawer=1 apps=[12]"),
            (70, 120, r"screen=0 bar=1 drawer=0 apps=[12]"),
            (254, 22, r"screen=1 bar=1 drawer=0 apps=[12]"),
            (130, 74, r"screen=2 bar=1 drawer=0 apps=[12] active=1 id=conversation-info view=会話回数: [0-9]+"),
            (22, 22, r"screen=0 bar=1 drawer=0 apps=[12] active=0"),
        ]:
            port.write(f"tap {x} {y}\n".encode("ascii"))
            wait_for(port, expected)


if __name__ == "__main__":
    main()
