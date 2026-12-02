"""Check rendered eye parallax while the synthetic UnitV2 provider alternates two targets."""
import argparse
import re
import time

import serial
from esptool.reset import HardReset

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    args = parser.parse_args()
    pattern = re.compile(rb" lx=([\d.eE+\-]+) ly=([\d.eE+\-]+) rx=([\d.eE+\-]+) ry=([\d.eE+\-]+)")
    with serial.Serial(port=None, baudrate=115200, timeout=.2) as port:
        port.port = args.port
        port.dtr = port.rts = False
        port.open()
        HardReset(port, uses_usb=True)()
        deadline = time.monotonic() + 55
        levels = []
        while time.monotonic() < deadline:
            port.write(b"proof 0 0\n")
            until = time.monotonic() + .5
            while time.monotonic() < until:
                line = port.readline()
                if b"[trap]" in line or b"Guru Meditation" in line or b"assert failed" in line:
                    raise RuntimeError(line.decode(errors="replace").strip())
                match = pattern.search(line)
                if match:
                    lx, ly, rx, ry = map(float, match.groups())
                    if min(lx, ly, rx, ry) > .55:
                        levels.append(lx - rx)
                    break
            if len(levels) >= 5 and max(levels) - min(levels) > .002:
                print(f"PASS UnitV2 rendered eye parallax {min(levels):.5f}..{max(levels):.5f}")
                return
            time.sleep(.1)
    raise RuntimeError("Two rendered gaze targets were not observed")

if __name__ == "__main__":
    main()
