"""Run with a test-only build containing widget_bench.inc."""
import argparse
import re
import time

import serial

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("port")
args = parser.parse_args()
with serial.Serial(args.port, 115200, timeout=.4) as device:
    time.sleep(28)
    device.reset_input_buffer()
    for iteration in range(7):
        device.write(b"\nbench 1 0\n")
        deadline = time.monotonic() + 12
        modes = []
        while time.monotonic() < deadline:
            line = device.readline().decode(errors="ignore")
            if "suibench" not in line:
                continue
            if "done" in line:
                break
            match = re.search(r"m=(\d+) us=\d+ .*?tree=\d+", line)
            if match:
                modes.append(int(match[1]))
                print(f"run={iteration}", match[0], flush=True)
        if modes != [0, 1, 2]:
            raise RuntimeError(f"missing samples {modes}")
        time.sleep(.3)
