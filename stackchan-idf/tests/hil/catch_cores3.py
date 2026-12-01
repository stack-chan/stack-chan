"""Play the ordinary CATCH MiniApp with its original timer and observe the CoreS3 LCD."""

import argparse

import serial
from drawer_screen_cores3 import Console
from esptool.reset import HardReset

INK, GHOST, BG = 0x31C6, 0xB5F3, 0xDEF6
ONES = ((BG, INK), (INK, BG), (BG, BG), (INK, INK))


def run(c):
    def tap(x, y):
        c.send(f"tap {x} {y}")
        return int(c.wait(rf"\((\d+)\) ui-touch: release x={x} y={y}")[1])

    def pixel(x, y, color, timeout=5):
        c.send(f"watch {x} {y}")
        return int(
            c.wait(rf"\((\d+)\) ui-pixel: presented x={x} y={y} rgb565={color:04x}\b", timeout)[1]
        )

    def score(value):
        # These two ink pixels distinguish 0, 1, 2 and 3 in the ones digit.
        high, low = ONES[value]
        stamp = pixel(75, 56, high, 9)
        pixel(75, 63, low, 9)
        return stamp

    def misses(n):
        for index in range(3):
            pixel(261 + 16 * index, 53, INK if index < n else GHOST, 8)

    HardReset(c.port, uses_usb=True)()
    c.wait(r"screen=0 bar=0 drawer=0 apps=1", 45)
    c.send("tap 100 120")
    c.wait(r"screen=0 bar=1 drawer=0 apps=1")
    c.send("tap 254 22")
    c.wait(r"screen=1 .*apps=1")
    c.send("tap 130 74")
    c.wait(r"screen=2 .*id=sample\.stackchan-catch")
    pixel(82, 105, INK)
    score(0)
    misses(0)
    start = tap(160, 150)
    tap(35, 150)
    pixel(52, 218, INK)
    pixel(160, 218, GHOST)
    misses(1)
    events = [score(1), score(2)]
    misses(2)
    events.append(score(3))
    misses(3)
    ended = pixel(66, 98, INK)
    tap(35, 150)
    pixel(66, 98, INK)
    tap(160, 150)
    pixel(66, 98, BG)
    score(0)
    misses(0)
    pixel(160, 218, INK)
    c.send("tap 22 22")
    c.wait(r"screen=0 .*apps=1 active=0")
    print(
        f"CATCH score 0->1->2->3 at {[ms - start for ms in events]} ms; three misses, GAME OVER "
        f"at {ended - start} ms; side tap retained it, center restarted at score/misses 0/0. Returned to face."
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    with serial.Serial(port=None, baudrate=115200, timeout=0.15) as uart:
        uart.port = parser.parse_args().port
        uart.dtr = uart.rts = False
        uart.open()
        run(Console(uart))
