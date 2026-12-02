"""Check the alternating expressions and balloon lettering in the LCD transfer on a CoreS3."""

import argparse
import sys
import time
from pathlib import Path

import serial
from esptool.reset import HardReset

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "ports/esp_idf/tests/hil"))
from drawer_screen_cores3 import Console


def presented(console, x, y):
    console.send(f"watch {x} {y}")
    match = console.wait(rf"ui-pixel: presented x={x} y={y} rgb565=([0-9a-f]{{4}})")
    return int(match[1], 16)


def check(console):
    HardReset(console.port, uses_usb=True)()
    console.wait("mod-boot: ready slot=", 45)
    # Three pixels of the leading h, A, S or s distinguish the original four captions.
    marks = {
        3: (True, True, False),
        1: (False, True, True),
        2: (False, False, True),
        4: (False, True, False),
    }
    seen = []
    deadline = time.monotonic() + 19
    while time.monotonic() < deadline:
        console.send("proof 0 0")
        match = console.wait(r"ui-proof: crc=[0-9a-f]+ emotion=(\d+).*?effect=(\S+) ")
        emotion = int(match[1])
        if emotion not in marks or (seen and seen[-1] == emotion):
            time.sleep(0.15)
            continue
        assert match[2] == ("sleepy" if emotion == 4 else "-")
        samples = tuple(
            presented(console, x, y) != 0xFFDF for x, y in ((198, 21), (198, 29), (199, 21))
        )
        assert samples == marks[emotion], (emotion, samples)
        seen.append(emotion)
        if len(seen) == 5:
            assert seen == [3, 1, 2, 4, 3], seen
            return
    raise TimeoutError(f"Incomplete face cycle: {seen}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    with serial.Serial(port=None, baudrate=115200, timeout=0.2) as port:
        port.port = parser.parse_args().port
        port.dtr = port.rts = False
        port.open()
        check(Console(port))
    print(
        "Verified four expressions, the sleepy effect, distinct balloon lettering and wraparound."
    )
