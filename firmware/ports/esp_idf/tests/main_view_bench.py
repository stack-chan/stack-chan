"""Capture the MainView test build via the touch console. Does not flash the device."""
import argparse
import re
import time

import serial


def sample(port, command, pattern, count, timeout):
    port.reset_input_buffer()
    port.write(f"\n{command}\n".encode())
    deadline = time.monotonic() + timeout
    rows = []
    while len(rows) < count:
        if time.monotonic() >= deadline:
            raise TimeoutError(f"{command} returned {len(rows)}/{count} records")
        line = port.readline().decode(errors="ignore")
        if "Guru Meditation" in line or "stack overflow" in line:
            raise RuntimeError("Device exception")
        match = re.search(pattern, line)
        if match:
            frames = re.search(r" n=(\d+) av=(\d+) ", match[0])
            if frames and frames[1] != frames[2]:
                raise RuntimeError("Avatar was not active on every frame")
            rows.append(match[0])
            print(match[0], flush=True)
    return rows


def run(port):
    with serial.Serial(port, 115200, timeout=.3) as device:
        time.sleep(26)
        for mode in (2, 3, 4, 5):
            sample(device, f"bench {mode} 0", rf"m={mode} us=\d+ n=\d+ .*?stack=\d+", 6, 19)
        sample(device, "bench 0 0", r"mode=0", 1, 4)
        for _ in range(7):
            sample(device, "bench 1 0", r"part=[01] us=\d+ .*?stack=\d+", 2, 8)
            time.sleep(.25)
        for x, y, command, pattern in [
            (150, 100, "proof", r"ui-proof: crc=\w+ .*?bar=1"),
            (298, 22, "panel", r"ui-panel: crc=\w+ .*?edge=160 .*?overlay=1"),
            (40, 110, "panel", r"ui-panel: crc=\w+ .*?edge=321 .*?overlay=0"),
        ]:
            device.write(f"tap {x} {y}\n".encode())
            time.sleep(.75)
            sample(device, f"{command} 0 0", pattern, 1, 4)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port")
    run(parser.parse_args().port)
