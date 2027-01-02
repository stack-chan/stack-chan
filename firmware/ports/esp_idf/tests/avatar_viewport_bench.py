"""Capture avbench windows on a CoreS3 running the touch-console build."""
import argparse
import re
import time

import serial

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("port")
parser.add_argument("modes", type=int, nargs="+", choices=range(1, 6))
parser.add_argument("--windows", type=int, default=4)
args = parser.parse_args()
with serial.Serial(args.port, 115200, timeout=0.25) as device:
    try:
        device.reset_input_buffer()
        for mode in args.modes:
            deadline = time.monotonic() + 15
            retry = 0
            started = False
            count = 0
            while count < args.windows + 1:
                now = time.monotonic()
                if now > deadline:
                    raise TimeoutError(f"No avbench data for scene {mode}")
                if not started and now > retry:
                    device.write(f"\nbench {mode} 0\n".encode())
                    retry = now + 3
                line = device.readline().decode(errors="ignore")
                if "avbench" not in line:
                    continue
                if f"mode={mode}" in line:
                    started = True
                    count = 0
                match = re.search(r"m=\d+ us=\d+ .*?stack=\d+", line)
                if not started or not match:
                    continue
                fields = dict(pair.split("=") for pair in match[0].split())
                if int(fields["m"]) != mode:
                    continue
                if mode != 1 and fields["av"] != fields["n"]:
                    raise RuntimeError("Avatar inactive. Return to the standard face and retry.")
                # Discard the first window after the scene switch.
                if count:
                    print(match[0], flush=True)
                count += 1
                deadline = time.monotonic() + 6
    finally:
        device.write(b"bench 0 0\n")
